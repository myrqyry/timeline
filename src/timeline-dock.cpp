#include <util/platform.h>
#include "macro-parameter.h"
#include "timeline-dock.h"
#include "media-target.h"
#include "cue-target-repair.h"
#include <obs-module.h>

#include <QGraphicsLineItem>
#include <QGraphicsRectItem>
#include <QResizeEvent>
#include <obs-frontend-api.h>
#if OBS_TIMELINE_HAS_WEBSOCKET
#include <obs-websocket-api.h>
#endif
#include <QDateTime>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSignalBlocker>

#include "timeline-event-item.h"
#include "timeline-hit-testing.h"
#include "theme-helpers.h"
#include "timecode-display.h"
#include <QMouseEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QWheelEvent>
#include <cmath>
#include <algorithm>
#include <QDialog>
#include <QFileDialog>
#include <QComboBox>
#include <QLineEdit>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QMessageBox>
#include <QColorDialog>
#include <QKeyEvent>
#include <QUuid>
#include <QApplication>
#include <QShortcut>
#include <QScrollBar>
#include <QScrollArea>
#include <QFormLayout>
#include <QRubberBand>
#include <QMenu>
#include <QTimer>
#include <QWidgetAction>
#include <QPainter>
#include <QPaintEvent>
#include <QFontMetricsF>
#include <functional>
#include <limits>
#include "event-editor.h"
#include "plugin-integrations.h"
#include "timeline-serialization.h"

// Stepped zoom levels for clean, professional increments
static const std::vector<double> ZOOM_LEVELS = {5.0,   10.0,  15.0,  20.0,  30.0,  50.0,  75.0,
						100.0, 150.0, 200.0, 300.0, 500.0, 750.0, 1000.0};

namespace {
QString musicMediaFile(obs_source_t *source);
class PinnedTimelineRuler final : public QWidget {
public:
	using Painter = std::function<void(QPainter *)>;
	PinnedTimelineRuler(QWidget *parent, Painter paint) : QWidget(parent), paintRuler(std::move(paint))
	{
		setObjectName("timeline-pinned-ruler");
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setAttribute(Qt::WA_OpaquePaintEvent);
		setFixedHeight(20);
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		paintRuler(&painter);
	}

private:
	Painter paintRuler;
};

class TimelineCanvasView final : public QGraphicsView {
public:
	using QGraphicsView::QGraphicsView;

protected:
	void scrollContentsBy(int dx, int dy) override
	{
		QGraphicsView::scrollContentsBy(dx, dy);
		// QWidget's optimized viewport scrolling moves child widgets too.
		// Reanchor after the base implementation, not in scrollbar signals
		// (whose delivery can precede the actual viewport scroll).
		if (auto *ruler =
			    viewport()->findChild<QWidget *>("timeline-pinned-ruler", Qt::FindDirectChildrenOnly)) {
			ruler->move(0, 0);
			ruler->raise();
			ruler->update();
		}
	}
};

class TimelineCanvasScene final : public QGraphicsScene {
public:
	using BackgroundPainter = std::function<void(QPainter *, const QRectF &)>;
	TimelineCanvasScene(QObject *parent, BackgroundPainter paint)
		: QGraphicsScene(parent),
		  paintBackground(std::move(paint))
	{
	}

protected:
	void drawBackground(QPainter *painter, const QRectF &rect) override
	{
		QGraphicsScene::drawBackground(painter, rect);
		paintBackground(painter, rect);
	}

private:
	BackgroundPainter paintBackground;
};
} // namespace

TimelineDock::TimelineDock(QWidget *parent, const QString &storageFilePath)
	: QWidget(parent),
	  storageFilePath(storageFilePath)
{
	blog(LOG_INFO, "[Timeline] Dock constructor started");
	model = new TimelineModel(this);
	model->setHistoryEnabled(true);
	scheduler = new TimelineScheduler(model, this);
	executor = new ObsExecutor(this);
	automationStopTimer = new QTimer(this);
	automationStopTimer->setObjectName("timeline-record-automation-timeout");
	automationStopTimer->setSingleShot(true);
	automationStopTimer->setInterval(120000);
	connect(automationStopTimer, &QTimer::timeout, this, [this] { finishAutomationRecording(); });

	qRegisterMetaType<obs_frontend_event>("obs_frontend_event");

	setupUi();
	connect(model, &TimelineModel::historyChanged, this, &TimelineDock::updateHistoryControls);

	connect(scheduler, &TimelineScheduler::tick, this, &TimelineDock::onTick);
	connect(scheduler, &TimelineScheduler::eventStarted, executor, &ObsExecutor::executeEventStart);
	connect(scheduler, &TimelineScheduler::eventEnded, executor, &ObsExecutor::executeEventEnd);
	connect(scheduler, &TimelineScheduler::parameterProgress, executor, &ObsExecutor::executeParameterProgress);
	connect(scheduler, &TimelineScheduler::finished, this, &TimelineDock::onTimelineFinished);
	connect(scheduler, &TimelineScheduler::looped, this, &TimelineDock::onTimelineLooped);
	debounceSaveTimer = new QTimer(this);
	debounceSaveTimer->setSingleShot(true);
	debounceSaveTimer->setInterval(250);
	connect(debounceSaveTimer, &QTimer::timeout, this, &TimelineDock::save);
	connect(model, &TimelineModel::modelChanged, this, [this]() {
		if (!rebuildScheduled) {
			rebuildScheduled = true;
			QMetaObject::invokeMethod(this, &TimelineDock::rebuildEventItems, Qt::QueuedConnection);
		}
		if (!loadingTimeline) {
			debounceSaveTimer->start();
		}
	});

	// Register save callback
	obs_frontend_add_save_callback(saveCallback, this);

	// Register Hotkeys
	hotkeyIdPlayPause = obs_hotkey_register_frontend("Timeline.PlayPause", "Timeline: Play/Pause",
							 TimelineDock::hotkeyPlayPause, this);
	hotkeyIdStop = obs_hotkey_register_frontend("Timeline.Stop", "Timeline: Stop", TimelineDock::hotkeyStop, this);
	hotkeyIdRestart = obs_hotkey_register_frontend("Timeline.Restart", "Timeline: Restart",
						       TimelineDock::hotkeyRestart, this);

	// Register frontend event callback
	obs_frontend_add_event_callback(frontendEventCallback, this);

	// Bounded read-only checks, independent of scheduler ticks. Never probe
	// while playing, recording, hidden or in a direct manipulation gesture.
	auto *cueHealthTimer = new QTimer(this);
	cueHealthTimer->setInterval(750);
	connect(cueHealthTimer, &QTimer::timeout, this, &TimelineDock::refreshVisibleCueHealth);
	cueHealthTimer->start();

	// Initial Load
	blog(LOG_INFO, "[Timeline] ├─ Loading data");
	if (!storageFilePath.isEmpty())
		load();
	else
		setEnabled(false); // Wait for the frontend collection lifecycle.

	blog(LOG_INFO, "[Timeline] └─ Dock ready");
}

TimelineDock::~TimelineDock()
{
	// Commit an armed take before the final save on an ordinary OBS exit.
	finishAutomationRecording();
	blog(LOG_INFO, "[Timeline] Cleaning up dock");
	isDragging = false;
	rebuildScheduled = false;
	save();
	if (!frontendExited) {
		obs_frontend_remove_event_callback(frontendEventCallback, this);
		obs_frontend_remove_save_callback(saveCallback, this);
	}

	obs_hotkey_unregister(hotkeyIdPlayPause);
	obs_hotkey_unregister(hotkeyIdStop);
	obs_hotkey_unregister(hotkeyIdRestart);
}

void TimelineDock::saveCallback(obs_data_t *save_data, bool saving, void *private_data)
{
	TimelineDock *dock = static_cast<TimelineDock *>(private_data);
	if (!dock->storageFilePath.isEmpty())
		return;
	// OBS invokes these synchronously on the GUI thread, before saving
	// the outgoing scene collection or after loading the incoming one.
	if (saving) {
		if (save_data)
			dock->saveCollectionBank(save_data);
	} else if (!dock->frontendExited)
		dock->loadCollectionBank(save_data ? QByteArray(obs_data_get_string(save_data, "timeline_bank_v1"))
						   : QByteArray{});
}

void TimelineDock::setObsWebSocketVendor(void *vendor)
{
	this->obsWebSocketVendor = vendor;
	if (executor) {
		executor->setObsWebSocketVendor(vendor);
	}
}

void TimelineDock::hotkeyPlayPause(void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed)
{
	(void)id;
	(void)hotkey;
	if (!pressed)
		return;
	TimelineDock *dock = static_cast<TimelineDock *>(data);
	const auto generation = dock->documentGeneration.load();
	QMetaObject::invokeMethod(
		dock,
		[dock, generation] {
			if (generation == dock->documentGeneration.load() && dock->timelineReady())
				dock->onPlayClicked();
		},
		Qt::QueuedConnection);
}

void TimelineDock::hotkeyStop(void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed)
{
	(void)id;
	(void)hotkey;
	if (!pressed)
		return;
	TimelineDock *dock = static_cast<TimelineDock *>(data);
	const auto generation = dock->documentGeneration.load();
	QMetaObject::invokeMethod(
		dock,
		[dock, generation] {
			if (generation == dock->documentGeneration.load() && dock->timelineReady())
				dock->onStopClicked();
		},
		Qt::QueuedConnection);
}

void TimelineDock::hotkeyRestart(void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed)
{
	(void)id;
	(void)hotkey;
	if (!pressed)
		return;
	TimelineDock *dock = static_cast<TimelineDock *>(data);
	const auto generation = dock->documentGeneration.load();
	QMetaObject::invokeMethod(
		dock,
		[dock, generation] {
			if (generation == dock->documentGeneration.load() && dock->timelineReady())
				dock->onRestartHotkey();
		},
		Qt::QueuedConnection);
}

void TimelineDock::frontendEventCallback(enum obs_frontend_event event, void *private_data)
{
	auto *dock = static_cast<TimelineDock *>(private_data);

	switch (event) {
	case OBS_FRONTEND_EVENT_THEME_CHANGED:
		QMetaObject::invokeMethod(dock, [dock] { dock->refreshTheme(); }, Qt::QueuedConnection);
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
		if (dock->storageFilePath.isEmpty() && !dock->frontendExited)
			dock->suspendCollection();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		if (dock->storageFilePath.isEmpty() && !dock->frontendExited) {
			dock->suspendCollection();
			dock->collectionLoaded = false;
			dock->bank.clear();
			dock->unreadableBank.clear();
			dock->activeBankEntry = 0;
		}
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		if (dock->storageFilePath.isEmpty() && !dock->frontendExited)
			dock->activateCollection();
		break;
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		if (dock->storageFilePath.isEmpty() && !dock->frontendExited)
			dock->activateCollection();
		QMetaObject::invokeMethod(
			dock,
			[dock]() {
				dock->updateLayout();
				dock->updateToolbarIcons();
			},
			Qt::QueuedConnection);
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		// The frontend API is retired immediately after this callback returns.
		// Stop synchronously; queued hotkeys must not restart playback.
		if (dock->storageFilePath.isEmpty())
			dock->suspendCollection();
		dock->frontendExited = true;
		dock->finishAutomationRecording();
		dock->scheduler->stop();
		if (dock->executor)
			dock->executor->cancelAll();
		dock->debounceSaveTimer->stop();
		dock->save();
		break;
	default:
		break;
	}
}

void TimelineDock::onRestartHotkey()
{
	if (!timelineReady())
		return;
	finishAutomationRecording();
	scheduler->restart();
	recordAutomationButton->setEnabled(true);
	updatePlayButtonIcon();
}

QString TimelineDock::configFilePath() const
{
	if (!storageFilePath.isEmpty())
		return storageFilePath;
	auto *module = obs_current_module();
	if (!module)
		return {};
	char *path = obs_module_get_config_path(module, "timeline.json");
	const QString result = QString::fromUtf8(path);
	bfree(path);
	return result;
}

QJsonObject TimelineDock::currentDocument() const
{
	return TimelineSerialization::toJsonObject(*model, loopCheckbox->isChecked(), endTimeSpinbox->value(),
						   snapCheckbox->isChecked(), getSnapIntervalMs(), bpm, gridToBpm,
						   noteLengthBeats, centerControls, alternatingBg, compactMode,
						   showEndTimeOnDock, scheduler->getCurrentTime(), pixelsPerSecond,
						   showRecordButton);
}

bool TimelineDock::timelineReady() const
{
	return !frontendExited && (!storageFilePath.isEmpty() || (collectionReady && unreadableBank.isEmpty()));
}

bool TimelineDock::bankEditable() const
{
	return timelineReady() && storageFilePath.isEmpty() && !loadingTimeline && !scheduler->isPlaying() &&
	       !automationRecorder.active() && !isDragging && !draggingPlayhead && !draggingEndMarker;
}

void TimelineDock::captureBankEntry()
{
	if (!collectionLoaded || !unreadableBank.isEmpty() || activeBankEntry < 0 || activeBankEntry >= bank.size())
		return;
	auto document = currentDocument();
	// OBS saves before its EXIT notification. Snapshot an armed take without
	// stopping recording or changing the live history on ordinary autosaves.
	if (automationRecorder.active()) {
		auto recorder = automationRecorder;
		TimelineModel snapshot;
		snapshot.fromJson(model->toJson());
		snapshot.addEvents(recorder.finish());
		document["events"] = snapshot.toJson();
	}
	bank[activeBankEntry].document = document;
}

void TimelineDock::suspendCollection()
{
	if (!collectionReady)
		return;
	++documentGeneration;
	collectionReady = false;
	setEnabled(false);
	finishAutomationRecording();
	scheduler->stop();
	executor->cancelAll();
	finishDurationResize(false);
	finishSelectionGesture(false);
	draggingPlayhead = draggingEndMarker = isDragging = false;
	clearMusicIntent();
	captureBankEntry();
	debounceSaveTimer->stop();
}

void TimelineDock::loadCollectionBank(const QByteArray &bytes)
{
	suspendCollection();
	++documentGeneration;
	collectionLoaded = true;
	collectionReady = false;
	bank.clear();
	unreadableBank.clear();
	activeBankEntry = 0;
	if (!bytes.isEmpty()) {
		const auto json = QJsonDocument::fromJson(bytes);
		const auto root = json.object();
		const auto entries = root["timelines"].toArray();
		const auto active = root["active"].toInt(-1);
		bool valid = json.isObject() && root.size() == 3 && root["version"] == 1 && !entries.isEmpty() &&
			     entries.size() <= 32 && root["active"].isDouble() && root["active"].toDouble() == active &&
			     active >= 0 && active < entries.size();
		QSet<QString> names;
		for (const auto value : entries) {
			const auto item = value.toObject();
			const auto name = item["name"].toString();
			const auto doc = item["document"].toObject();
			if (!valid || item.size() != 2 || name.isEmpty() || name != name.trimmed() ||
			    name.size() > 64 || names.contains(name.toCaseFolded()) || !doc["events"].isArray()) {
				valid = false;
				break;
			}
			for (const auto cue : doc["events"].toArray()) {
				const auto type = cue.toObject()["type"];
				if (!cue.isObject() || !type.isDouble() || type.toDouble() != type.toInt(-1) ||
				    type.toInt(-1) < 0 || type.toInt(-1) > int(TimelineEventType::AitumAction)) {
					valid = false;
					break;
				}
			}
			if (!valid)
				break;
			names.insert(name.toCaseFolded());
			bank.append({name, doc});
		}
		if (valid)
			activeBankEntry = active;
		else {
			bank.clear();
			unreadableBank = bytes;
			blog(LOG_WARNING, "[Timeline] Unreadable collection timeline bank preserved; edits disabled");
		}
	}
	if (bank.isEmpty()) {
		bank.append({tr("Default"), QJsonObject{{"events", QJsonArray{}}}});
		if (unreadableBank.isEmpty() && QFileInfo::exists(configFilePath()))
			blog(LOG_INFO,
			     "[Timeline] Legacy global timeline retained; use Timelines → Import legacy global timeline");
	}
	applyBankEntry();
}

void TimelineDock::activateCollection()
{
	if (!collectionLoaded)
		loadCollectionBank({});
	collectionReady = true;
	setEnabled(unreadableBank.isEmpty());
	setToolTip(unreadableBank.isEmpty()
			   ? QString()
			   : tr("Unreadable timeline bank preserved. Restore an OBS scene collection backup."));
	rebuildBankMenu();
}

void TimelineDock::applyBankEntry()
{
	++documentGeneration;
	clearMusicIntent();
	finishAutomationRecording(false);
	scheduler->stop();
	executor->cancelAll();
	debounceSaveTimer->stop();
	clipboard.clear();
	loadingTimeline = true;
	model->blockSignals(true);
	TimelineDocument doc;
	const auto root = bank.at(activeBankEntry).document;
	TimelineSerialization::fromJsonDocument(QJsonDocument(root), *model, doc);
	applyTimelineDocument(doc);
	model->blockSignals(false);
	loadingTimeline = false;
	debounceSaveTimer->stop();
	updateHistoryControls();
	rebuildEventItems();
	updateLayout();
	recordAutomationButton->setEnabled(true);
	updatePlayButtonIcon();
	rebuildBankMenu();
}

void TimelineDock::saveCollectionBank(obs_data_t *data)
{
	if (!collectionLoaded)
		return;
	if (!unreadableBank.isEmpty()) {
		obs_data_set_string(data, "timeline_bank_v1", unreadableBank.constData());
		return;
	}
	if (collectionReady)
		captureBankEntry();
	QJsonArray entries;
	for (const auto &entry : bank)
		entries.append(QJsonObject{{"name", entry.name}, {"document", entry.document}});
	const auto bytes =
		QJsonDocument(QJsonObject{{"version", 1}, {"active", activeBankEntry}, {"timelines", entries}})
			.toJson(QJsonDocument::Compact);
	obs_data_set_string(data, "timeline_bank_v1", bytes.constData());
}

void TimelineDock::changeBankEntry(int index)
{
	if (!bankEditable() || index < 0 || index >= bank.size() || index == activeBankEntry)
		return;
	captureBankEntry();
	activeBankEntry = index;
	applyBankEntry();
	save();
}

void TimelineDock::createBankEntry()
{
	if (!bankEditable() || bank.size() >= 32)
		return;
	const auto generation = documentGeneration.load();
	bool accepted = false;
	const auto name =
		QInputDialog::getText(this, tr("New timeline"), tr("Name"), QLineEdit::Normal, {}, &accepted).trimmed();
	if (!accepted || generation != documentGeneration.load() || !bankEditable() || name.isEmpty() ||
	    name.size() > 64)
		return;
	for (const auto &entry : bank)
		if (entry.name.toCaseFolded() == name.toCaseFolded()) {
			QMessageBox::warning(this, tr("New timeline"), tr("A timeline with this name already exists."));
			return;
		}
	captureBankEntry();
	bank.append({name, QJsonObject{{"events", QJsonArray{}}}});
	activeBankEntry = bank.size() - 1;
	applyBankEntry();
	save();
}

