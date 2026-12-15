// Timeline bank/persistence members of TimelineDock (roadmap #97 split).
// Pure move from timeline-dock.cpp: no behavior change.
#include "timeline-dock.h"
#include "timeline-serialization.h"
#include "timeline-event-item.h"
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSet>
#include <QUuid>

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
						   showRecordButton, preservedRootFields, preservedSettingsFields);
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