void TimelineDock::renameBankEntry()
{
	if (!bankEditable())
		return;
	const auto generation = documentGeneration.load();
	bool accepted = false;
	const auto name = QInputDialog::getText(this, tr("Rename timeline"), tr("Name"), QLineEdit::Normal,
						bank.at(activeBankEntry).name, &accepted)
				  .trimmed();
	if (!accepted || generation != documentGeneration.load() || !bankEditable() || name.isEmpty() ||
	    name.size() > 64)
		return;
	for (int i = 0; i < bank.size(); ++i)
		if (i != activeBankEntry && bank.at(i).name.toCaseFolded() == name.toCaseFolded()) {
			QMessageBox::warning(this, tr("Rename timeline"),
					     tr("A timeline with this name already exists."));
			return;
		}
	bank[activeBankEntry].name = name;
	rebuildBankMenu();
	save();
}

void TimelineDock::removeBankEntry()
{
	if (!bankEditable() || bank.size() <= 1)
		return;
	const auto generation = documentGeneration.load();
	if (QMessageBox::question(this, tr("Remove timeline"), tr("Remove the active timeline from this collection?"),
				  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes ||
	    generation != documentGeneration.load() || !bankEditable())
		return;
	bank.removeAt(activeBankEntry);
	activeBankEntry = qMin(activeBankEntry, int(bank.size()) - 1);
	applyBankEntry();
	save();
}

void TimelineDock::importLegacyTimeline()
{
	if (!bankEditable())
		return;
	const auto generation = documentGeneration.load();
	const auto path = configFilePath();
	if (path.isEmpty() || !QFileInfo::exists(path))
		return;
	if (QMessageBox::question(
		    this, tr("Import legacy timeline"),
		    tr("Replace this named timeline with the old global timeline? The original file will remain unchanged."),
		    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes ||
	    generation != documentGeneration.load() || !bankEditable())
		return;
	QString error;
	if (!importTimelineFile(path, &error))
		QMessageBox::warning(this, tr("Import legacy timeline"), error);
}

void TimelineDock::rebuildBankMenu()
{
	if (!bankMenu)
		return;
	bankMenu->setTitle(bank.isEmpty() ? tr("Timelines") : tr("Timelines: %1").arg(bank.at(activeBankEntry).name));
	// Do not destroy actions while one of their triggered signals is executing.
}

void TimelineDock::save()
{
	if (storageFilePath.isEmpty()) {
		if (timelineReady() && !loadingTimeline)
			obs_frontend_save();
		return;
	}
	const QString configPath = configFilePath();
	if (configPath.isEmpty())
		return;
	if (loadingTimeline || configLoadFailed) {
		return;
	}

	const QJsonObject root = TimelineSerialization::toJsonObject(
		*model, loopCheckbox->isChecked(), endTimeSpinbox->value(), snapCheckbox->isChecked(),
		getSnapIntervalMs(), bpm, gridToBpm, noteLengthBeats, centerControls, alternatingBg, compactMode,
		showEndTimeOnDock, scheduler->getCurrentTime(), pixelsPerSecond, showRecordButton);
	QString errorMessage;
	if (TimelineSerialization::saveToFile(configPath, root, &errorMessage)) {
		blog(LOG_DEBUG, "[Timeline] Saved → %s", configPath.toUtf8().constData());
	} else {
		blog(LOG_WARNING, "[Timeline] ┌─ Save failed");
		blog(LOG_WARNING, "[Timeline] ├─ Path   : %s", configPath.toUtf8().constData());
		blog(LOG_WARNING, "[Timeline] └─ Detail : %s", errorMessage.toUtf8().constData());
	}
}

void TimelineDock::load()
{
	if (storageFilePath.isEmpty())
		return;
	clearMusicIntent();
	// Loading a new document must not carry pending capture into it.
	finishAutomationRecording(false);
	// Cancel any pending or in-flight saves from a previous session so
	// a queued saveCallback cannot fire over freshly-loaded state.
	if (debounceSaveTimer)
		debounceSaveTimer->stop();

	const QString configPath = configFilePath();
	if (configPath.isEmpty())
		return;

	QJsonDocument doc;
	QString errorMessage;
	const QFileInfo configInfo(configPath);
	// Protect existing unreadable data until a subsequent successful load.
	configLoadFailed = configInfo.exists();
	if (TimelineSerialization::loadFromFile(configPath, doc, &errorMessage)) {
		blog(LOG_INFO, "[Timeline] Loading config: %s", configPath.toUtf8().constData());
		TimelineDocument timelineDoc;
		loadingTimeline = true;
		model->blockSignals(true);
		if (!TimelineSerialization::fromJsonDocument(doc, *model, timelineDoc, &errorMessage)) {
			model->blockSignals(false);
			loadingTimeline = false;
			blog(LOG_WARNING, "[Timeline] ┌─ Config parse failed");
			blog(LOG_WARNING, "[Timeline] ├─ Path   : %s", configPath.toUtf8().constData());
			blog(LOG_WARNING, "[Timeline] └─ Detail : %s", errorMessage.toUtf8().constData());
			return;
		}

		applyTimelineDocument(timelineDoc);
		model->blockSignals(false);
		loadingTimeline = false;
		updateHistoryControls();

		// rebuildEventItems is normally triggered by modelChanged, but that
		// signal was suppressed while blockSignals was true. Rebuild now
		// so eventItemMap is populated for snap, zoom, and layout.
		rebuildEventItems();
		updateLayout();
		configLoadFailed = false;
		blog(LOG_INFO, "[Timeline] Loaded → %s", configPath.toUtf8().constData());
	} else if (!configInfo.exists()) {
		QDir().mkpath(configInfo.absolutePath());
		const QJsonObject root = TimelineSerialization::toJsonObject(
			*model, loopCheckbox->isChecked(), endTimeSpinbox->value(), snapCheckbox->isChecked(),
			getSnapIntervalMs(), bpm, gridToBpm, noteLengthBeats, centerControls, alternatingBg,
			compactMode, showEndTimeOnDock, scheduler->getCurrentTime(), pixelsPerSecond, showRecordButton);
		if (TimelineSerialization::saveToFile(configPath, root, &errorMessage)) {
			blog(LOG_INFO, "[Timeline] Default config created: %s", configPath.toUtf8().constData());
		} else {
			blog(LOG_WARNING, "[Timeline] ┌─ Default config creation failed");
			blog(LOG_WARNING, "[Timeline] ├─ Path   : %s", configPath.toUtf8().constData());
			blog(LOG_WARNING, "[Timeline] └─ Detail : %s", errorMessage.toUtf8().constData());
		}
	} else {
		blog(LOG_WARNING, "[Timeline] ┌─ Config load failed");
		blog(LOG_WARNING, "[Timeline] ├─ Path   : %s", configPath.toUtf8().constData());
		blog(LOG_WARNING, "[Timeline] └─ Detail : %s", errorMessage.toUtf8().constData());
	}
}

void TimelineDock::applyTimelineDocument(const TimelineDocument &doc)
{
	loopCheckbox->setChecked(doc.loop);
	endTimeSpinbox->setValue(doc.endTimeSeconds);
	snapCheckbox->setChecked(doc.snap);
	manualSnapIntervalMs = doc.snapIntervalMs;
	for (int i = 0; i < snapIntervalCombo->count(); i++) {
		if (snapIntervalCombo->itemData(i).toDouble() == manualSnapIntervalMs) {
			snapIntervalCombo->setCurrentIndex(i);
			break;
		}
	}
	bpmSpinbox->setValue(doc.bpm);
	gridTypeCombo->setCurrentIndex(doc.gridToBpm ? 1 : 0);
	noteLengthBeats = doc.noteLengthBeats;
	int noteIdx = noteLengthCombo->findData(noteLengthBeats);
	if (noteIdx >= 0)
		noteLengthCombo->setCurrentIndex(noteIdx);
	centerControlsCheckbox->setChecked(doc.centerControls);
	alternatingBg = doc.alternatingBg;
	alternatingBgCheckbox->blockSignals(true);
	alternatingBgCheckbox->setChecked(alternatingBg);
	alternatingBgCheckbox->blockSignals(false);
	showRecordButton = doc.showRecordButton;
	{
		const QSignalBlocker blocker(showRecordCheckbox);
		showRecordCheckbox->setChecked(showRecordButton);
	}
	updateControlsLayout();
	compactMode = doc.compactMode;
	compactModeCheckbox->blockSignals(true);
	compactModeCheckbox->setChecked(compactMode);
	compactModeCheckbox->blockSignals(false);
	updateToolbarIcons();
	showEndTimeOnDock = doc.showEndTimeOnDock;
	showEndTimeCheckbox->blockSignals(true);
	showEndTimeCheckbox->setChecked(showEndTimeOnDock);
	showEndTimeCheckbox->blockSignals(false);
	pixelsPerSecond = std::isfinite(doc.zoomPixelsPerSecond) && doc.zoomPixelsPerSecond > 0
				  ? std::clamp(doc.zoomPixelsPerSecond, 0.001, 1000.0)
				  : 100.0;
	scheduler->seek(doc.currentTimeMs);
}

void TimelineDock::setupUi()
{
	QVBoxLayout *mainLayout = new QVBoxLayout(this);

	// Compute playhead color
	playheadColor = computePlayheadColor();

	// Instantiate critical infrastructure early
	view = new TimelineCanvasView(this);
	scene = new TimelineCanvasScene(this, [this](QPainter *p, const QRectF &r) { paintTimelineBackground(p, r); });
	view->setScene(scene);

	timeModeBtn = new QPushButton(this);
	timeModeBtn->setObjectName("timeline-time-mode-btn");
	bpmModeBtn = new QPushButton(this);
	bpmModeBtn->setObjectName("timeline-bpm-mode-btn");

	// Unified Controls Row
	controlsLayout = new QHBoxLayout();
	controlsLayout->setContentsMargins(2, 2, 2, 2);
	controlsLayout->setAlignment(Qt::AlignVCenter);

	settingsButton = new QPushButton(this);
	settingsButton->setObjectName("timeline-settings-btn");
	settingsButton->setToolTip(obs_module_text("TimelineDock.Settings"));
	connect(settingsButton, &QPushButton::clicked, this, [this]() {
		QTimer::singleShot(0, this, [this]() {
			if (settingsMenu) {
				settingsMenu->popup(settingsButton->mapToGlobal(QPoint(0, settingsButton->height())));
			}
		});
	});
	auto createSeparator = [this]() {
		QFrame *line = new QFrame(this);
		line->setFrameShape(QFrame::VLine);
		line->setFrameShadow(QFrame::Sunken);
		return line;
	};
	settingsSeparator = createSeparator();
	playbackSeparator = createSeparator();
	zoomSeparator = createSeparator();
	clockZoomSeparator = createSeparator();
	clockZoomSeparator->setObjectName("timeline-clock-zoom-separator");
	addSeparator = createSeparator();
	modeSeparator = createSeparator();
	snapSeparator = createSeparator();

	// Playback Controls
	playButton = new QPushButton(obs_module_text("TimelineDock.Play"), this);
	playButton->setObjectName("timeline-play-btn");
	playButton->setToolTip(obs_module_text("TimelineDock.StartPlayback"));
	stopButton = new QPushButton(obs_module_text("TimelineDock.Stop"), this);
	stopButton->setObjectName("timeline-stop-btn");
	stopButton->setToolTip(obs_module_text("TimelineDock.StopPlayback"));
	recordAutomationButton = new QPushButton(obs_module_text("TimelineDock.RecordAutomation"), this);
	recordAutomationButton->setObjectName("timeline-record-automation-btn");
	recordAutomationButton->setCheckable(true);
	recordAutomationButton->setAccessibleName(obs_module_text("TimelineDock.RecordAutomation"));
	recordAutomationButton->setStyleSheet("QPushButton:checked { background-color: palette(highlight); }");
	connect(recordAutomationButton, &QPushButton::toggled, this, [this] { updateRecordButtonIcon(); });
	recordAutomationButton->setToolTip(obs_module_text("TimelineDock.RecordAutomationTooltip"));
	zoomOutButton = new QPushButton("-", this);
	zoomOutButton->setObjectName("timeline-zoom-out-btn");
	zoomOutButton->setToolTip(obs_module_text("TimelineDock.ZoomOut"));
	zoomInButton = new QPushButton("+", this);
	zoomInButton->setObjectName("timeline-zoom-in-btn");
	zoomInButton->setToolTip(obs_module_text("TimelineDock.ZoomIn"));
	addEventButton = new QPushButton(obs_module_text("TimelineDock.AddEvent"), this);
	addEventButton->setObjectName("timeline-add-event-btn");
	addEventButton->setToolTip(obs_module_text("TimelineDock.AddEventTooltip"));

	connect(playButton, &QPushButton::clicked, this, &TimelineDock::onPlayClicked);
	connect(stopButton, &QPushButton::clicked, this, &TimelineDock::onStopClicked);
	connect(recordAutomationButton, &QPushButton::clicked, this, &TimelineDock::onRecordAutomationClicked);
	connect(zoomOutButton, &QPushButton::clicked, this, &TimelineDock::onZoomOutClicked);
	connect(zoomInButton, &QPushButton::clicked, this, &TimelineDock::onZoomInClicked);
	connect(addEventButton, &QPushButton::clicked, this, &TimelineDock::onAddEventClicked);

	// Time Display — custom monospace timecode widget
	timecodeDisplay = new TimecodeDisplay(this);
	timecodeDisplay->setStatusColor(ThemeIcons::getThemeStatusColor(this));
	timecodeDisplay->setToolTip("Current timeline position");

	// Zoom label (overlay on viewport)
	zoomLabel = new QLabel(this);
	zoomLabel->setToolTip("Current zoom level");
	zoomLabel->setStyleSheet(
		"QLabel { background-color: palette(window); color: palette(text); padding: 2px 6px; border-radius: 3px; }");

	// Hover time label (overlay on viewport, shows time at cursor)
	hoverTimeLabel = new QLabel(this);
	hoverTimeLabel->setStyleSheet(
		"QLabel { background-color: palette(window); color: palette(text); padding: 2px 6px; border-radius: 3px; }");
	QFont hoverFont = hoverTimeLabel->font();
	hoverFont.setPointSize(11);
	hoverFont.setBold(true);
	hoverTimeLabel->setFont(hoverFont);
	hoverTimeLabel->hide();

	// Options
	snapCheckbox = new QPushButton(this);
	snapCheckbox->setObjectName("timeline-snap-toggle");
	snapCheckbox->setCheckable(true);
	snapCheckbox->setToolTip(obs_module_text("TimelineDock.SnapTooltip"));
	connect(snapCheckbox, &QPushButton::toggled, this, &TimelineDock::onSnapToggled);

	snapIntervalCombo = new QComboBox(this);
	snapIntervalCombo->addItem("100 ms", 100);
	snapIntervalCombo->addItem("250 ms", 250);
	snapIntervalCombo->addItem("500 ms", 500);
	snapIntervalCombo->addItem("1 s", 1000);
	snapIntervalCombo->setCurrentIndex(2); // default: 500 ms
	snapIntervalCombo->setToolTip("Snap interval");
	connect(snapIntervalCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		&TimelineDock::onSnapIntervalChanged);

	loopCheckbox = new QPushButton(this);
	loopCheckbox->setObjectName("timeline-loop-toggle");
	loopCheckbox->setCheckable(true);
	loopCheckbox->setToolTip(obs_module_text("TimelineDock.LoopTooltip"));
	connect(loopCheckbox, &QPushButton::toggled, this, &TimelineDock::onLoopToggled);

	QString iconToggleStyle = "QPushButton { padding: 4px; }"
				  "QPushButton:checked { background-color: palette(highlight); "
				  "color: palette(highlighted-text); }";
	snapCheckbox->setStyleSheet(iconToggleStyle);
	loopCheckbox->setStyleSheet(iconToggleStyle);

	// Refresh icon colors when checkable toolbar buttons change state
	// (so the baked SVG color matches the new background + uses the right palette role for readability)
	auto refreshIconColors = [this]() {
		updateToolbarIcons();
	};
	connect(snapCheckbox, &QPushButton::toggled, this, refreshIconColors);
	connect(loopCheckbox, &QPushButton::toggled, this, refreshIconColors);
	connect(timeModeBtn, &QPushButton::toggled, this, refreshIconColors);
	connect(bpmModeBtn, &QPushButton::toggled, this, refreshIconColors);

	centerControlsCheckbox = new QCheckBox(obs_module_text("TimelineDock.CenterControls"), this);
	centerControlsCheckbox->setObjectName("timeline-center-controls");
	centerControlsCheckbox->setChecked(centerControls);
	centerControlsCheckbox->setToolTip("Center controls in the interface");
	connect(centerControlsCheckbox, &QCheckBox::toggled, this, &TimelineDock::onCenterControlsToggled);

	bpmSpinbox = new QDoubleSpinBox(this);
	bpmSpinbox->setRange(10, 300);
	bpmSpinbox->setValue(120);
	bpmSpinbox->setSuffix(" bpm");
	bpmSpinbox->setToolTip("Beats Per Minute");
	connect(bpmSpinbox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &TimelineDock::onBpmChanged);

	endTimeSpinbox = new QDoubleSpinBox(this);
	endTimeSpinbox->setRange(0, 3600); // Up to 1 hour
	endTimeSpinbox->setValue(0);
	endTimeSpinbox->setDecimals(1);
	endTimeSpinbox->setSingleStep(1.0);
	endTimeSpinbox->setSuffix("s");
	endTimeSpinbox->setButtonSymbols(QAbstractSpinBox::NoButtons);
	endTimeSpinbox->setFixedWidth(50);
	endTimeSpinbox->setToolTip(obs_module_text("TimelineDock.EndTimeTooltip"));
	connect(endTimeSpinbox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
		&TimelineDock::onEndTimeChanged);

	saveButton = new QPushButton(obs_module_text("TimelineDock.Save"), this);
	saveButton->setToolTip(obs_module_text("TimelineDock.SaveTooltip"));
	saveButton->hide();
	connect(saveButton, &QPushButton::clicked, this, &TimelineDock::onSaveClicked);

	loadButton = new QPushButton(obs_module_text("TimelineDock.Load"), this);
	loadButton->setToolTip(obs_module_text("TimelineDock.LoadTooltip"));
	loadButton->hide();
	connect(loadButton, &QPushButton::clicked, this, &TimelineDock::onLoadClicked);

	endLabel = new QLabel(obs_module_text("TimelineDock.EndTime"), this);

	settingsMenu = new QMenu(this);
	settingsMenu->setObjectName("timeline-settings-menu");
	// Show native shortcut hints without registering a second shortcut.
	// The existing dock-local QShortcuts preserve their focus restrictions.
	undoAction = settingsMenu->addAction(
		QStringLiteral("%1\t%2").arg(obs_module_text("TimelineDock.UndoEdit"),
					     QKeySequence(QKeySequence::Undo).toString(QKeySequence::NativeText)),
		this, &TimelineDock::undoEdit);
	undoAction->setObjectName("timeline-undo-action");
	redoAction = settingsMenu->addAction(
		QStringLiteral("%1\t%2").arg(obs_module_text("TimelineDock.RedoEdit"),
					     QKeySequence(QKeySequence::Redo).toString(QKeySequence::NativeText)),
		this, &TimelineDock::redoEdit);
	redoAction->setObjectName("timeline-redo-action");
	connect(settingsMenu, &QMenu::aboutToShow, this, &TimelineDock::updateHistoryControls);
	updateHistoryControls();
	settingsMenu->addSeparator();
	settingsMenu->addAction(obs_module_text("TimelineDock.SaveTimeline"), this, &TimelineDock::onSaveClicked);
	settingsMenu->addAction(obs_module_text("TimelineDock.LoadTimeline"), this, &TimelineDock::onLoadClicked);
	auto *repairTargets =
		settingsMenu->addAction(tr("Repair missing cue targets…"), this, &TimelineDock::repairMissingTargets);
	repairTargets->setObjectName("timeline-repair-targets");
	connect(settingsMenu, &QMenu::aboutToShow, this,
		[this, repairTargets] { repairTargets->setEnabled(timelineReady() && rippleEditAllowed()); });
	if (storageFilePath.isEmpty()) {
		bankMenu = settingsMenu->addMenu(tr("Timelines"));
		bankMenu->setObjectName("timeline-bank-menu");
		connect(bankMenu, &QMenu::aboutToShow, this, [this] {
			bankMenu->clear();
			const bool editable = bankEditable();
			for (int i = 0; i < bank.size(); ++i) {
				auto *action = bankMenu->addAction(bank.at(i).name, this,
								   [this, i, generation = documentGeneration.load()] {
									   if (generation == documentGeneration.load())
										   changeBankEntry(i);
								   });
				action->setObjectName(QString("timeline-bank-entry-%1").arg(i));
				action->setCheckable(true);
				action->setChecked(i == activeBankEntry);
				action->setEnabled(editable && i != activeBankEntry);
			}
			bankMenu->addSeparator();
			auto *create = bankMenu->addAction(tr("New timeline…"), this, &TimelineDock::createBankEntry);
			create->setObjectName("timeline-bank-new");
			create->setEnabled(editable && bank.size() < 32);
			auto *rename = bankMenu->addAction(tr("Rename current…"), this, &TimelineDock::renameBankEntry);
			rename->setObjectName("timeline-bank-rename");
			rename->setEnabled(editable);
			auto *remove = bankMenu->addAction(tr("Remove current…"), this, &TimelineDock::removeBankEntry);
			remove->setEnabled(editable && bank.size() > 1);
			auto *legacy = bankMenu->addAction(tr("Import legacy global timeline…"), this,
							   &TimelineDock::importLegacyTimeline);
			legacy->setObjectName("timeline-bank-legacy");
			legacy->setEnabled(editable && QFileInfo::exists(configFilePath()));
		});
	}
	auto *musicMenu = settingsMenu->addMenu(tr("Music intent cues"));
	musicIntentStatus = musicMenu->addAction(tr("No cue track loaded"));
	musicIntentStatus->setEnabled(false);
	musicMenu->addAction(tr("Import intent.timeline.json…"), this, [this] {
		const auto generation = documentGeneration.load();
		const auto file = QFileDialog::getOpenFileName(this, tr("Import authored music cues"), {}, tr("JSON files (*.json)"));
		if (!file.isEmpty() && generation == documentGeneration.load() && timelineReady() &&
		    !importMusicIntentFile(file))
			QMessageBox::warning(this, tr("Music intent cues"), tr("Invalid cue file. Previous track retained."));
	});
	musicMenu->addAction(tr("Clear cue track"), this, &TimelineDock::clearMusicIntent);
	auto *clockMenu = musicMenu->addMenu(tr("Musical clock source"));
	connect(clockMenu, &QMenu::aboutToShow, this, [this, clockMenu] {
		clockMenu->clear();
		auto *schedulerAction = clockMenu->addAction(tr("Timeline playhead"), this, [this] {
			bindMusicMediaSource({});
		});
		schedulerAction->setCheckable(true);
		schedulerAction->setChecked(musicMediaUuid.isEmpty());
		struct Picker {
			TimelineDock *dock;
			QMenu *menu;
			QString selected;
			bool found = false;
		} picker{this, clockMenu, musicMediaUuid};
		obs_enum_sources([](void *opaque, obs_source_t *source) {
			auto &p = *static_cast<Picker *>(opaque);
			if (musicMediaFile(source).isEmpty())
				return true;
			const auto uuid = QString::fromUtf8(obs_source_get_uuid(source));
			auto *action = p.menu->addAction(QString::fromUtf8(obs_source_get_name(source)), p.dock,
				[dock = p.dock, uuid] {
					if (!dock->bindMusicMediaSource(uuid))
						QMessageBox::warning(dock, tr("Musical clock source"), tr("Local media unavailable. Previous binding retained."));
				});
			action->setCheckable(true);
			action->setChecked(uuid == p.selected);
			p.found |= uuid == p.selected;
			return true;
		}, &picker);
		if (!musicMediaUuid.isEmpty() && !picker.found) {
			auto *missing = clockMenu->addAction(tr("Bound media unavailable"));
			missing->setEnabled(false);
		}
	});


	auto *fitAction =
		settingsMenu->addAction(obs_module_text("TimelineDock.ZoomFit"), this, &TimelineDock::onZoomFitClicked);
	fitAction->setObjectName("timeline-zoom-fit-action");
	settingsMenu->addSeparator();
	QMenu *integrationsMenu = settingsMenu->addMenu(obs_module_text("TimelineDock.Integrations"));
	connect(integrationsMenu, &QMenu::aboutToShow, this, [integrationsMenu]() {
		auto &integrations = PluginIntegrations::instance();
		integrations.refreshLoadedModules();
		integrations.populateMenu(*integrationsMenu);
	});
	settingsMenu->addSeparator();

	// Embed centerControlsCheckbox in the menu
	QWidgetAction *centerAction = new QWidgetAction(settingsMenu);
	centerAction->setDefaultWidget(centerControlsCheckbox);
	settingsMenu->addAction(centerAction);

	// Alternating background checkbox
	alternatingBgCheckbox = new QCheckBox(obs_module_text("TimelineDock.AltBackground"), this);
	alternatingBgCheckbox->setToolTip(obs_module_text("TimelineDock.AltBackgroundTooltip"));
	connect(alternatingBgCheckbox, &QCheckBox::toggled, this, [this](bool checked) {
		alternatingBg = checked;
		drawGrid();
		debounceSaveTimer->start();
	});
	QWidgetAction *altBgAction = new QWidgetAction(settingsMenu);
	altBgAction->setDefaultWidget(alternatingBgCheckbox);
	settingsMenu->addAction(altBgAction);

	// Compact mode checkbox (shrinks event icons to toolbar button size)
	compactModeCheckbox = new QCheckBox(obs_module_text("TimelineDock.CompactMode"), this);
	compactModeCheckbox->setObjectName("timeline-compact-mode");
	compactModeCheckbox->setToolTip(obs_module_text("TimelineDock.CompactModeTooltip"));
	compactModeCheckbox->setChecked(compactMode);
	connect(compactModeCheckbox, &QCheckBox::toggled, this, [this](bool checked) {
		compactMode = checked;
		updateToolbarIcons();
		updateLayout();
		debounceSaveTimer->start();
	});
	QWidgetAction *compactAction = new QWidgetAction(settingsMenu);
	compactAction->setDefaultWidget(compactModeCheckbox);
	settingsMenu->addAction(compactAction);

	showRecordCheckbox = new QCheckBox(obs_module_text("TimelineDock.ShowRecordButton"), this);
	showRecordCheckbox->setObjectName("timeline-show-record");
	showRecordCheckbox->setChecked(showRecordButton);
	connect(showRecordCheckbox, &QCheckBox::toggled, this, [this](bool checked) {
		if (automationRecorder.active()) {
			const QSignalBlocker blocker(showRecordCheckbox);
			showRecordCheckbox->setChecked(showRecordButton);
			return;
		}
		showRecordButton = checked;
		updateControlsLayout();
		debounceSaveTimer->start();
	});
	auto *recordAction = new QWidgetAction(settingsMenu);
	recordAction->setDefaultWidget(showRecordCheckbox);
	settingsMenu->addAction(recordAction);

	settingsMenu->addSeparator();
	QWidget *endContainer = new QWidget(settingsMenu);
	QHBoxLayout *endLayout = new QHBoxLayout(endContainer);
	endLayout->setContentsMargins(13, 2, 13, 2);
	endLayout->setSpacing(10);

	QLabel *menuEndLabel = new QLabel(obs_module_text("TimelineDock.EndTime"), endContainer);
	endLayout->addWidget(menuEndLabel);

	QDoubleSpinBox *menuEndTimeSpinbox = new QDoubleSpinBox(endContainer);
	menuEndTimeSpinbox->setRange(0, 3600);
	menuEndTimeSpinbox->setDecimals(1);
	menuEndTimeSpinbox->setSuffix("s");
	menuEndTimeSpinbox->setButtonSymbols(QAbstractSpinBox::NoButtons);
	menuEndTimeSpinbox->setFixedWidth(50);
	menuEndTimeSpinbox->setValue(endTimeSpinbox->value());

	// Sync both spinboxes
	connect(endTimeSpinbox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), menuEndTimeSpinbox,
		&QDoubleSpinBox::setValue);
	connect(menuEndTimeSpinbox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), endTimeSpinbox,
		&QDoubleSpinBox::setValue);

	endLayout->addWidget(menuEndTimeSpinbox);

	showEndTimeCheckbox = new QCheckBox(obs_module_text("TimelineDock.ShowOnDock"), endContainer);
	showEndTimeCheckbox->setChecked(showEndTimeOnDock);
	connect(showEndTimeCheckbox, &QCheckBox::toggled, this, [this](bool checked) {
		showEndTimeOnDock = checked;
		updateControlsLayout();
		debounceSaveTimer->start();
	});
	endLayout->addWidget(showEndTimeCheckbox);

	QWidgetAction *endAction = new QWidgetAction(settingsMenu);
	endAction->setDefaultWidget(endContainer);
	settingsMenu->addAction(endAction);

	// Grid mode selector (Time vs BPM)
	gridTypeCombo = new QComboBox(this);
	gridTypeCombo->addItem(obs_module_text("TimelineDock.GridTime"), 0);
	gridTypeCombo->addItem(obs_module_text("TimelineDock.GridBPM"), 1);
	gridTypeCombo->setToolTip(obs_module_text("TimelineDock.GridTooltip"));
	connect(gridTypeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		&TimelineDock::onGridModeChanged);

	QWidgetAction *gridTypeAction = new QWidgetAction(settingsMenu);
	gridTypeAction->setDefaultWidget(gridTypeCombo);
	settingsMenu->addAction(gridTypeAction);

	// Note length selector (for BPM mode)
	noteLengthCombo = new QComboBox(this);
	noteLengthCombo->addItem(obs_module_text("TimelineDock.NoteWhole"), 4.0);
	noteLengthCombo->addItem(obs_module_text("TimelineDock.NoteHalf"), 2.0);
	noteLengthCombo->addItem(obs_module_text("TimelineDock.NoteQuarter"), 1.0);
	noteLengthCombo->addItem(obs_module_text("TimelineDock.NoteEighth"), 0.5);
	noteLengthCombo->addItem(obs_module_text("TimelineDock.NoteSixteenth"), 0.25);
	noteLengthCombo->addItem(obs_module_text("TimelineDock.Note32nd"), 0.125);
	noteLengthCombo->setToolTip(obs_module_text("TimelineDock.NoteTooltip"));
	noteLengthCombo->setCurrentIndex(2); // Default: quarter note
	connect(noteLengthCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		&TimelineDock::onNoteLengthChanged);

	QWidgetAction *noteLengthAction = new QWidgetAction(settingsMenu);
	noteLengthAction->setDefaultWidget(noteLengthCombo);
	settingsMenu->addAction(noteLengthAction);

	// Initially hidden; shown when BPM mode is active
	noteLengthCombo->setVisible(false);

	// Create mode toggle (Time/BPM) buttons
	setupModeToggle();

	// Keep the zoom buttons joined. History lives in the menu.
	auto joinedButtons = [this](const char *name, QPushButton *left, QPushButton *right) {
		auto *container = new QWidget(this);
		container->setObjectName(name);
		auto *row = new QHBoxLayout(container);
		row->setSizeConstraint(QLayout::SetFixedSize);
		row->setSpacing(0);
		row->setContentsMargins(0, 0, 0, 0);
		left->setStyleSheet("QPushButton { border-top-right-radius: 0px; border-bottom-right-radius: 0px; "
				    "border-right: none; padding: 1px; }");
		right->setStyleSheet("QPushButton { border-top-left-radius: 0px; border-bottom-left-radius: 0px; "
				     "border-left: none; padding: 1px; }");
		row->addWidget(left);
		row->addWidget(right);
		return container;
	};
	zoomToggleContainer = joinedButtons("timeline-zoom-container", zoomOutButton, zoomInButton);

	updateToolbarIcons();
	updateZoomLabel();

	updateControlsLayout();

	mainLayout->addLayout(controlsLayout);

	zoomLabel->setParent(view->viewport());
	zoomLabel->raise();
	hoverTimeLabel->setParent(view->viewport());
	hoverTimeLabel->raise();
	view->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

	// Initial scene rect - height will be updated in resizeEvent
	scene->setSceneRect(0, 0, 5000, view->height());

	// Install event filter for scrubbing handling on viewport
	view->installEventFilter(this);
	view->viewport()->installEventFilter(this);
	view->viewport()->setMouseTracking(true);
	pinnedRuler = new PinnedTimelineRuler(view->viewport(), [this](QPainter *p) { paintPinnedRuler(p); });
	pinnedRuler->setGeometry(0, 0, view->viewport()->width(), 20);
	pinnedRuler->show();
	pinnedRuler->raise();
	connect(view->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
		updateZoomLabelPosition();
		pinnedRuler->update();
	});
	connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
		pinnedRuler->raise();
		pinnedRuler->update();
	});

	// Playhead — main line, slightly thicker and crisp
	QPen playheadPen(playheadColor, 2);
	playheadPen.setCosmetic(true);
	playheadItem = scene->addLine(0, 20, 0, view->height(), playheadPen);
	playheadItem->setZValue(100);

	// Drag Guide (hidden by default)
	QPen dragPen(palette().color(QPalette::Highlight), 1, Qt::DashLine);
	dragPen.setCosmetic(true);
	dragGuideItem = scene->addLine(0, 20, 0, view->height(), dragPen);
	dragGuideItem->setZValue(110);
	dragGuideItem->setVisible(false);

	// Playhead grab handle (pixmap-based, for actual mouse interaction)
	playheadGrabHandle = scene->addPixmap(QPixmap());
	playheadGrabHandle->setZValue(101);
	playheadGrabHandle->setCursor(Qt::SizeHorCursor);

	// Playhead handle (triangle glyph) for easier grabbing
	playheadHandle = scene->addSimpleText(QString::fromUtf8("\xE2\x96\xBC")); // ▼ down triangle
	playheadHandle->setBrush(QBrush(playheadColor));
	QFont handleFont = playheadHandle->font();
	handleFont.setPointSize(10);
	handleFont.setBold(true);
	playheadHandle->setFont(handleFont);
	playheadHandle->setZValue(101);
	playheadHandle->setFlag(QGraphicsItem::ItemIgnoresTransformations);
	playheadHandle->setAcceptedMouseButtons(Qt::NoButton);

	// Keyboard shortcuts
	QShortcut *spaceShortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
	spaceShortcut->setContext(Qt::WidgetWithChildrenShortcut);
	connect(spaceShortcut, &QShortcut::activated, this, [this]() {
		QWidget *focusWidget = QApplication::focusWidget();
		if (focusWidget && (qobject_cast<QLineEdit *>(focusWidget) || qobject_cast<QComboBox *>(focusWidget))) {
			return;
		}
		onPlayClicked();
	});
	new QShortcut(QKeySequence(Qt::Key_Delete), this, [this]() { deleteSelectedEvents(); });
	new QShortcut(QKeySequence(Qt::Key_Home), this, [this]() { scheduler->seek(0); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_C), this, [this]() { copySelectedEvents(); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_V), this, [this]() { pasteEvents(); });
	// Limit editor history shortcuts to this dock, not the whole OBS window.
	auto historyShortcut = [this](QKeySequence::StandardKey key, void (TimelineDock::*action)()) {
		auto *shortcut = new QShortcut(key, this);
		shortcut->setContext(Qt::WidgetWithChildrenShortcut);
		connect(shortcut, &QShortcut::activated, this, [this, action] {
			auto *focus = QApplication::focusWidget();
			if (qobject_cast<QLineEdit *>(focus) || qobject_cast<QComboBox *>(focus) ||
			    qobject_cast<QAbstractSpinBox *>(focus))
				return;
			(this->*action)();
		});
	};
	historyShortcut(QKeySequence::Undo, &TimelineDock::undoEdit);
	historyShortcut(QKeySequence::Redo, &TimelineDock::redoEdit);

	// Initial layout
	blog(LOG_INFO, "[Timeline] ├─ UI layout initialized");
	updateLayout();

	mainLayout->addWidget(view);
}

void TimelineDock::updateControlsLayout()
{
	if (!controlsLayout || !scene || !view)
		return;

	struct UpdatesGuard {
		QWidget *widget;
		bool updatesEnabled;
		~UpdatesGuard() { widget->setUpdatesEnabled(updatesEnabled); }
	} updatesGuard{this, updatesEnabled()};
	setUpdatesEnabled(false); // Prevent flicker from hide/show cycle

	// Clear layout (but don't delete widgets!)
	QLayoutItem *child;
	while ((child = controlsLayout->takeAt(0)) != 0) {
		if (child->widget()) {
			child->widget()->hide(); // Hide widgets so they don't appear floating
		}
		delete child;
	}

	auto show = [](QWidget *w) {
		w->show();
		return w;
	};

	bpmSpinbox->hide();
	noteLengthCombo->hide();
	snapIntervalCombo->hide();

	controlsLayout->addWidget(show(settingsButton));
	controlsLayout->addWidget(show(settingsSeparator));
	controlsLayout->addWidget(show(addEventButton));
	controlsLayout->addWidget(show(addSeparator));
	if (centerControls) {
		controlsLayout->addStretch();
	}
	controlsLayout->addWidget(show(playButton));
	controlsLayout->addWidget(show(stopButton));
	if (showRecordButton)
		controlsLayout->addWidget(show(recordAutomationButton));
	else
		recordAutomationButton->hide();
	controlsLayout->addWidget(show(playbackSeparator));

	// Time display sits close to playback controls (no large stretches)
	controlsLayout->addWidget(show(timecodeDisplay));
	controlsLayout->addWidget(show(clockZoomSeparator));

	controlsLayout->addWidget(show(zoomToggleContainer));
	controlsLayout->addWidget(show(zoomSeparator));
	controlsLayout->addStretch();
	controlsLayout->addWidget(show(modeToggleContainer));
	if (gridToBpm) {
		controlsLayout->addWidget(show(bpmSpinbox));
	}
	controlsLayout->addWidget(show(modeSeparator));
	controlsLayout->addWidget(show(snapCheckbox));
	if (gridToBpm) {
		controlsLayout->addWidget(show(noteLengthCombo));
	} else {
		controlsLayout->addWidget(show(snapIntervalCombo));
	}
	controlsLayout->addWidget(show(snapSeparator));
	if (showEndTimeOnDock) {
		controlsLayout->addWidget(show(endLabel));
		controlsLayout->addWidget(show(endTimeSpinbox));
	}
	controlsLayout->addWidget(show(loopCheckbox));
	updateDependentControlStates();
	zoomLabel->show();
	updateZoomLabelPosition();
}

void TimelineDock::updateDependentControlStates()
{
	const bool snapSettingsEnabled = snapCheckbox->isChecked();
	snapIntervalCombo->setEnabled(snapSettingsEnabled);
	noteLengthCombo->setEnabled(snapSettingsEnabled);

	const bool hasEndTime = endTimeSpinbox->value() > 0.0;
	if (!hasEndTime && loopCheckbox->isChecked()) {
		loopCheckbox->setChecked(false);
	}
	loopCheckbox->setEnabled(hasEndTime);
}

void TimelineDock::updateZoomLabelPosition()
{
	if (!zoomLabel || !view || !view->viewport())
		return;

	zoomLabel->adjustSize();
	const int margin = 8;
	const QSize size = zoomLabel->sizeHint();
	const QRect viewportRect = view->viewport()->rect();
	zoomLabel->setGeometry(viewportRect.right() - size.width() - margin,
			       viewportRect.bottom() - size.height() - margin, size.width(), size.height());
	zoomLabel->raise();
}

void TimelineDock::seekToSceneX(double x)
{
	if (!scheduler)
		return;

	double timeMs = (x / pixelsPerSecond) * 1000.0;
	if (timeMs < 0.0)
		timeMs = 0.0;
	scheduler->seek(timeMs);
	if (scheduler->isPlaying())
		updateVisualTime(scheduler->getCurrentTime());
}

void TimelineDock::onZoomInClicked()
{
	// Find the first level strictly greater than current
	auto it = std::upper_bound(ZOOM_LEVELS.begin(), ZOOM_LEVELS.end(), pixelsPerSecond + 0.01);
	if (it != ZOOM_LEVELS.end()) {
		pixelsPerSecond = *it;
		updateLayout();
		updateZoomLabel();
		debounceSaveTimer->start();
	}
}

void TimelineDock::onZoomOutClicked()
{
	// Find the first level greater or equal, then go back one
	auto it = std::lower_bound(ZOOM_LEVELS.begin(), ZOOM_LEVELS.end(), pixelsPerSecond - 0.01);
	if (it != ZOOM_LEVELS.begin()) {
		--it;
		pixelsPerSecond = *it;
		updateLayout();
		updateZoomLabel();
		debounceSaveTimer->start();
	}
}

void TimelineDock::onZoomFitClicked()
{
	if (isDragging || selectionGesture != SelectionGesture::None)
		return;
	double lastMs = std::max(0.0, scheduler->getEndTime());
	for (const auto &cue : model->getEvents()) {
		const double end = cue.timeMs + (cue.hasDuration && cue.type != TimelineEventType::FreezeTime
							 ? std::max(0.0, cue.durationMs)
							 : 0.0);
		if (std::isfinite(end))
			lastMs = std::max(lastMs, end);
	}
	// Reserve left padding and space for the rightmost bubble/short-span grip.
	const double available = std::max(1, view->viewport()->width() - 100);
	pixelsPerSecond = lastMs > 0 ? std::clamp(available * 1000.0 / lastMs, 0.001, 1000.0) : 100.0;
	updateLayout();
	view->horizontalScrollBar()->setValue(view->horizontalScrollBar()->minimum());
	updateZoomLabel();
	debounceSaveTimer->start();
}

void TimelineDock::onSnapIntervalChanged(int index)
{
	Q_UNUSED(index);
	if (!gridToBpm) {
		manualSnapIntervalMs = snapIntervalCombo->currentData().toDouble();
		drawGrid();
	}
	if (snapEnabled && !gridToBpm) {
		for (TimelineEventItem *item : eventItemMap) {
			if (item) {
				item->setSnapInterval(manualSnapIntervalMs);
			}
		}
	}
	debounceSaveTimer->start();
}

void TimelineDock::onGridModeChanged(int index)
{
	gridToBpm = (index == 1);

	// Show/hide note length selector in menu
	noteLengthCombo->setVisible(gridToBpm);

	// Update main toolbar layout (shows/hides snap interval controls)
	updateControlsLayout();

	// If switching to Time mode, restore manual interval in combo
	if (!gridToBpm) {
		for (int i = 0; i < snapIntervalCombo->count(); i++) {
			if (snapIntervalCombo->itemData(i).toDouble() == manualSnapIntervalMs) {
				snapIntervalCombo->setCurrentIndex(i);
				break;
			}
		}
	}

	applySnapIntervalToItems();
	drawGrid();

	// Sync toggle buttons to match new state
	if (timeModeBtn && bpmModeBtn) {
		timeModeBtn->blockSignals(true);
		bpmModeBtn->blockSignals(true);
		timeModeBtn->setChecked(!gridToBpm);
		bpmModeBtn->setChecked(gridToBpm);
		timeModeBtn->blockSignals(false);
		bpmModeBtn->blockSignals(false);
	}
	debounceSaveTimer->start();
}

namespace {
// Local, normal-speed FFmpeg sources expose a recording-relative clock.
// Do not claim a network/live/playlist clock identifies the authored song.
QString musicMediaFile(obs_source_t *source)
{
	if (!source || obs_source_removed(source) || !obs_source_enabled(source) ||
	    QString::fromUtf8(obs_source_get_unversioned_id(source)) != QStringLiteral("ffmpeg_source"))
		return {};
	auto *settings = obs_source_get_settings(source);
	if (!settings)
		return {};
	const auto path = obs_data_get_bool(settings, "is_local_file") &&
				  obs_data_get_int(settings, "speed_percent") == 100
				  ? QString::fromUtf8(obs_data_get_string(settings, "local_file"))
				  : QString();
	obs_data_release(settings);
	return path;
}
}

bool TimelineDock::bindMusicMediaSource(const QString &uuid)
{
	if (uuid.isEmpty()) {
		musicMediaUuid.clear();
		musicMediaPath.clear();
		return true;
	}
	auto *source = obs_get_source_by_uuid(uuid.toUtf8().constData());
	const auto path = musicMediaFile(source);
	if (source)
		obs_source_release(source);
	if (path.isEmpty() || !QFileInfo(path).isFile())
		return false;
	musicMediaUuid = uuid;
	musicMediaPath = path;
	return true;
}

mqr_musical_transport_v1 TimelineDock::musicalTransportSnapshot() const
{
	if (!timelineReady())
		return {};
	if (!musicMediaUuid.isEmpty()) {
		auto *source = obs_get_source_by_uuid(musicMediaUuid.toUtf8().constData());
		mqr_musical_transport_v1 out{};
		if (source && musicMediaFile(source) == musicMediaPath) {
			const auto state = obs_source_media_get_state(source);
			if (state == OBS_MEDIA_STATE_PLAYING || state == OBS_MEDIA_STATE_PAUSED) {
				const auto duration = obs_source_media_get_duration(source);
				const auto position = obs_source_media_get_time(source);
				// State may change while the source is being read.
				if (duration > 0 && position >= 0 && position <= duration &&
				    state == obs_source_media_get_state(source))
					out = {os_gettime_ns(), double(position), double(duration), bpm,
					       uint32_t(state == OBS_MEDIA_STATE_PLAYING), 0, 4, 0};
			}
		}
		if (source)
			obs_source_release(source);
		return out; // Explicit binding never silently switches back to scheduler.
	}
	return {os_gettime_ns(),
		std::max(0.0, scheduler->getCurrentTime()),
		std::max(0.0, scheduler->getEndTime()),
		bpm,
		uint32_t(scheduler->isPlaying()),
		uint32_t(scheduler->isFrozen()),
		4,
		0};
}

bool TimelineDock::importMusicIntentFile(const QString &fileName)
{
	if (!timelineReady())
		return false;
	QFile file(fileName);
	if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024 ||
	    !musicIntent.load(file.read(8 * 1024 * 1024 + 1)))
		return false;
	if (musicIntentStatus)
		musicIntentStatus->setText(tr("%1 authored cues · session only").arg(musicIntent.size()));
	return true;
}

void TimelineDock::clearMusicIntent()
{
	musicIntent.clear();
	bindMusicMediaSource({});
	if (musicIntentStatus)
		musicIntentStatus->setText(tr("No cue track loaded"));
}

synapse_music_intent_v1 TimelineDock::musicIntentSnapshot(const mqr_musical_transport_v1 &clock) const
{
	synapse_music_intent_v1 out{};
	if (!musicIntent.size() || !clock.timestamp_ns)
		return out;
	out.version = 1;
	out.size = sizeof(out);
	out.timestamp_ns = clock.timestamp_ns;
	out.position_ms = clock.position_ms;
	const auto levels = musicIntent.levels(clock.position_ms, clock.playing && !clock.frozen);
	std::copy(levels.begin(), levels.end(), out.levels);
	return out;
}

void TimelineDock::onBpmChanged(double value)
{
	bpm = value;
	if (gridToBpm) {
		applySnapIntervalToItems();
		drawGrid();
	}
	debounceSaveTimer->start();
}

void TimelineDock::onNoteLengthChanged(int index)
{
	QVariant data = noteLengthCombo->itemData(index);
	bool ok;
	double beats = data.toDouble(&ok);
	if (ok) {
		noteLengthBeats = beats;
		if (gridToBpm) {
			applySnapIntervalToItems();
			drawGrid();
		}
		debounceSaveTimer->start();
	}
}

void TimelineDock::onCenterControlsToggled(bool checked)
{
	centerControls = checked;
	updateControlsLayout();
	debounceSaveTimer->start();
}

void TimelineDock::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	updateViewportGeometry();
}

void TimelineDock::updateViewportGeometry()
{
	if (!view || !scene)
		return;
	// Reserve enough room for one event plus ruler, hover/selection
	// padding, frame and horizontal scrollbar. More lanes scroll instead
	// of imposing an unbounded minimum height on the OBS main window.
	const int bubble = compactMode ? TimelineEventItem::COMPACT_SIZE : TimelineEventItem::ITEM_SIZE;
	const int minimumViewport = 30 + bubble + TimelineEventItem::VISUAL_PADDING;
	const int minHeight =
		minimumViewport + view->horizontalScrollBar()->sizeHint().height() + 2 * view->frameWidth();
	if (view->minimumHeight() != minHeight)
		view->setMinimumHeight(minHeight);
	const double height = std::max({static_cast<double>(view->viewport()->height()),
					static_cast<double>(minimumViewport), eventContentHeight});
	const double right = std::max({5000.0, 300.0 * pixelsPerSecond, eventContentRight + 24.0,
				       scheduler->getEndTime() * pixelsPerSecond / 1000.0 + 24.0});
	scene->setSceneRect(-20, 0, right + 20, height);
	for (auto *lineItem : {playheadItem, dragGuideItem}) {
		if (lineItem) {
			QLineF line = lineItem->line();
			line.setP2(QPointF(line.x1(), height));
			lineItem->setLine(line);
		}
	}
	drawGrid();
	updateEndMarker();
	updateZoomLabelPosition();
	if (pinnedRuler) {
		pinnedRuler->setGeometry(0, 0, view->viewport()->width(), 20);
		pinnedRuler->raise();
		pinnedRuler->update();
	}
}

// Helper to update event items
void TimelineDock::updateLayout()
{
	if (!view || !view->viewport() || !scene) {
		blog(LOG_WARNING, "[Timeline] └─ updateLayout called before UI init");
		return;
	}

	// 1. Update scene rect
	// Start scene at x = -20 to provide a small padding area before 0s,
	// allowing the first half of a marker placed at 0s to be visible and grabbable.
	scene->setSceneRect(-20, 0, std::max(5000.0, 300.0 * pixelsPerSecond) + 20, view->viewport()->height());

	// Recompute lanes whenever the bubble width or time scale changes.
	// Reuse existing graphics items, preserving their identity/selection.
	if (!eventItemMap.isEmpty() || !model->getEvents().empty())
		rebuildEventItems();
	updateViewportGeometry();

	// 3. Redraw ruler and grid
	drawRuler();
	drawGrid();
	updateEndMarker();

	// 4. Update playhead
	updatePlayhead(scheduler->getCurrentTime());
}

void TimelineDock::drawRuler()
{
	if (scene)
		scene->invalidate(QRectF(), QGraphicsScene::BackgroundLayer);
	if (pinnedRuler)
		pinnedRuler->update();
}

void TimelineDock::previewDurationResize(double sceneX)
{
	if (resizingEventId.isEmpty())
		return;
	const double delta = (sceneX - resizePressX) * 1000.0 / pixelsPerSecond;
	resizePreviewMs = std::abs(delta) < 1e-6
				  ? resizeInitialMs
				  : std::clamp(snapTimeMs(resizeStartMs + resizeInitialMs + delta) - resizeStartMs,
					       10.0, std::max(3600000.0, resizeInitialMs));
	if (auto *item = eventItemMap.value(resizingEventId))
		item->setDuration(resizePreviewMs);
	if (dragGuideItem) {
		const double x = (resizeStartMs + resizePreviewMs) * pixelsPerSecond / 1000.0;
		dragGuideItem->setLine(x, 0, x, scene->sceneRect().height());
		dragGuideItem->setVisible(true);
	}
}

void TimelineDock::finishDurationResize(bool commit)
{
	if (resizingEventId.isEmpty())
		return;
	const auto id = resizingEventId;
	resizingEventId.clear();
	isDragging = false;
	if (dragGuideItem)
		dragGuideItem->setVisible(false);
	view->viewport()->unsetCursor();
	const auto current = model->findEventById(id);
	if (commit && !scheduler->isPlaying() && current && current->hasDuration && current->timeMs == resizeStartMs &&
	    current->durationMs == resizeInitialMs && resizePreviewMs != resizeInitialMs) {
		auto changed = *current;
		changed.durationMs = resizePreviewMs;
		model->replaceEventById(id, changed);
	}
	// Restore the committed model on cancel or concurrent edits, and apply
	// deferred rebuilds. The drag never mutates scheduler/model state.
	rebuildEventItems();
	updateHistoryControls();
}

void TimelineDock::beginMarquee(const QPoint &point, Qt::KeyboardModifiers modifiers)
{
	selectionGesture = SelectionGesture::Marquee;
	gesturePress = point;
	gestureMoved = false;
	marqueeModifiers = modifiers;
	originalSelection.clear();
	for (auto *item : eventItemMap)
		if (item && item->isSelected())
			originalSelection.insert(item->getEventId());
	if (!marqueeBand) {
		marqueeBand = new QRubberBand(QRubberBand::Rectangle, view->viewport());
		marqueeBand->setAttribute(Qt::WA_TransparentForMouseEvents);
	}
	view->setFocus();
}

bool TimelineDock::beginGroupDrag(TimelineEventItem *anchor, const QPoint &point)
{
	if (!anchor->isSelected() || scheduler->isPlaying())
		return false;
	groupOriginalTimes.clear();
	for (const auto &cue : model->getEvents())
		if (auto *item = eventItemMap.value(cue.id); item && item->isSelected())
			groupOriginalTimes.insert(cue.id, cue.timeMs);
	if (groupOriginalTimes.size() < 2) {
		groupOriginalTimes.clear();
		return false;
	}
	groupAnchorTime = groupOriginalTimes.value(anchor->getEventId());
	gesturePress = point;
	gestureSceneX = view->mapToScene(point).x();
	groupDelta = 0;
	gestureMoved = false;
	selectionGesture = SelectionGesture::Group;
	isDragging = true;
	view->setFocus();
	view->viewport()->setCursor(Qt::ClosedHandCursor);
	updateHistoryControls();
	return true;
}

void TimelineDock::previewSelectionGesture(const QPoint &point)
{
	if (selectionGesture == SelectionGesture::None)
		return;
	if (!gestureMoved && (point - gesturePress).manhattanLength() < QApplication::startDragDistance())
		return;
	gestureMoved = true;
	if (selectionGesture == SelectionGesture::Marquee) {
		const QRect area = QRect(gesturePress, point).normalized();
		marqueeBand->setGeometry(area);
		marqueeBand->show();
		marqueeBand->raise();
		if (pinnedRuler)
			pinnedRuler->raise();
		QSet<QString> hits;
		for (auto *graphics : scene->items(view->mapToScene(area), Qt::IntersectsItemShape))
			if (auto *item = dynamic_cast<TimelineEventItem *>(graphics))
				hits.insert(item->getEventId());
		for (auto *item : eventItemMap) {
			if (!item)
				continue;
			const bool hit = hits.contains(item->getEventId());
			const bool wasSelected = originalSelection.contains(item->getEventId());
			item->setSelected(marqueeModifiers.testFlag(Qt::ControlModifier) ? hit != wasSelected
					  : marqueeModifiers.testFlag(Qt::ShiftModifier) ? hit || wasSelected
											 : hit);
		}
		return;
	}

	double delta = (view->mapToScene(point).x() - gestureSceneX) * 1000.0 / pixelsPerSecond;
	if (std::abs(delta) > 1e-6)
		delta = snapTimeMs(groupAnchorTime + delta) - groupAnchorTime;
	double first = groupAnchorTime, last = groupAnchorTime;
	for (double time : groupOriginalTimes) {
		first = std::min(first, time);
		last = std::max(last, time);
	}
	const double end = scheduler->getEndTime();
	const double upper = end > 0 ? std::max(0.0, end - last) : std::numeric_limits<double>::infinity();
	groupDelta = std::clamp(delta, -std::max(0.0, first), upper);
	for (auto it = groupOriginalTimes.cbegin(); it != groupOriginalTimes.cend(); ++it)
		if (auto *item = eventItemMap.value(it.key()))
			item->setTimeMs(it.value() + groupDelta);
	if (dragGuideItem) {
		const double x = (groupAnchorTime + groupDelta) * pixelsPerSecond / 1000.0;
		dragGuideItem->setLine(x, 0, x, scene->sceneRect().height());
		dragGuideItem->setVisible(true);
	}
}

void TimelineDock::finishSelectionGesture(bool commit)
{
	const auto gesture = selectionGesture;
	selectionGesture = SelectionGesture::None;
	if (gesture == SelectionGesture::Marquee) {
		if (marqueeBand)
			marqueeBand->hide();
		if (!commit) {
			for (auto *item : eventItemMap)
				if (item)
					item->setSelected(originalSelection.contains(item->getEventId()));
		} else if (!gestureMoved && marqueeModifiers == Qt::NoModifier) {
			scene->clearSelection();
			seekToSceneX(view->mapToScene(gesturePress).x());
			debounceSaveTimer->start();
		}
		originalSelection.clear();
		return;
	}
	if (gesture != SelectionGesture::Group)
		return;
	isDragging = false;
	view->viewport()->unsetCursor();
	if (dragGuideItem)
		dragGuideItem->setVisible(false);
	QHash<QString, double> changed;
	bool valid = commit && !scheduler->isPlaying() && gestureMoved && groupDelta != 0;
	for (const auto &cue : model->getEvents()) {
		const auto it = groupOriginalTimes.constFind(cue.id);
		if (it == groupOriginalTimes.cend())
			continue;
		if (cue.timeMs != it.value())
			valid = false;
		changed.insert(cue.id, it.value() + groupDelta);
	}
	if (valid && changed.size() == groupOriginalTimes.size())
		model->setEventTimes(changed);
	groupOriginalTimes.clear();
	rebuildEventItems();
	updateHistoryControls();
}

bool TimelineDock::eventFilter(QObject *obj, QEvent *event)
{
	if (selectionGesture != SelectionGesture::None && (obj == view || obj == view->viewport()) &&
	    (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) &&
	    static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
		event->accept();
		finishSelectionGesture(false);
		return true;
	}
	if (!resizingEventId.isEmpty() && (obj == view || obj == view->viewport()) &&
	    (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) &&
	    static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
		event->accept();
		finishDurationResize(false);
		return true;
	}
	// QGraphicsView normally consumes arrow keys for scrolling. When markers
	// are selected, route plain/Shift arrows to the timeline's nudge command.
	if (obj == view && event->type() == QEvent::KeyPress && !scene->selectedItems().isEmpty()) {
		auto *key = static_cast<QKeyEvent *>(event);
		if ((key->key() == Qt::Key_Left || key->key() == Qt::Key_Right) &&
		    (key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::ShiftModifier)) {
			keyPressEvent(key);
			return true;
		}
	}
	if (obj == view->viewport()) {
		if (selectionGesture != SelectionGesture::None) {
			if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide) {
				finishSelectionGesture(false);
			} else if (event->type() == QEvent::MouseMove) {
				previewSelectionGesture(static_cast<QMouseEvent *>(event)->pos());
				return true;
			} else if (event->type() == QEvent::MouseButtonRelease &&
				   static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
				previewSelectionGesture(static_cast<QMouseEvent *>(event)->pos());
				finishSelectionGesture(true);
				return true;
			} else if (event->type() == QEvent::Wheel) {
				return true;
			}
		}
		if (!resizingEventId.isEmpty()) {
			if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide) {
				finishDurationResize(false);
			} else if (event->type() == QEvent::MouseMove) {
				auto *mouse = static_cast<QMouseEvent *>(event);
				previewDurationResize(view->mapToScene(mouse->pos()).x());
				return true;
			} else if (event->type() == QEvent::MouseButtonRelease &&
				   static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
				previewDurationResize(view->mapToScene(static_cast<QMouseEvent *>(event)->pos()).x());
				finishDurationResize(true);
				return true;
			} else if (event->type() == QEvent::Wheel) {
				return true;
			}
		}
		// Right-click on empty area to add event
		if (event->type() == QEvent::ContextMenu) {
			QContextMenuEvent *ctxEvent = static_cast<QContextMenuEvent *>(event);
			QPointF scenePos = view->mapToScene(ctxEvent->pos());

			// Check if clicking on an event item
			QList<QGraphicsItem *> itemsAt = ctxEvent->pos().y() < 20 ? QList<QGraphicsItem *>{}
										  : scene->items(scenePos);
			bool onItem = false;
			for (QGraphicsItem *it : itemsAt) {
				if (it && (it->flags() & QGraphicsItem::ItemIsMovable)) {
					onItem = true;
					break;
				}
			}

			if (!onItem) {
				double clickedTimeMs = (scenePos.x() / pixelsPerSecond) * 1000.0;
				if (clickedTimeMs < 0)
					clickedTimeMs = 0;

				QMenu menu(this);
				QAction *addAction = menu.addAction("Add Event Here");
				connect(addAction, &QAction::triggered,
					[this, clickedTimeMs]() { placeNewEvent(clickedTimeMs); });
				menu.addSeparator();
				auto *insert = menu.addAction(obs_module_text("TimelineDock.RippleInsert"));
				insert->setObjectName("timeline-ripple-insert-action");
				auto *remove = menu.addAction(obs_module_text("TimelineDock.RippleDelete"));
				remove->setObjectName("timeline-ripple-delete-action");
				insert->setEnabled(rippleEditAllowed());
				remove->setEnabled(rippleEditAllowed());
				connect(insert, &QAction::triggered, this,
					[this, clickedTimeMs] { promptRippleEdit(clickedTimeMs, false); });
				connect(remove, &QAction::triggered, this,
					[this, clickedTimeMs] { promptRippleEdit(clickedTimeMs, true); });
				menu.exec(ctxEvent->globalPos());
				return true;
			}
		}

		if (event->type() == QEvent::Resize) {
			QTimer::singleShot(0, this, [this] { updateViewportGeometry(); });
		}
		if (event->type() == QEvent::Wheel) {
			QWheelEvent *wheelEvent = static_cast<QWheelEvent *>(event);
			if (wheelEvent->modifiers() & Qt::ControlModifier) {
				const QPoint cursor = wheelEvent->position().toPoint();
				const double previousScale = pixelsPerSecond;
				const double anchorTime = view->mapToScene(cursor).x() / previousScale;
				if (wheelEvent->angleDelta().y() > 0)
					onZoomInClicked();
				else if (wheelEvent->angleDelta().y() < 0)
					onZoomOutClicked();
				if (pixelsPerSecond != previousScale) {
					const int delta =
						view->mapFromScene(QPointF(anchorTime * pixelsPerSecond, 0)).x() -
						cursor.x();
					auto *bar = view->horizontalScrollBar();
					bar->setValue(bar->value() + delta);
				}
				return true;
			} else if (wheelEvent->modifiers() & Qt::ShiftModifier &&
				   view->verticalScrollBar()->maximum() > 0) {
				auto *bar = view->verticalScrollBar();
				bar->setValue(bar->value() - wheelEvent->angleDelta().y());
				return true;
			} else {
				// Horizontal scrolling with standard wheel
				// Use Y delta for horizontal scroll if X delta is zero
				int delta = wheelEvent->angleDelta().x();
				if (delta == 0) {
					delta = wheelEvent->angleDelta().y();
				}

				QScrollBar *sb = view->horizontalScrollBar();
				if (sb) {
					sb->setValue(sb->value() - delta);
				}
				return true;
			}
		}

		// Only start scrubbing on press, not on move (to allow item dragging)
		if (event->type() == QEvent::MouseButtonPress) {
			QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);
			if (mouseEvent->button() == Qt::LeftButton) {
				QPoint pos = mouseEvent->pos();
				QPointF scenePos = view->mapToScene(pos);
				const bool inRuler = pos.y() < 20;
				if (!inRuler && !scheduler->isPlaying()) {
					// The ellipse's default shape excludes its duration line.
					for (auto *graphics : scene->items(scenePos, Qt::IntersectsItemBoundingRect)) {
						auto *item = dynamic_cast<TimelineEventItem *>(graphics);
						if (!item || !item->durationHandleContains(scenePos))
							continue;
						const auto cue = model->findEventById(item->getEventId());
						if (!cue || !cue->hasDuration || cue->durationMs <= 0)
							continue;
						resizingEventId = cue->id;
						resizeStartMs = cue->timeMs;
						resizeInitialMs = resizePreviewMs = cue->durationMs;
						resizePressX = scenePos.x();
						isDragging = true;
						view->setFocus();
						view->viewport()->setCursor(Qt::SizeHorCursor);
						updateHistoryControls();
						return true;
					}
				}
				const double playheadX = playheadItem->line().x1();
				const bool onPlayhead =
					inRuler ? TimelineHitTesting::isOnTimelineMarker(scenePos.x(), playheadX)
						: std::abs(scenePos.x() - playheadX) <= 8.0;

				const double endTimeMs = scheduler->getEndTime();
				const double endX = (endTimeMs / 1000.0) * pixelsPerSecond;
				const bool onEndMarker =
					inRuler ? TimelineHitTesting::isOnActiveTimelineMarker(scenePos.x(), endX,
											       endTimeMs > 0)
						: endTimeMs > 0 && std::abs(scenePos.x() - endX) <= 8.0;

				// Check if clicking on a movable item - if so, let it handle the drag
				QList<QGraphicsItem *> items = inRuler ? QList<QGraphicsItem *>{}
								       : scene->items(scenePos);
				for (QGraphicsItem *item : items) {
					if (item == playheadGrabHandle) {
						draggingPlayhead = true;
						view->viewport()->setCursor(Qt::SizeHorCursor);
						return true;
					}
					if (item == endMarkerGrabHandle) {
						draggingEndMarker = true;
						view->viewport()->setCursor(Qt::SizeHorCursor);
						return true;
					}
					if (auto *cueItem = dynamic_cast<TimelineEventItem *>(item)) {
						if (mouseEvent->modifiers() == Qt::NoModifier &&
						    beginGroupDrag(cueItem, pos))
							return true;
						// Modified clicks toggle membership without handing the
						// selected group to QGraphicsItem's implicit movement.
						if (mouseEvent->modifiers().testFlag(Qt::ControlModifier) ||
						    mouseEvent->modifiers().testFlag(Qt::ShiftModifier)) {
							cueItem->setSelected(
								mouseEvent->modifiers().testFlag(Qt::ControlModifier)
									? !cueItem->isSelected()
									: true);
							return true;
						}
						return false;
					}
				}

				if (onPlayhead && (!onEndMarker || std::abs(scenePos.x() - playheadX) <=
									   std::abs(scenePos.x() - endX))) {
					draggingPlayhead = true;
					view->viewport()->setCursor(Qt::SizeHorCursor);
					return true;
				}

				if (onEndMarker) {
					draggingEndMarker = true;
					view->viewport()->setCursor(Qt::SizeHorCursor);
					return true;
				}

				// Empty body: a click seeks, a drag selects. The ruler
				// retains its immediate seek behavior.
				if (!inRuler && !scheduler->isPlaying()) {
					beginMarquee(pos, mouseEvent->modifiers());
					return true;
				}
				// Not on an item - clear selection and scrub
				for (TimelineEventItem *item : eventItemMap) {
					if (item)
						item->setSelected(false);
				}

				seekToSceneX(scenePos.x());
				if (inRuler)
					draggingPlayhead = true;
				debounceSaveTimer->start();
				return true;
			}
		}

		if (event->type() == QEvent::MouseButtonDblClick) {
			QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);
			if (mouseEvent->button() == Qt::LeftButton) {
				const QPointF scenePos = view->mapToScene(mouseEvent->pos());
				const QList<QGraphicsItem *> itemsAt =
					mouseEvent->pos().y() < 20 ? QList<QGraphicsItem *>{} : scene->items(scenePos);
				const bool onItem =
					std::any_of(itemsAt.cbegin(), itemsAt.cend(), [](QGraphicsItem *item) {
						return item && (item->flags() & QGraphicsItem::ItemIsMovable);
					});
				if (!onItem) {
					double clickedTimeMs = (scenePos.x() / pixelsPerSecond) * 1000.0;
					placeNewEvent(std::max(0.0, clickedTimeMs));
					return true;
				}
			}
		}

		if (event->type() == QEvent::MouseMove) {
			QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);
			QPointF scenePos = view->mapToScene(mouseEvent->pos());

			if (!scheduler->isPlaying() && !draggingPlayhead && !draggingEndMarker) {
				bool overHandle = false;
				for (auto *graphics :
				     mouseEvent->pos().y() < 20
					     ? QList<QGraphicsItem *>{}
					     : scene->items(scenePos, Qt::IntersectsItemBoundingRect)) {
					auto *item = dynamic_cast<TimelineEventItem *>(graphics);
					if (item && item->durationHandleContains(scenePos)) {
						overHandle = true;
						break;
					}
				}
				if (overHandle)
					view->viewport()->setCursor(Qt::SizeHorCursor);
				else
					view->viewport()->unsetCursor();
			}
			if (draggingPlayhead) {
				seekToSceneX(scenePos.x());
				return true;
			}

			if (draggingEndMarker) {
				double newTime = std::max(0.0, scenePos.x() / pixelsPerSecond);
				endTimeSpinbox->setValue(newTime); // This triggers onEndTimeChanged automatically
				return true;
			}

			double timeMs = (scenePos.x() / pixelsPerSecond) * 1000.0;
			if (timeMs < 0)
				timeMs = 0;
			int totalSec = static_cast<int>(timeMs / 1000.0);
			int hrs = totalSec / 3600;
			int mins = (totalSec % 3600) / 60;
			int secs = totalSec % 60;
			int msec = static_cast<int>(timeMs) % 1000;
			hoverTimeLabel->setText(QString("%1:%2:%3.%4")
							.arg(hrs, 2, 10, QChar('0'))
							.arg(mins, 2, 10, QChar('0'))
							.arg(secs, 2, 10, QChar('0'))
							.arg(msec, 3, 10, QChar('0')));
			hoverTimeLabel->adjustSize();
			QSize size = hoverTimeLabel->sizeHint();
			int labelX = mouseEvent->pos().x() + 12;
			int labelY = mouseEvent->pos().y() - size.height() - 8;
			if (labelY < 0)
				labelY = 0;
			if (labelX + size.width() > view->viewport()->width())
				labelX = view->viewport()->width() - size.width() - 4;
			hoverTimeLabel->setGeometry(labelX, labelY, size.width(), size.height());
			hoverTimeLabel->raise();
			if (pinnedRuler)
				pinnedRuler->raise();
			return mouseEvent->pos().y() < 20; // Let scene process hover events for item hover effects
		}

		if (event->type() == QEvent::Enter) {
			hoverTimeLabel->show();
			return false;
		}

		if (event->type() == QEvent::Leave) {
			hoverTimeLabel->hide();
			return false;
		}

		if (event->type() == QEvent::MouseButtonRelease) {
			QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);
			if (mouseEvent->button() == Qt::LeftButton) {
				bool consumed = draggingPlayhead ||
						draggingEndMarker; // Let event items receive their release.
				if (isDragging) {
					isDragging = false;
					updateHistoryControls();
					if (dragGuideItem)
						dragGuideItem->setVisible(false);
					if (rebuildScheduled)
						QMetaObject::invokeMethod(this, &TimelineDock::rebuildEventItems,
									  Qt::QueuedConnection);
				}
				if (draggingPlayhead) {
					draggingPlayhead = false;
					seekToSceneX(view->mapToScene(mouseEvent->pos()).x());
				}
				if (draggingEndMarker) {
					draggingEndMarker = false;
				}
				view->viewport()->unsetCursor();
				debounceSaveTimer->start();
				return consumed;
			}
		}
	}
	return QWidget::eventFilter(obj, event);
}

void TimelineDock::recordParameterChange(const MacroParameterBinding &binding, double value)
{
	if (automationRecorder.active() && !scheduler->isPlaying() && automationTimer.isValid() &&
	    automationRecorder.record(binding, value, automationTimer.elapsed()) &&
	    automationRecorder.sampleCount() >= 1200)
		finishAutomationRecording();
}

void TimelineDock::finishAutomationRecording(bool commit)
{
	if (!automationRecorder.active())
		return;
	automationStopTimer->stop();
	const auto events = commit ? automationRecorder.finish() : std::vector<TimelineEvent>{};
	if (!commit)
		automationRecorder.cancel();
	{
		const QSignalBlocker blocker(recordAutomationButton);
		recordAutomationButton->setChecked(false);
	}
	updateRecordButtonIcon();
	showRecordCheckbox->setEnabled(true);
	playButton->setEnabled(true);
	stopButton->setEnabled(true);
	if (!events.empty()) {
		model->addEvents(events);
		blog(LOG_INFO, "[Timeline] Recorded %zu editable parameter cues as one take", events.size());
	}
}

void TimelineDock::onRecordAutomationClicked()
{
	if (!timelineReady())
		return;
	if (recordAutomationButton->isChecked()) {
		if (scheduler->isPlaying() || !automationRecorder.start(scheduler->getCurrentTime())) {
			recordAutomationButton->setChecked(false);
			return;
		}
		automationTimer.start();
		automationStopTimer->start();
		showRecordCheckbox->setEnabled(false);
		playButton->setEnabled(false);
		stopButton->setEnabled(false);
	} else {
		finishAutomationRecording();
	}
}

bool TimelineDock::runRhythmTrigger(const QString &action)
{
	if (!timelineReady() || !scheduler || automationRecorder.active() || loadingTimeline || configLoadFailed ||
	    isDragging || draggingPlayhead || draggingEndMarker)
		return false;
	if (action == "start" && !scheduler->isPlaying()) {
		scheduler->restart();
		onPlayClicked();
		return scheduler->isPlaying();
	}
	if (action == "stop" && scheduler->isPlaying()) {
		onStopClicked();
		return !scheduler->isPlaying();
	}
	return false;
}

void TimelineDock::onPlayClicked()
{
	if (!timelineReady())
		return;
	if (automationRecorder.active()) {
		finishAutomationRecording();
		return;
	}
	if (scheduler->isPlaying()) {
		scheduler->pause();
		updateVisualTime(scheduler->getCurrentTime());
		recordAutomationButton->setEnabled(true);
		if (executor) {
			executor->cancelAll();
		}
		updatePlayButtonIcon();
		debounceSaveTimer->start();
#if OBS_TIMELINE_HAS_WEBSOCKET
		if (obsWebSocketVendor) {
			obs_data_t *d = obs_data_create();
			obs_data_set_string(d, "event", "paused");
			obs_websocket_vendor_emit_event(obsWebSocketVendor, "PlaybackStatus", d);
			obs_data_release(d);
		}
#endif
	} else {
		scheduler->start();
		recordAutomationButton->setEnabled(false);
		updatePlayButtonIcon();
		debounceSaveTimer->start();
#if OBS_TIMELINE_HAS_WEBSOCKET
		if (obsWebSocketVendor) {
			obs_data_t *d = obs_data_create();
			obs_data_set_string(d, "event", "started");
			obs_websocket_vendor_emit_event(obsWebSocketVendor, "PlaybackStatus", d);
			obs_data_release(d);
		}
#endif
	}
}

void TimelineDock::onStopClicked()
{
	if (!timelineReady())
		return;
	finishAutomationRecording();
	scheduler->restart();
	recordAutomationButton->setEnabled(true);
	if (executor) {
		executor->cancelAll();
	}
	updatePlayButtonIcon();
	debounceSaveTimer->start();

#if OBS_TIMELINE_HAS_WEBSOCKET
	if (obsWebSocketVendor) {
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "event", "stopped");
		obs_websocket_vendor_emit_event(obsWebSocketVendor, "PlaybackStatus", d);
		obs_data_release(d);
	}
#endif
}

void TimelineDock::onLoopToggled(bool checked)
{
	scheduler->setLooping(checked);
	debounceSaveTimer->start();
}

void TimelineDock::onEndTimeChanged(double value)
{
	scheduler->setEndTime(value * 1000.0); // Convert seconds to ms
	for (auto *item : eventItemMap) {
		if (item)
			item->setMaxTime(value > 0 ? value * 1000.0 : -1.0);
	}
	updateDependentControlStates();
	updateViewportGeometry();
	debounceSaveTimer->start();
}

void TimelineDock::onTimelineFinished()
{
	updateVisualTime(scheduler->getCurrentTime());
	recordAutomationButton->setEnabled(true);
	updatePlayButtonIcon();
	blog(LOG_INFO, "[Timeline] Playback finished");
	debounceSaveTimer->start();

#if OBS_TIMELINE_HAS_WEBSOCKET
	if (obsWebSocketVendor) {
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "event", "finished");
		obs_websocket_vendor_emit_event(obsWebSocketVendor, "PlaybackStatus", d);
		obs_data_release(d);
	}
#endif
}

void TimelineDock::onTimelineLooped()
{
	blog(LOG_DEBUG, "[Timeline] Looped");
	debounceSaveTimer->start();
}

double TimelineDock::getSnapIntervalMs() const
{
	if (gridToBpm && bpm > 0.0) {
		return (60.0 / bpm) * noteLengthBeats * 1000.0;
	}
	return snapIntervalCombo->currentData().toDouble();
}

void TimelineDock::applySnapIntervalToItems()
{
	double intervalMs = getSnapIntervalMs();
	for (TimelineEventItem *item : eventItemMap) {
		if (item) {
			item->setSnapEnabled(snapEnabled);
			item->setSnapInterval(intervalMs);
		}
	}
}

void TimelineDock::onSnapToggled(bool checked)
{
	snapEnabled = checked;
	updateDependentControlStates();
	applySnapIntervalToItems();
	debounceSaveTimer->start();
}

void TimelineDock::onSaveClicked()
{
	const auto generation = documentGeneration.load();
	QString fileName = QFileDialog::getSaveFileName(this, "Save Timeline", "", "JSON Files (*.json)");
	if (fileName.isEmpty() || generation != documentGeneration.load() || !timelineReady())
		return;

	if (!fileName.endsWith(".json", Qt::CaseInsensitive)) {
		fileName += ".json";
	}

	const QJsonObject root = currentDocument();
	QString errorMessage;
	if (TimelineSerialization::saveToFile(fileName, root, &errorMessage)) {
		blog(LOG_INFO, "[Timeline] Exported → %s", fileName.toStdString().c_str());
	} else {
		blog(LOG_WARNING, "[Timeline] ┌─ Export failed");
		blog(LOG_WARNING, "[Timeline] ├─ Path   : %s", fileName.toStdString().c_str());
		blog(LOG_WARNING, "[Timeline] └─ Detail : %s", errorMessage.toUtf8().constData());
	}
}

bool TimelineDock::importTimelineFile(const QString &fileName, QString *errorMessage)
{
	if (!timelineReady()) {
		if (errorMessage)
			*errorMessage = tr("Timeline collection is unavailable.");
		return false;
	}
	QJsonDocument doc;
	if (!TimelineSerialization::loadFromFile(fileName, doc, errorMessage))
		return false;

	// Validate before touching the live model or its protected configuration.
	TimelineModel candidate;
	TimelineDocument timelineDoc;
	if (!TimelineSerialization::fromJsonDocument(doc, candidate, timelineDoc, errorMessage))
		return false;

	if (configLoadFailed) {
		const auto path = configFilePath();
		const auto backup = path + ".recovery-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
		// QFile::copy refuses an existing destination. Never enable writes
		// until the original bytes have been preserved separately.
		if (path.isEmpty() || !QFile::copy(path, backup)) {
			if (errorMessage)
				*errorMessage =
					tr("Could not preserve the unreadable timeline configuration: %1").arg(path);
			return false;
		}
		blog(LOG_INFO, "[Timeline] Preserved unreadable config at %s", backup.toUtf8().constData());
	}

	clearMusicIntent();
	finishAutomationRecording(false);
	scheduler->stop();
	executor->cancelAll();
	++documentGeneration;
	debounceSaveTimer->stop();
	loadingTimeline = true;
	model->blockSignals(true);
	model->fromJson(candidate.toJson());
	applyTimelineDocument(timelineDoc);
	model->blockSignals(false);
	loadingTimeline = false;
	configLoadFailed = false;
	updateHistoryControls();
	rebuildEventItems();
	updateLayout();
	debounceSaveTimer->start();
	blog(LOG_INFO, "[Timeline] Imported → %s", fileName.toUtf8().constData());
	return true;
}

void TimelineDock::onLoadClicked()
{
	const auto generation = documentGeneration.load();
	const QString fileName = QFileDialog::getOpenFileName(this, "Load Timeline", "", "JSON Files (*.json)");
	if (fileName.isEmpty() || generation != documentGeneration.load() || !timelineReady())
		return;

	QString errorMessage;
	if (!importTimelineFile(fileName, &errorMessage)) {
		blog(LOG_WARNING, "[Timeline] Import failed: %s", errorMessage.toUtf8().constData());
		QMessageBox::warning(this, tr("Load Timeline"), errorMessage);
	}
}

void TimelineDock::updateEndMarker()
{
	double endTimeMs = scheduler->getEndTime();
	bool shouldShow = endTimeMs > 0 && view;

	if (!shouldShow) {
		if (endMarkerItem)
			endMarkerItem->setVisible(false);
		if (endMarkerGrabHandle)
			endMarkerGrabHandle->setVisible(false);
		if (postEndOverlay)
			postEndOverlay->setVisible(false);
		if (pinnedRuler)
			pinnedRuler->update();
		return;
	}

	double x = (endTimeMs / 1000.0) * pixelsPerSecond;
	double h = scene->sceneRect().height();
	QColor link = palette().color(QPalette::Link);
	link.setAlpha(180);

	// End line marker — create once, reposition thereafter
	if (!endMarkerItem) {
		QPen endPen(link, 1, Qt::DashLine);
		endPen.setCosmetic(true);
		endMarkerItem = scene->addLine(x, 20, x, h, endPen);
		endMarkerItem->setZValue(99);
	} else {
		endMarkerItem->setLine(x, 20, x, h);
		QPen endPen(link, 1, Qt::DashLine);
		endPen.setCosmetic(true);
		endMarkerItem->setPen(endPen);
	}
	endMarkerItem->setToolTip(QString("End time: %1 sec").arg(endTimeMs / 1000.0, 0, 'f', 1));
	endMarkerItem->setVisible(true);

	// Grab handle — create once
	if (!endMarkerGrabHandle) {
		endMarkerGrabHandle = scene->addPixmap(QPixmap());
		endMarkerGrabHandle->setZValue(100);
		endMarkerGrabHandle->setCursor(Qt::SizeHorCursor);
	}
	refreshEndMarkerHandlePixmap(link);
	endMarkerGrabHandle->setPixmap(endMarkerHandlePixmap);
	endMarkerGrabHandle->setPos(x - 10, 0);
	endMarkerGrabHandle->setVisible(true);
	if (pinnedRuler)
		pinnedRuler->update();

	// Dimming overlay — create once, resize thereafter
	const QRectF sceneRect = scene->sceneRect();
	double sceneW = std::max(sceneRect.right(), x);
	if (!postEndOverlay) {
		QColor dimColor = palette().color(QPalette::Window);
		dimColor.setAlpha(120);
		postEndOverlay = scene->addRect(x, 0, sceneW - x, h, Qt::NoPen, QBrush(dimColor));
		postEndOverlay->setZValue(95);
		postEndOverlay->setAcceptedMouseButtons(Qt::NoButton);
		postEndOverlay->setAcceptHoverEvents(false);
	} else {
		postEndOverlay->setRect(x, 0, sceneW - x, h);
	}
	QColor dimColor = palette().color(QPalette::Window);
	dimColor.setAlpha(120);
	postEndOverlay->setBrush(QBrush(dimColor));
	postEndOverlay->setVisible(true);
}

void TimelineDock::keyPressEvent(QKeyEvent *event)
{
	QWidget *focusWidget = QApplication::focusWidget();
	if (focusWidget && (qobject_cast<QLineEdit *>(focusWidget) || qobject_cast<QComboBox *>(focusWidget))) {
		QWidget::keyPressEvent(event);
		return;
	}

	switch (event->key()) {
	// Space, Delete, Home, Copy, Paste handled by QShortcut in setupUi()
	case Qt::Key_Left:
		if (event->modifiers() & Qt::ShiftModifier) {
			nudgeSelectedEvents(-100); // -100ms with shift
		} else {
			nudgeSelectedEvents(-1000); // -1 second
		}
		break;
	case Qt::Key_Right:
		if (event->modifiers() & Qt::ShiftModifier) {
			nudgeSelectedEvents(100); // +100ms with shift
		} else {
			nudgeSelectedEvents(1000); // +1 second
		}
		break;
	default:
		QWidget::keyPressEvent(event);
		break;
	}
}

void TimelineDock::changeEvent(QEvent *event)
{
	QWidget::changeEvent(event);
	if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange ||
	    event->type() == QEvent::FontChange)
		QMetaObject::invokeMethod(this, [this] { refreshTheme(); }, Qt::QueuedConnection);
}

void TimelineDock::refreshTheme()
{
	if (!view || !scene || !playheadItem || !playheadGrabHandle)
		return;
	ensurePolished();
	playheadColor = computePlayheadColor();
	if (timecodeDisplay)
		timecodeDisplay->setStatusColor(ThemeIcons::getThemeStatusColor(this));
	applyThemeColorsToItems();
	updateToolbarIcons();
	if (dragGuideItem) {
		auto pen = dragGuideItem->pen();
		pen.setColor(palette().color(QPalette::Highlight));
		dragGuideItem->setPen(pen);
	}
	if (playheadHandle)
		playheadHandle->setBrush(QBrush(playheadColor));
	auto pen = playheadItem->pen();
	pen.setColor(playheadColor);
	playheadItem->setPen(pen);
	refreshPlayheadHandlePixmap();
	playheadGrabHandle->setPixmap(playheadHandlePixmap);
	if (emptyHintItem) {
		auto color = palette().color(QPalette::Text);
		color.setAlpha(128);
		emptyHintItem->setBrush(QBrush(color));
	}
	updateViewportGeometry();
	drawRuler();
	view->viewport()->update();
	if (timecodeDisplay)
		timecodeDisplay->update();
	update();
}

void TimelineDock::copySelectedEvents()
{
	clipboard.clear();

	QList<TimelineEventItem *> selectedItems;
	for (TimelineEventItem *item : eventItemMap) {
		if (item && item->isSelected()) {
			selectedItems.append(item);
		}
	}

	if (selectedItems.isEmpty())
		return;

	for (TimelineEventItem *item : selectedItems) {
		auto evt = model->findEventById(item->getEventId());
		if (evt) {
			clipboard.append(*evt);
		}
	}

	// Sort clipboard by time to maintain relative order
	std::sort(clipboard.begin(), clipboard.end(),
		  [](const TimelineEvent &a, const TimelineEvent &b) { return a.timeMs < b.timeMs; });

	blog(LOG_INFO, "[Timeline] Copied %d events", static_cast<int>(clipboard.size()));
}

void TimelineDock::pasteEvents()
{
	if (isDragging)
		return;
	if (clipboard.isEmpty())
		return;

	double currentPlayhead = scheduler->getCurrentTime();
	double firstEventTime = clipboard.first().timeMs;
	double offset = currentPlayhead - firstEventTime;

	// Deselect current selection
	for (TimelineEventItem *item : eventItemMap) {
		if (item)
			item->setSelected(false);
	}

	std::vector<TimelineEvent> batch;
	batch.reserve(clipboard.size());
	for (const auto &originalEvt : clipboard) {
		TimelineEvent newEvt = originalEvt;
		newEvt.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		newEvt.timeMs = originalEvt.timeMs + offset;

		if (newEvt.timeMs < 0)
			newEvt.timeMs = 0;

		batch.push_back(newEvt);
	}
	model->addEvents(batch);

	blog(LOG_INFO, "[Timeline] Pasted %d events at %.0f ms", static_cast<int>(clipboard.size()), currentPlayhead);
	debounceSaveTimer->start();
}

bool TimelineDock::rippleEditAllowed() const
{
	return !scheduler->isPlaying() && !isDragging && !loadingTimeline && !automationRecorder.active();
}

void TimelineDock::promptRippleEdit(double startMs, bool remove)
{
	if (!rippleEditAllowed())
		return;
	startMs = std::max(0.0, snapTimeMs(startMs));
	const QString title = obs_module_text(remove ? "TimelineDock.RippleDelete" : "TimelineDock.RippleInsert");
	const QString description = QString::fromUtf8(obs_module_text(remove ? "TimelineDock.RippleDeletePrompt"
									     : "TimelineDock.RippleInsertPrompt"))
					    .arg(startMs / 1000.0, 0, 'f', 3);
	QInputDialog dialog(this);
	dialog.setWindowTitle(title);
	dialog.setLabelText(description);
	dialog.setInputMode(QInputDialog::DoubleInput);
	dialog.setDoubleDecimals(3);
	dialog.setDoubleRange(0.001, 3600.0);
	dialog.setDoubleValue(std::clamp(getSnapIntervalMs() / 1000.0, 0.001, 3600.0));
	const auto generation = documentGeneration.load();
	if (dialog.exec() != QDialog::Accepted || generation != documentGeneration.load() || !timelineReady() ||
	    !rippleEditAllowed())
		return;
	const auto result = model->rippleTime(startMs, dialog.doubleValue() * 1000.0, remove, scheduler->getEndTime());
	const char *error = nullptr;
	switch (result) {
	case TimelineModel::RippleResult::InvalidRange:
		error = "TimelineDock.RippleInvalid";
		break;
	case TimelineModel::RippleResult::CrossingSpan:
		error = "TimelineDock.RippleCrossing";
		break;
	case TimelineModel::RippleResult::EndLimit:
		error = "TimelineDock.RippleEndLimit";
		break;
	default:
		break;
	}
	if (error)
		QMessageBox::warning(this, title, obs_module_text(error));
}

void TimelineDock::deleteSelectedEvents()
{
	if (isDragging)
		return;
	QStringList ids;
	for (TimelineEventItem *item : eventItemMap) {
		if (item && item->isSelected())
			ids.append(item->getEventId());
	}
	model->removeEventsById(ids);
}

void TimelineDock::nudgeSelectedEvents(double deltaMs)
{
	if (isDragging || scheduler->isPlaying())
		return;
	QHash<QString, double> times;
	for (TimelineEventItem *item : eventItemMap) {
		if (item && item->isSelected()) {
			const auto evt = model->findEventById(item->getEventId());
			if (evt)
				times.insert(evt->id, std::max(0.0, evt->timeMs + deltaMs));
		}
	}
	model->setEventTimes(times);
}

void TimelineDock::drawGrid()
{
	if (scene)
		scene->invalidate(QRectF(), QGraphicsScene::BackgroundLayer);
}

void TimelineDock::paintTimelineBackground(QPainter *p, const QRectF &exposed) const
{
	if (!scene || !snapIntervalCombo || !std::isfinite(pixelsPerSecond) || pixelsPerSecond <= 0.0)
		return;
	const QRectF bounds = scene->sceneRect();
	const QRectF visible = exposed.intersected(bounds);
	if (visible.isEmpty())
		return;
	p->save();
	p->setClipRect(visible, Qt::IntersectClip);

	// Paint only the visible portion of the time/beat grid. No graphics items
	// are created for background decoration, even on a very wide scene.
	const double origin = std::max(0.0, bounds.left());
	const double left = std::max(origin, visible.left());
	const double right = visible.right();
	const double stepPx = getSnapIntervalMs() * pixelsPerSecond / 1000.0;
	if (visible.bottom() > 20.0 && std::isfinite(stepPx) && stepPx >= 1.0 && right >= left) {
		if (alternatingBg) {
			const double band = gridToBpm && bpm > 0.0 ? (240.0 / bpm) * pixelsPerSecond : pixelsPerSecond;
			if (std::isfinite(band) && band >= 1.0) {
				QColor alt = palette().color(QPalette::Mid);
				alt.setAlpha(100);
				const double cycle = band * 2.0;
				for (double x = origin + std::floor((left - origin) / cycle) * cycle; x < right;
				     x += cycle) {
					p->fillRect(QRectF(x, 20, std::min(band, bounds.right() - x),
							   bounds.height() - 20),
						    alt);
				}
			}
		}
		QColor grid = palette().color(QPalette::Text);
		grid.setAlpha(55);
		QPen pen(grid, 1, Qt::DotLine);
		pen.setCosmetic(true);
		p->setPen(pen);
		const double start = origin + std::ceil((left - origin) / stepPx) * stepPx;
		for (double x = start; x <= right; x += stepPx)
			if (x >= 0.1)
				p->drawLine(QPointF(x, 20), QPointF(x, bounds.bottom()));
	}

	if (visible.top() < 20.0 && right >= 0.0)
		paintRuler(p, left, right);
	p->restore();
}

void TimelineDock::paintRuler(QPainter *p, double left, double right) const
{
	if (!std::isfinite(pixelsPerSecond) || pixelsPerSecond <= 0 || right < 0)
		return;
	// Nice time increments at overview zooms; preserve the previous
	// high-zoom seconds/subseconds scale.
	double step = 1;
	if (pixelsPerSecond < 50) {
		const double minimum = 60.0 / pixelsPerSecond;
		const double magnitude = std::pow(10.0, std::floor(std::log10(minimum)));
		const double normalized = minimum / magnitude;
		step = magnitude * (normalized <= 1 ? 1 : normalized <= 2 ? 2 : normalized <= 5 ? 5 : 10);
	}
	const double majorSpacing = step * pixelsPerSecond;
	QColor rulerColor = palette().color(QPalette::Mid);
	rulerColor.setAlpha(180);
	QColor hi = rulerColor.lighter(140);
	hi.setAlpha(120);
	QColor minorColor = palette().color(QPalette::Dark);
	minorColor.setAlpha(140);
	const QColor textColor = palette().color(QPalette::Text);
	QFont markerFont = font();
	markerFont.setPointSize(8);
	markerFont.setWeight(QFont::DemiBold);
	p->setFont(markerFont);
	const QFontMetricsF metrics(markerFont);
	// Include a preceding major tick so labels/minor ticks scrolling in
	// from the left are painted as well.
	const double labelWidth =
		metrics.horizontalAdvance(QString::number(scene->sceneRect().right() / pixelsPerSecond, 'f', 1) + "s") +
		3;
	const double start = std::max(0.0, std::floor((left - labelWidth) / majorSpacing) * majorSpacing);
	for (double x = start; x <= right; x += majorSpacing) {
		const double seconds = x / pixelsPerSecond;
		QPen majorPen(rulerColor, 1);
		majorPen.setCosmetic(true);
		p->setPen(majorPen);
		p->drawLine(QPointF(x, 0), QPointF(x, 20));
		p->setPen(QPen(hi, 1));
		p->drawLine(QPointF(x, 0), QPointF(x, 2));
		p->setPen(textColor);
		p->drawText(QPointF(x + 3, 1 + metrics.ascent()), QString::number(qRound64(seconds)) + "s");
		if (pixelsPerSecond > 50) {
			for (int j = 1; j < 10; ++j) {
				const double xm = x + j * pixelsPerSecond / 10.0;
				const int tickH = j == 5 ? 14 : 8;
				p->setPen(QPen(minorColor, 1));
				p->drawLine(QPointF(xm, 20 - tickH), QPointF(xm, 20));
				if (pixelsPerSecond > 100 && j == 5) {
					p->setPen(textColor);
					p->drawText(QPointF(xm + 3, 1 + metrics.ascent()),
						    QString::number(seconds + 0.5, 'f', 1) + "s");
				}
			}
		}
	}
}

void TimelineDock::paintPinnedRuler(QPainter *p) const
{
	if (!view || !pinnedRuler || !scene)
		return;
	p->fillRect(pinnedRuler->rect(), palette().color(QPalette::Base));
	const double origin = view->mapToScene(QPoint(0, 0)).x();
	p->save();
	p->translate(-origin, 0);
	paintRuler(p, std::max(0.0, origin), origin + pinnedRuler->width());
	if (endMarkerGrabHandle && endMarkerGrabHandle->isVisible()) {
		const double x = endMarkerGrabHandle->pos().x();
		p->drawPixmap(QPointF(x, 0), endMarkerHandlePixmap);
	}
	if (playheadGrabHandle && playheadGrabHandle->isVisible()) {
		const double x = playheadGrabHandle->pos().x();
		p->drawPixmap(QPointF(x, 0), playheadHandlePixmap);
	}
	p->restore();
	p->setPen(palette().color(QPalette::Mid));
	p->drawLine(0, 19, pinnedRuler->width(), 19);
}

void TimelineDock::onTick(double currentTimeMs)
{
	const bool frozen = scheduler->isFrozen();
	if (!scheduler->isPlaying() || !visualTickTimer.isValid() || visualTickTimer.elapsed() >= 16 ||
	    currentTimeMs < lastVisualTimeMs || frozen != lastVisualFrozen ||
	    (scheduler->getEndTime() > 0 && currentTimeMs >= scheduler->getEndTime()))
		updateVisualTime(currentTimeMs);

#if OBS_TIMELINE_HAS_WEBSOCKET
	if (obsWebSocketVendor) {
		qint64 now = QDateTime::currentMSecsSinceEpoch();
		if (now - lastTickTime > 50) {
			lastTickTime = now;
			obs_data_t *d = obs_data_create();
			obs_data_set_string(d, "event", "tick");
			obs_data_set_double(d, "timeMs", currentTimeMs);
			obs_websocket_vendor_emit_event(obsWebSocketVendor, "PlaybackStatus", d);
			obs_data_release(d);
		}
	}
#endif
}

void TimelineDock::updateVisualTime(double currentTimeMs)
{
	visualTickTimer.start();
	lastVisualTimeMs = currentTimeMs;
	lastVisualFrozen = scheduler->isFrozen();
	updatePlayhead(currentTimeMs);
	if (timecodeDisplay) {
		timecodeDisplay->setTimeMs(currentTimeMs);
		timecodeDisplay->setFrozen(scheduler->isFrozen());
		const QString tip = scheduler->isFrozen()
					    ? QString::fromUtf8(obs_module_text("TimelineDock.FreezeRemaining"))
						      .arg(scheduler->freezeRemainingMs() / 1000.0, 0, 'f', 1)
					    : QStringLiteral("Current timeline position");
		if (timecodeDisplay->toolTip() != tip)
			timecodeDisplay->setToolTip(tip);
	}
}

void TimelineDock::updatePlayhead(double timeMs)
{
	if (!playheadItem || !view)
		return;
	double x = (timeMs / 1000.0) * pixelsPerSecond;
	double h = scene->sceneRect().height();
	playheadItem->setLine(x, 0, x, h);
	QPen pen(playheadColor, 2);
	pen.setCosmetic(true);
	playheadItem->setPen(pen);

	if (playheadHandle) {
		// Center handle on playhead and position at the top of the ruler
		QRectF br = playheadHandle->boundingRect();
		playheadHandle->setPos(x - br.width() / 2.0, -br.height() + 2);
	}

	refreshPlayheadHandlePixmap();
	playheadGrabHandle->setPixmap(playheadHandlePixmap);
	playheadGrabHandle->setPos(x - 10, 0);
	if (pinnedRuler)
		pinnedRuler->update();

	// Only auto-scroll when playhead is near an edge
	QRectF visible = view->mapToScene(view->viewport()->rect()).boundingRect();
	if (x < visible.left() + 20.0 || x > visible.right() - 20.0) {
		view->ensureVisible(QRectF(x, visible.top(), 10, visible.height()), 50, 0);
	}
}

void TimelineDock::refreshPlayheadHandlePixmap()
{
	if (!playheadHandlePixmap.isNull() && cachedPlayheadHandleColor == playheadColor)
		return;

	cachedPlayheadHandleColor = playheadColor;
	QByteArray svg = ThemeIcons::wrapSvg(ThemeIcons::MOON_ARROW_DOWN, playheadColor.name());
	playheadHandlePixmap = QPixmap(20, 20);
	playheadHandlePixmap.fill(Qt::transparent);
	QPainter p(&playheadHandlePixmap);
	QSvgRenderer sel(svg);
	sel.render(&p);
}

void TimelineDock::refreshEndMarkerHandlePixmap(const QColor &color)
{
	if (!endMarkerHandlePixmap.isNull() && cachedEndMarkerHandleColor == color)
		return;

	cachedEndMarkerHandleColor = color;
	QByteArray svg = ThemeIcons::wrapSvg(ThemeIcons::MOON_ARROW_DOWN, color.name());
	endMarkerHandlePixmap = QPixmap(20, 20);
	endMarkerHandlePixmap.fill(Qt::transparent);
	QPainter p(&endMarkerHandlePixmap);
	QSvgRenderer sel(svg);
	sel.render(&p);
}

double TimelineDock::snapTimeMs(double timeMs) const
{
	if (!snapEnabled)
		return timeMs;
	const double interval = getSnapIntervalMs();
	if (interval <= 0.0)
		return timeMs;
	return std::round(timeMs / interval) * interval;
}

void TimelineDock::placeNewEvent(double timeMs)
{
	double snapped = snapTimeMs(timeMs);
	if (snapped < 0.0)
		snapped = 0.0;

	const auto generation = documentGeneration.load();
	EventEditor editor(snapped, this);
	if (editor.exec() != QDialog::Accepted || generation != documentGeneration.load() || !timelineReady())
		return;

	TimelineEvent evt;
	editor.getUpdatedEvent(evt);

	// Placement explicitly owns the event time; the editor's time field is disabled.
	evt.timeMs = snapped;

	if (evt.color == QColor(0, 200, 255)) {
		evt.color = ThemeIcons::getDefaultColor(evt.type);
	}

	model->addEvent(evt);
}

void TimelineDock::onAddEventClicked()
{
	placeNewEvent(scheduler ? scheduler->getCurrentTime() : 0.0);
}

bool TimelineDock::cueMenuAllowed(const QString &id, bool mute) const
{
	if (scheduler->isPlaying() || isDragging || loadingTimeline || automationRecorder.active())
		return false;
	const auto evt = model->findEventById(id);
	if (!evt)
		return false;
	const double t = scheduler->getCurrentTime();
	// Don't change eligibility or manually override a span halfway through
	// paused playback. Rewind or seek outside the span before editing it.
	if (evt->hasDuration && t > evt->timeMs && t < evt->timeMs + evt->durationMs)
		return false;
	return mute || (!evt->muted && evt->type != TimelineEventType::FreezeTime);
}

void TimelineDock::connectItemSignals(TimelineEventItem *item, const QString &eventId)
{
	item->setCueMenuAvailability([this, eventId](bool mute) { return cueMenuAllowed(eventId, mute); });
	connect(item, &TimelineEventItem::muteRequested, this, [this, eventId] {
		if (!cueMenuAllowed(eventId, true))
			return;
		auto evt = model->findEventById(eventId);
		evt->muted = !evt->muted;
		model->replaceEventById(eventId, *evt);
	});
	connect(item, &TimelineEventItem::manualExecutionRequested, this, [this, eventId](bool end) {
		if (!cueMenuAllowed(eventId, false))
			return;
		const auto evt = model->findEventById(eventId);
		if (end) {
			if (!evt->hasDuration || evt->durationMs <= 0)
				return;
			if (evt->type == TimelineEventType::SetParameterValue)
				executor->executeParameterProgress(*evt, 1.0);
			else
				executor->executeEventEnd(*evt);
		} else {
			executor->executeEventStart(*evt);
		}
	});
	connect(item, &TimelineEventItem::dragStarted, [this, item]() {
		isDragging = true;
		updateHistoryControls();
		if (dragGuideItem) {
			dragGuideItem->setVisible(true);
			double x = (item->getTimeMs() / 1000.0) * pixelsPerSecond;
			dragGuideItem->setLine(x, 0, x, scene->sceneRect().height());
		}
	});

	connect(item, &TimelineEventItem::dragMoved, [this, item](double timeMs) {
		if (dragGuideItem) {
			double x = (timeMs / 1000.0) * pixelsPerSecond;
			dragGuideItem->setLine(x, 0, x, scene->sceneRect().height());
		}
	});

	connect(item, &TimelineEventItem::eventMoved, [this, item, eventId](double newTime) {
		isDragging = false;
		if (dragGuideItem) {
			dragGuideItem->setVisible(false);
		}
		model->updateEventTimeById(eventId, newTime);
		updateHistoryControls();
	});

	connect(item, &TimelineEventItem::doubleClicked,
		[this, item, eventId]() { onEventDoubleClicked(item, eventId); });

	connect(item, &TimelineEventItem::deleteRequested, [this, eventId]() { model->removeEventById(eventId); });

	connect(item, &TimelineEventItem::colorChangeRequested, [this, item, eventId]() {
		QColor newColor = QColorDialog::getColor(item->getEventColor(), this, "Select Event Color");
		if (newColor.isValid()) {
			item->setEventColor(newColor);
			auto original = model->findEventById(eventId);
			if (!original)
				return;
			TimelineEvent updatedEvt = *original;
			updatedEvt.color = newColor;
			model->replaceEventById(eventId, updatedEvt);
		}
	});
}

void TimelineDock::repairMissingTargets()
{
	if (!timelineReady() || !rippleEditAllowed() || draggingPlayhead || draggingEndMarker)
		return;
	const auto generation = documentGeneration.load();
	// Do not enumerate plugin properties while holding references into the live model.
	const auto snapshot = model->getEvents();
	struct Group {
		std::vector<TimelineEvent> cues;
		QComboBox *choice = nullptr;
	};
	QList<Group> groups;
	QHash<QString, int> indices;
	int unsupported = 0;
	for (const auto &cue : snapshot) {
		if (!ObsExecutor::hasMissingTarget(cue))
			continue;
		const auto key = CueTargetRepair::groupKey(cue);
		if (key.isEmpty()) {
			++unsupported;
			continue;
		}
		if (!indices.contains(key)) {
			indices.insert(key, groups.size());
			groups.append(Group{});
		}
		groups[indices.value(key)].cues.push_back(cue);
	}
	if (generation != documentGeneration.load() || !timelineReady())
		return;
	if (groups.isEmpty()) {
		QMessageBox::information(this, tr("Repair cue targets"),
					 unsupported
						 ? tr("%1 missing cue(s) require individual editing.").arg(unsupported)
						 : tr("No missing cue targets found."));
		return;
	}
	QDialog dialog(this);
	dialog.setObjectName("timeline-repair-dialog");
	dialog.setWindowTitle(tr("Repair missing cue targets"));
	dialog.resize(680, 440);
	auto *layout = new QVBoxLayout(&dialog);
	auto *intro = new QLabel(tr(
		"Choose a replacement for each broken target. All cues in a group will be repaired together. Unselected groups are unchanged."));
	intro->setWordWrap(true);
	layout->addWidget(intro);
	if (unsupported) {
		auto *note = new QLabel(tr("%1 other missing cue(s) require individual editing.").arg(unsupported));
		note->setWordWrap(true);
		layout->addWidget(note);
	}
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	auto *body = new QWidget;
	auto *form = new QFormLayout(body);
	form->setRowWrapPolicy(QFormLayout::WrapLongRows);
	const auto catalog = MacroParameter::targets();
	QHash<int, CueTargetRepair::Choices> catalogs;
	for (int i = 0; i < groups.size(); ++i) {
		auto &group = groups[i];
		const auto &first = group.cues.front();
		const auto family = CueTargetRepair::family(first);
		const int key = int(family);
		if (!catalogs.contains(key))
			catalogs.insert(key, CueTargetRepair::choices(family, catalog));
		group.choice = new QComboBox;
		group.choice->setObjectName(QString("timeline-repair-target-%1").arg(i));
		group.choice->addItem(tr("Leave unchanged"), QString());
		for (const auto &choice : catalogs.value(key)) {
			bool compatible = std::all_of(group.cues.begin(), group.cues.end(), [&](const auto &cue) {
				return CueTargetRepair::rebind(cue, choice.id).has_value();
			});
			if (compatible)
				group.choice->addItem(choice.label, choice.id);
		}
		auto *label =
			new QLabel(tr("%1 · %2 cue(s)").arg(CueTargetRepair::groupLabel(first)).arg(group.cues.size()));
		label->setTextFormat(Qt::PlainText);
		label->setToolTip(CueTargetRepair::groupKey(first));
		label->setWordWrap(true);
		form->addRow(label, group.choice);
		if (group.choice->count() == 1)
			group.choice->setToolTip(tr("No compatible replacement is currently available."));
	}
	scroll->setWidget(body);
	layout->addWidget(scroll, 1);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
	connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	if (generation != documentGeneration.load() || !timelineReady() || dialog.exec() != QDialog::Accepted ||
	    generation != documentGeneration.load() || !timelineReady() || !rippleEditAllowed() || draggingPlayhead ||
	    draggingEndMarker)
		return;
	std::vector<std::pair<TimelineEvent, TimelineEvent>> edits;
	for (const auto &group : groups) {
		const auto choice = group.choice->currentData().toString();
		if (choice.isEmpty())
			continue;
		for (const auto &cue : group.cues) {
			const auto replacement = CueTargetRepair::rebind(cue, choice);
			if (!replacement || !ObsExecutor::hasMissingTarget(cue)) {
				QMessageBox::warning(
					this, tr("Repair cue targets"),
					tr("A target changed while the dialog was open. No cues were repaired."));
				return;
			}
			edits.emplace_back(cue, *replacement);
		}
	}
	if (edits.empty() || generation != documentGeneration.load() || !timelineReady() || !rippleEditAllowed())
		return;
	if (!model->replaceEventsChecked(edits)) {
		QMessageBox::warning(this, tr("Repair cue targets"),
				     tr("The timeline changed while the dialog was open. No cues were repaired."));
		return;
	}
	debounceSaveTimer->start();
}

void TimelineDock::refreshVisibleCueHealth()
{
	if (!isVisible() || !view || !view->isVisible() || scheduler->isPlaying() || isDragging || loadingTimeline ||
	    automationRecorder.active())
		return;
	const auto visible = scene->items(view->mapToScene(view->viewport()->rect()), Qt::IntersectsItemBoundingRect);
	QList<TimelineEventItem *> cues;
	for (auto *graphics : visible)
		if (auto *item = dynamic_cast<TimelineEventItem *>(graphics))
			cues.append(item);
	if (cues.isEmpty()) {
		cueHealthCursor = 0;
		return;
	}
	// Probe at most four bindings per interval, rotating through visible
	// cues. In particular, OBS property enumeration is not a paint operation.
	const int count = std::min(4, int(cues.size()));
	cueHealthCursor %= cues.size();
	for (int i = 0; i < count; ++i) {
		auto *item = cues[(cueHealthCursor + i) % cues.size()];
		if (const auto evt = model->findEventById(item->getEventId()))
			item->setTargetMissing(ObsExecutor::hasMissingTarget(*evt));
	}
	cueHealthCursor = (cueHealthCursor + count) % cues.size();
}

void TimelineDock::rebuildEventItems()
{
	rebuildScheduled = false;
	if (isDragging) {
		rebuildScheduled = true;
		return;
	}

	const auto &events = model->getEvents();

	// Build set of current IDs for stale-item removal
	QSet<QString> currentIds;
	currentIds.reserve(static_cast<int>(events.size()));

	// Sort by time so stacking lane assignment is correct
	// even after insertions at arbitrary positions.
	std::vector<size_t> sortedIdx(events.size());
	for (size_t i = 0; i < events.size(); i++)
		sortedIdx[i] = i;
	std::sort(sortedIdx.begin(), sortedIdx.end(),
		  [&](size_t a, size_t b) { return events[a].timeMs < events[b].timeMs; });

	// Track stacked lanes for events that are close enough to visually overlap.
	// The lane is considered occupied until the item's right edge has cleared
	// (event time + item width in ms), not just the event's start time.
	const double STACK_TOLERANCE_MS = 50.0;
	const double itemSize = compactMode ? TimelineEventItem::COMPACT_SIZE : TimelineEventItem::ITEM_SIZE;
	const double itemWidthMs = pixelsPerSecond > 0.0 ? (itemSize / pixelsPerSecond) * 1000.0 + 4.0
							 : STACK_TOLERANCE_MS;
	std::vector<double> stackLaneLastTimes;

	for (size_t ii = 0; ii < events.size(); ii++) {
		const size_t i = sortedIdx[ii];
		const auto &evt = events[i];
		currentIds.insert(evt.id);

		int stackIndex = 0;
		for (; stackIndex < static_cast<int>(stackLaneLastTimes.size()); ++stackIndex) {
			if (evt.timeMs - stackLaneLastTimes[stackIndex] >= STACK_TOLERANCE_MS)
				break;
		}
		if (stackIndex == static_cast<int>(stackLaneLastTimes.size())) {
			stackLaneLastTimes.push_back(evt.timeMs + itemWidthMs);
		} else {
			stackLaneLastTimes[stackIndex] = evt.timeMs + itemWidthMs;
		}

		QColor borderColor = palette().color(QPalette::Text);
		QColor selectionColor = palette().color(QPalette::Highlight);
		QColor bgColor = palette().color(QPalette::Base);
		QColor labelText = palette().color(QPalette::Text);
		QColor labelBg = palette().color(QPalette::Base);

		TimelineEventItem *item = eventItemMap.value(evt.id, nullptr);
		if (!item) {
			// Create new item (suppress drag signals during setup)
			item = new TimelineEventItem(evt.timeMs, pixelsPerSecond, evt.type, evt.color,
						     evt.customIconPath);
			item->setEventId(evt.id);
			item->setSuppressDragSignals(true);
			item->setBorderColor(borderColor);
			item->setSelectionColor(selectionColor);
			item->setBackgroundColor(bgColor);
			item->setLabelColors(labelText, labelBg);
			item->setCompactMode(compactMode);
			item->setMaxTime(scheduler && scheduler->getEndTime() > 0 ? scheduler->getEndTime() : -1.0);
			scene->addItem(item);
			connectItemSignals(item, evt.id);
			item->setSuppressDragSignals(false);
			eventItemMap[evt.id] = item;
		} else {
			// Update existing item properties
			item->setSuppressDragSignals(true);
			item->setCompactMode(compactMode);
			item->setPixelsPerSecond(pixelsPerSecond);
			item->setTimeMs(evt.timeMs);
			item->setMaxTime(scheduler && scheduler->getEndTime() > 0 ? scheduler->getEndTime() : -1.0);
			item->setSuppressDragSignals(false);
			item->setEventType(evt.type);
			item->setEventColor(evt.color);
			item->setCustomIconPath(evt.customIconPath);
			item->setBorderColor(borderColor);
			item->setSelectionColor(selectionColor);
			item->setBackgroundColor(bgColor);
			item->setLabelColors(labelText, labelBg);
		}
		item->setStackOffset(stackIndex);

		item->setHasDuration(evt.hasDuration && evt.type != TimelineEventType::FreezeTime);
		item->setDuration(evt.durationMs);
		item->setMuted(evt.muted);
		item->setManualCueType(evt.type != TimelineEventType::FreezeTime,
				       evt.hasDuration && evt.durationMs > 0 &&
					       evt.type != TimelineEventType::FreezeTime);
		item->setRampVisualization(evt.type == TimelineEventType::SetParameterValue && evt.hasDuration
						   ? MacroParameter::decodeRamp(evt.data.toString())
						   : std::nullopt);
		item->setSnapEnabled(snapEnabled);
		item->setSnapInterval(getSnapIntervalMs());

		// Tooltip and label
		QString typeStr;
		switch (evt.type) {
		case TimelineEventType::AitumAction:
			typeStr = obs_module_text("EventType.AitumAction");
			break;
		case TimelineEventType::SourceAction:
			typeStr = obs_module_text("EventType.SourceAction");
			break;
		case TimelineEventType::DataConditionalScene:
			typeStr = obs_module_text("EventType.DataConditionalScene");
			break;
		case TimelineEventType::SceneSwitch:
			typeStr = obs_module_text("EventType.SceneSwitch");
			break;
		case TimelineEventType::SourceShow:
			typeStr = obs_module_text("EventType.SourceShow");
			break;
		case TimelineEventType::SourceHide:
			typeStr = obs_module_text("EventType.SourceHide");
			break;
		case TimelineEventType::MediaStart:
			typeStr = obs_module_text("EventType.MediaStart");
			break;
		case TimelineEventType::MediaStop:
			typeStr = obs_module_text("EventType.MediaStop");
			break;
		case TimelineEventType::MediaPause:
			typeStr = obs_module_text("EventType.MediaPause");
			break;
		case TimelineEventType::MediaResume:
			typeStr = obs_module_text("EventType.MediaResume");
			break;
		case TimelineEventType::FreezeTime:
			typeStr = obs_module_text("EventType.FreezeTime");
			break;
		case TimelineEventType::SetParameterValue:
			typeStr = obs_module_text("EventType.SetParameterValue");
			break;
		case TimelineEventType::MediaSeekTo:
			typeStr = obs_module_text("EventType.MediaSeekTo");
			break;
		case TimelineEventType::FilterEnable:
			typeStr = obs_module_text("EventType.FilterEnable");
			break;
		case TimelineEventType::FilterDisable:
			typeStr = obs_module_text("EventType.FilterDisable");
			break;
		case TimelineEventType::HotkeyTrigger:
			typeStr = obs_module_text("EventType.HotkeyTrigger");
			break;
		case TimelineEventType::TriggerTimeline:
			typeStr = obs_module_text("EventType.TriggerTimeline");
			break;
		default:
			typeStr = obs_module_text("EventType.Unknown");
			break;
		}
		double timeSec = evt.timeMs / 1000.0;
		int minutes = static_cast<int>(timeSec) / 60;
		int seconds = static_cast<int>(timeSec) % 60;
		int ms = static_cast<int>(evt.timeMs) % 1000;
		QString targetDisplay = evt.type == TimelineEventType::FreezeTime
						? QString::fromUtf8(obs_module_text("TimelineDock.FreezeLabel"))
							  .arg(freezeDurationMs(evt) / 1000.0, 0, 'g', 8)
						: evt.sourceName;
		if (!evt.filterName.isEmpty()) {
			targetDisplay += "::" + evt.filterName;
		}
		if (evt.type == TimelineEventType::SetParameterValue) {
			if (const auto cue = MacroParameter::decodeValue(evt.data.toString()))
				targetDisplay += " / " + MacroParameter::displayValue(*cue);
			else if (const auto ramp = MacroParameter::decodeRamp(evt.data.toString()))
				targetDisplay += " / " + MacroParameter::displayValue(ramp->start) + " → " +
						 QString::number(ramp->end, 'g', 12) + " (" + ramp->easing + ")";
		}
		if (evt.type == TimelineEventType::MediaSeekTo) {
			const auto media = MediaTarget::decode(evt.data.toString());
			if (media.valid && MediaTarget::isExplicit(evt.data.toString()))
				targetDisplay += QStringLiteral(" @ %1 s").arg(media.positionMs / 1000.0, 0, 'f', 3);
		}

		QString tooltip =
			QString("%1\nTarget: %2\nTime: %3:%4.%5\n\nDouble-click: edit  •  Right-click: options")
				.arg(typeStr)
				.arg(targetDisplay)
				.arg(minutes, 2, 10, QChar('0'))
				.arg(seconds, 2, 10, QChar('0'))
				.arg(ms / 10, 2, 10, QChar('0'));
		if (evt.muted)
			tooltip.prepend(QString::fromUtf8(obs_module_text("TimelineDock.MutedCue")) + "\n");
		item->setCueTooltip(tooltip);
		if (evt.type == TimelineEventType::FreezeTime)
			item->setEventLabel(evt.showLabel && !evt.label.isEmpty() ? evt.label : targetDisplay);
		else
			item->setEventLabel(evt.label.isEmpty() ? evt.sourceName : evt.label);
		item->setShowLabel(evt.showLabel || evt.type == TimelineEventType::FreezeTime);
	}

	auto it = eventItemMap.begin();
	while (it != eventItemMap.end()) {
		if (!currentIds.contains(it.key())) {
			if (it.value()) {
				scene->removeItem(it.value());
				delete it.value();
			}
			it = eventItemMap.erase(it);
		} else {
			++it;
		}
	}

	eventContentHeight = 0;
	eventContentRight = 0;
	for (auto *item : eventItemMap) {
		if (item) {
			const auto bounds = item->sceneBoundingRect();
			eventContentHeight = std::max(eventContentHeight, bounds.bottom());
			eventContentRight = std::max(eventContentRight, bounds.right());
		}
	}
	updateViewportGeometry();

	// Empty hint
	if (events.empty()) {
		if (!emptyHintItem) {
			emptyHintItem = scene->addSimpleText(
				"Double-click timeline or press Add Event to create your first event");
			QColor hintColor = palette().color(QPalette::Text);
			hintColor.setAlpha(128);
			emptyHintItem->setBrush(QBrush(hintColor));
			QFont hintFont = QApplication::font();
			hintFont.setPointSize(10);
			emptyHintItem->setFont(hintFont);
			emptyHintItem->setZValue(-5);
		}

		const double x = std::max(20.0, scene->sceneRect().width() * 0.1);
		emptyHintItem->setPos(x, 60);
		emptyHintItem->setVisible(true);
	} else if (emptyHintItem) {
		emptyHintItem->setVisible(false);
	}
}

void TimelineDock::clearEventItems()
{
	for (TimelineEventItem *item : eventItemMap) {
		if (item) {
			scene->removeItem(item);
			delete item;
		}
	}
	eventItemMap.clear();
}

void TimelineDock::onEventDoubleClicked(TimelineEventItem *item, const QString &eventId)
{
	Q_UNUSED(item);
	auto original = model->findEventById(eventId);
	if (!original)
		return;

	TimelineEvent evt = *original;
	const auto generation = documentGeneration.load();
	EventEditor editor(evt, this);

	if (editor.exec() == QDialog::Accepted && generation == documentGeneration.load() && timelineReady()) {
		editor.getUpdatedEvent(evt);
		evt.id = eventId; // Preserve ID
		model->replaceEventById(eventId, evt);
		debounceSaveTimer->start();
	}
}

void TimelineDock::updateZoomLabel()
{
	QString zoomText = QString("x%1").arg(pixelsPerSecond / 100.0, 0, 'g', 3);

	zoomLabelCache = zoomText;
	if (zoomLabel) {
		zoomLabel->setText(zoomLabelCache);
		updateZoomLabelPosition();
	}
}

void TimelineDock::updateHistoryControls()
{
	const bool allowed = !scheduler->isPlaying() && !isDragging && !loadingTimeline;
	if (undoAction)
		undoAction->setEnabled(allowed && model->canUndo());
	if (redoAction)
		redoAction->setEnabled(allowed && model->canRedo());
}

void TimelineDock::undoEdit()
{
	if (!scheduler->isPlaying() && !isDragging && !loadingTimeline)
		model->undo();
}

void TimelineDock::redoEdit()
{
	if (!scheduler->isPlaying() && !isDragging && !loadingTimeline)
		model->redo();
}

void TimelineDock::updatePlayButtonIcon()
{
	updateHistoryControls();
	int size = compactMode ? 28 : 32;
	updateMoonButtonIcon(playButton, scheduler->isPlaying() ? ThemeIcons::MOON_PAUSE : ThemeIcons::MOON_PLAY, size,
			     QString(), 6);
	if (timecodeDisplay) {
		timecodeDisplay->setPlaying(scheduler->isPlaying());
		timecodeDisplay->setFrozen(scheduler->isFrozen());
		timecodeDisplay->setCompactMode(compactMode);
	}
}

void TimelineDock::updateRecordButtonIcon()
{
	const bool recording = recordAutomationButton->isChecked();
	updateMoonButtonIcon(recordAutomationButton,
			     recording ? ThemeIcons::MOON_RECORD_ACTIVE : ThemeIcons::MOON_RECORD,
			     compactMode ? 28 : 32, QString(), 6);
	recordAutomationButton->setAccessibleName(obs_module_text(recording ? "TimelineDock.FinishAutomationRecording"
									    : "TimelineDock.RecordAutomation"));
	recordAutomationButton->setToolTip(obs_module_text(recording ? "TimelineDock.FinishAutomationRecording"
								     : "TimelineDock.RecordAutomationTooltip"));
}

void TimelineDock::updateToolbarIcons()
{
	int primarySize = compactMode ? 28 : 32;
	int secondarySize = compactMode ? 24 : 28;
	int zoomSize = compactMode ? 20 : 24;

	updateMoonButtonIcon(settingsButton, ThemeIcons::MOON_MENU, primarySize, QString(), 8);
	updatePlayButtonIcon();
	updateMoonButtonIcon(stopButton, ThemeIcons::MOON_STOP, primarySize, QString(), 6);
	updateRecordButtonIcon();
	updateMoonButtonIcon(zoomOutButton, ThemeIcons::MOON_MINUS, zoomSize, QString(), 6);
	updateMoonButtonIcon(zoomInButton, ThemeIcons::MOON_PLUS, zoomSize, QString(), 6);
	updateMoonButtonIcon(snapCheckbox,
			     snapCheckbox->isChecked() ? ThemeIcons::MOON_LOCK : ThemeIcons::MOON_LOCK_OFF,
			     secondarySize, QString(), 8);
	updateMoonButtonIcon(loopCheckbox, ThemeIcons::MOON_RELOAD, secondarySize, QString(), 8);
	updateMoonButtonIcon(timeModeBtn, ThemeIcons::MOON_CLOCK, secondarySize, QString(), 8);
	updateMoonButtonIcon(bpmModeBtn, ThemeIcons::MOON_MUSIC, secondarySize, QString(), 8);

	updateMoonButtonIcon(addEventButton, ThemeIcons::MOON_PLUS, secondarySize,
			     obs_module_text("TimelineDock.AddEvent"), 6);
}

void TimelineDock::applyThemeColorsToItems()
{
	// Make sure our widget palette reflects the current OBS theme before we read colors.
	ensurePolished();

	QColor borderColor = palette().color(QPalette::Text);
	QColor selectionColor = palette().color(QPalette::Highlight);
	QColor bgColor = palette().color(QPalette::Base);
	QColor labelText = palette().color(QPalette::Text);
	QColor labelBg = palette().color(QPalette::Base);

	for (TimelineEventItem *item : eventItemMap) {
		if (!item)
			continue;
		item->setBorderColor(borderColor);
		item->setSelectionColor(selectionColor);
		item->setBackgroundColor(bgColor);
		item->setLabelColors(labelText, labelBg);
	}
}

QColor TimelineDock::computePlayheadColor() const
{
	return palette().color(QPalette::Link);
}

void TimelineDock::updateMoonButtonIcon(QAbstractButton *btn, const char *inner, int size, const QString &label,
					int iconSizeOffset)
{
	if (!btn)
		return;
	btn->ensurePolished();
	bool onHighlight = btn->isCheckable() && btn->isChecked();
	QColor color = btn->palette().color(onHighlight ? QPalette::HighlightedText : QPalette::ButtonText);

	QByteArray svgData = ThemeIcons::wrapIconMoon(inner, color.name());
	QPixmap pixmap = QPixmap::fromImage(QImage::fromData(svgData));
	if (!pixmap.isNull()) {
		btn->setIcon(QIcon(pixmap));
		btn->setIconSize(QSize(size - iconSizeOffset, size - iconSizeOffset));
	}

	btn->setText(label);
	// A fixed-height toolbar control may be smaller than the theme's
	// ordinary pushbutton. Qt drops oversized radii instead of clamping
	// them. Keep the cap inside the actual painted rectangle, including
	// the theme's margins, and flatten only the internal group seam.
	const int radius = qMax(2, size / 2 - 3);
	const auto name = btn->objectName();
	const bool left = name == "timeline-zoom-out-btn" || name == "timeline-time-mode-btn";
	const bool right = name == "timeline-zoom-in-btn" || name == "timeline-bpm-mode-btn";
	QString rules = QString("QPushButton { border-radius: %1px;").arg(radius);
	if (left)
		rules +=
			" border-top-right-radius: 0px; border-bottom-right-radius: 0px; margin-right: 0px; border-right: none;";
	if (right)
		rules +=
			" border-top-left-radius: 0px; border-bottom-left-radius: 0px; margin-left: 0px; border-left: none;";
	if (name == "timeline-zoom-out-btn" || name == "timeline-zoom-in-btn")
		rules += " padding: 1px;";
	else if (left || right || name == "timeline-snap-toggle" || name == "timeline-loop-toggle")
		rules += " padding: 4px;";
	rules += " }";
	if (btn->isCheckable())
		rules +=
			" QPushButton:checked { background-color: palette(highlight); color: palette(highlighted-text); }";
	if (btn->styleSheet() != rules)
		btn->setStyleSheet(rules);
	if (label.isEmpty()) {
		btn->setFixedSize(size, size);
	} else {
		btn->setFixedHeight(size);
		btn->setMinimumWidth(size);
		btn->setMaximumWidth(16777215);
	}
}

void TimelineDock::setupModeToggle()
{
	timeModeBtn->setCheckable(true);
	bpmModeBtn->setCheckable(true);
	timeModeBtn->setAutoExclusive(true);
	bpmModeBtn->setAutoExclusive(true);

	// Set initial state
	if (gridToBpm) {
		bpmModeBtn->setChecked(true);
	} else {
		timeModeBtn->setChecked(true);
	}

	// Styling to join the buttons
	QString leftStyle = "QPushButton { border-top-right-radius: 0px; border-bottom-right-radius: 0px; "
			    "border-right: none; padding: 4px; }"
			    "QPushButton:checked { background-color: palette(highlight); }";
	QString rightStyle = "QPushButton { border-top-left-radius: 0px; border-bottom-left-radius: 0px; "
			     "border-left: none; padding: 4px; }"
			     "QPushButton:checked { background-color: palette(highlight); }";
	timeModeBtn->setStyleSheet(leftStyle);
	bpmModeBtn->setStyleSheet(rightStyle);

	connect(timeModeBtn, &QPushButton::toggled, [this](bool checked) {
		if (checked && gridToBpm) {
			// Switching to Time mode
			gridTypeCombo->blockSignals(true);
			gridTypeCombo->setCurrentIndex(0);
			gridTypeCombo->blockSignals(false);
			onGridModeChanged(0);
		}
	});
	connect(bpmModeBtn, &QPushButton::toggled, [this](bool checked) {
		if (checked && !gridToBpm) {
			// Switching to BPM mode
			gridTypeCombo->blockSignals(true);
			gridTypeCombo->setCurrentIndex(1);
			gridTypeCombo->blockSignals(false);
			onGridModeChanged(1);
		}
	});

	modeToggleContainer = new QWidget(this);
	QHBoxLayout *toggleLayout = new QHBoxLayout(modeToggleContainer);
	toggleLayout->setSpacing(0);
	toggleLayout->setContentsMargins(0, 0, 0, 0);
	toggleLayout->addWidget(timeModeBtn);
	toggleLayout->addWidget(bpmModeBtn);
}
