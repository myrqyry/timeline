#include "production-morph.h"
#include "production-snapshot.h"
#include <QHBoxLayout>
#include "shared-synapse/morph_progress_v1.hpp"
#include <QDateTime>
#include <mutex>
#include <obs.hpp>
#include <cstring>
#include <obs-module.h>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <cmath>
#include <utility>

using namespace LinkedControl;
namespace {
std::mutex morphMutex;
synapse::MorphProgressV1 morphSnapshot{};
uint64_t nextSession = 0;
QString browserIdentity(obs_source_t *source)
{
	if (!source || obs_source_removed(source) ||
	    std::strcmp(obs_source_get_unversioned_id(source), "browser_source") != 0)
		return {};
	OBSDataAutoRelease settings(obs_source_get_settings(source));
	const bool local = obs_data_get_bool(settings, "is_local_file");
	const auto path = QString::fromUtf8(obs_data_get_string(settings, local ? "local_file" : "url"));
	return path.isEmpty() ? QString() : QString(local ? "file:" : "url:") + path;
}
} // namespace
MODULE_EXPORT bool timeline_morph_progress_v1(synapse::MorphProgressV1 *out, uint32_t size)
{
	if (!out || size != sizeof(*out))
		return false;
	*out = {};
	std::unique_lock<std::mutex> lock(morphMutex, std::try_to_lock);
	if (!lock || !synapse::valid_morph_v1(morphSnapshot, os_gettime_ns()))
		return false;
	*out = morphSnapshot;
	return true;
}
bool ProductionMorph::browserValid() const
{
	if (browserUuid_.isEmpty())
		return true;
	OBSSourceAutoRelease source(obs_get_source_by_uuid(browserUuid_.toUtf8().constData()));
	return !browserIdentity_.isEmpty() && browserIdentity(source) == browserIdentity_;
}
void ProductionMorph::publish(double progress, uint32_t state)
{
	synapse::MorphProgressV1 frame{};
	frame.timestamp_ns = os_gettime_ns();
	frame.session = session_;
	frame.progress = float(progress);
	frame.eased = float(MacroParameter::rampValue({{{}, 0.0}, 1.0, easing_}, progress));
	frame.state = state;
	frame.duration_ms = uint32_t(duration_);
	{
		std::lock_guard<std::mutex> lock(morphMutex);
		morphSnapshot = frame;
	}
	lastProgress_ = progress;
	// Only the source chosen by the operator receives the fixed-name event.
	// No global browser broadcast, arbitrary code or URL modification.
	if (browserUuid_.isEmpty() || !browserValid())
		return;
	OBSSourceAutoRelease source(obs_get_source_by_uuid(browserUuid_.toUtf8().constData()));
	if (!source)
		return;
	const auto payload = QJsonDocument(QJsonObject{{"version", 1},
						       {"session", QString::number(frame.session)},
						       {"progress", double(frame.progress)},
						       {"eased", double(frame.eased)},
						       {"state", int(frame.state)},
						       {"duration", int(frame.duration_ms)},
						       {"timestamp", QDateTime::currentMSecsSinceEpoch()},
						       {"opacity", browserOpacity_}})
				     .toJson(QJsonDocument::Compact);
	calldata_t data;
	calldata_init(&data);
	calldata_set_string(&data, "eventName", "synapseProductionMorphV1");
	calldata_set_string(&data, "jsonString", payload.constData());
	proc_handler_call(obs_source_get_proc_handler(source), "javascript_event", &data);
	calldata_free(&data);
}

ProductionMorph::ProductionMorph(MacroStripDock *dock, std::function<bool()> blocked)
	: dock_(dock),
	  blocked_(std::move(blocked))
{
	timer_.setInterval(80);
	connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
	menu_ = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("Timeline Production Morph"));
	if (menu_) {
		menu_->setObjectName("timeline-production-morph");
		connect(menu_, &QAction::triggered, this, [this] { open(); });
	}
	connect(dock, &MacroStripDock::parameterCommitted, this, [this](const MacroParameterBinding &, double) {
		if (!lanes_.isEmpty() && !applying_)
			stop("Manual Macro Strip adjustment");
	});
	connect(dock, &MacroStripDock::morphRequested, this, &ProductionMorph::requestLook);
	obs_frontend_add_event_callback(frontend, this);
}
ProductionMorph::~ProductionMorph()
{
	stop("Unloaded");
	{
		std::lock_guard<std::mutex> lock(morphMutex);
		morphSnapshot = {};
	}
	if (!exited_)
		obs_frontend_remove_event_callback(frontend, this);
	if (dialog_)
		dialog_->reject();
	if (menu_)
		delete menu_.data();
}
void ProductionMorph::stop(const QString &reason)
{
	if (!lanes_.isEmpty() && reason != "Completed")
		publish(lastProgress_, synapse::MorphAborted);
	++generation_;
	timer_.stop();
	lanes_.clear();
	browserUuid_.clear();
	browserIdentity_.clear();
	status_ = reason;
	if (dock_ && !target_.isEmpty())
		emit dock_->morphStatusChanged(target_, reason);
	if (menu_) {
		menu_->setText("Timeline Production Morph");
		menu_->setToolTip(reason);
	}
}
void ProductionMorph::open()
{
	if (!ready_ || dialog_)
		return;
	if (!lanes_.isEmpty()) {
		stop("Stopped by operator");
		return;
	}
	QDialog dialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
	dialog_ = &dialog;
	dialog.setWindowTitle("Production Morph");
	auto *form = new QFormLayout(&dialog);
	auto *info = new QLabel("Previous state: " + status_ +
				"\nTransition from actual live values to one linked Macro Strip position. "
				"All numeric destinations share one clock. Opening this dialog makes no writes.");
	info->setWordWrap(true);
	form->addRow(info);
	auto *target = new QComboBox;
	target->setObjectName("morph-target");
	const auto available = choices(dock_);
	for (const auto &entry : available)
		target->addItem(entry.label, entry.id);
	if (target->findData(target_) >= 0)
		target->setCurrentIndex(target->findData(target_));
	auto *position = new QSpinBox;
	position->setObjectName("morph-position");
	position->setRange(0, 100);
	position->setSuffix("%");
	position->setValue(position_);
	auto *duration = new QSpinBox;
	duration->setObjectName("morph-duration");
	duration->setRange(250, 30000);
	duration->setSingleStep(250);
	duration->setSuffix(" ms");
	duration->setValue(duration_);
	auto *easing = new QComboBox;
	easing->setObjectName("morph-easing");
	for (const auto &item : QList<QPair<QString, QString>>{{"Linear", "linear"},
							       {"Ease in", "ease-in"},
							       {"Ease out", "ease-out"},
							       {"Ease in/out", "ease-in-out"}})
		easing->addItem(item.first, item.second);
	easing->setCurrentIndex(easing->findData(easing_));
	form->addRow("Linked control", target);
	auto *destination = new QComboBox;
	destination->setObjectName("morph-destination");
	destination->addItem("Linked position", "position");
	destination->addItem("Saved look A", "a");
	destination->addItem("Saved look B", "b");
	form->addRow("Destination", destination);
	form->addRow("Destination position", position);
	form->addRow("Duration", duration);
	form->addRow("Curve", easing);
	auto *browser = new QComboBox;
	browser->setObjectName("morph-browser");
	browser->addItem("None", QString());
	obs_enum_sources(
		[](void *p, obs_source_t *source) {
			if (!browserIdentity(source).isEmpty())
				static_cast<QComboBox *>(p)->addItem(QString::fromUtf8(obs_source_get_name(source)),
								     QString::fromUtf8(obs_source_get_uuid(source)));
			return true;
		},
		browser);
	auto *opacity = new QSpinBox;
	opacity->setObjectName("morph-browser-opacity");
	opacity->setRange(0, 100);
	opacity->setSuffix("%");
	opacity->setValue(100);
	opacity->setEnabled(false);
	connect(browser, qOverload<int>(&QComboBox::currentIndexChanged), opacity,
		[opacity](int i) { opacity->setEnabled(i > 0); });
	form->addRow("Browser layer (optional)", browser);
	form->addRow("Browser destination opacity", opacity);
	auto *captureA = new QPushButton("Capture / replace A");
	captureA->setObjectName("morph-capture-a");
	auto *captureB = new QPushButton("Capture / replace B");
	captureB->setObjectName("morph-capture-b");
	auto *captureRow = new QHBoxLayout;
	captureRow->addWidget(captureA);
	captureRow->addWidget(captureB);
	form->addRow("Saved looks", captureRow);
	auto *lookStatus = new QLabel;
	lookStatus->setWordWrap(true);
	form->addRow(lookStatus);

	auto *hint = new QLabel(
		"Saved looks capture native values; browser opacity is the authored value above. Stop using this Tools action or adjust a control manually. "
		"A changed or missing target aborts the whole morph at its last values. "
		"Unavailable during Timeline playback/recording, Crowd Conductor, or Studio Mode.");
	hint->setWordWrap(true);
	form->addRow(hint);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Morph");
	buttons->button(QDialogButtonBox::Ok)
		->setEnabled(target->count() > 0 && !blocked_() && !obs_frontend_preview_program_mode_active());
	form->addRow(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	const auto original = collection();
	char *rawDirectory = obs_module_config_path("production-morph-snapshots");
	const auto directory = QString::fromUtf8(rawDirectory ? rawDirectory : "");
	bfree(rawDirectory);
	auto currentShape = [&]() -> std::optional<ProductionSnapshot::Shape> {
		if (!ready_ || blocked_() || obs_frontend_preview_program_mode_active() || original != collection() ||
		    target->currentIndex() < 0)
			return {};
		const auto chosen = available.at(target->currentIndex());
		const auto fresh = choices(dock_);
		if (std::none_of(fresh.begin(), fresh.end(), [&](const auto &entry) {
			    return entry.id == chosen.id && entry.record == chosen.record;
		    }))
			return {};
		const auto macro = decode(chosen.record);
		return macro ? ProductionSnapshot::captureShape(*macro) : std::nullopt;
	};
	auto slotPath = [&](const QString &slot) {
		return target->currentIndex() < 0
			       ? QString()
			       : ProductionSnapshot::path(directory, original, target->currentData().toString(), slot);
	};
	auto loadLook = [&](const QString &slot,
			    const ProductionSnapshot::Shape &shape) -> std::optional<ProductionSnapshot::Look> {
		auto saved = ProductionSnapshot::read(slotPath(slot));
		if (!saved || !ProductionSnapshot::matches(*saved, shape))
			return {};
		if (!saved->browser.isEmpty()) {
			OBSSourceAutoRelease source(obs_get_source_by_uuid(saved->browser.toUtf8().constData()));
			const auto identity = browserIdentity(source);
			if (identity.isEmpty() || ProductionSnapshot::hash(identity.toUtf8()) != saved->browserHash ||
			    browser->findData(saved->browser) < 0)
				return {};
		}
		return saved;
	};
	auto refresh = [&] {
		const auto shape = currentShape();
		const auto mode = destination->currentData().toString();
		const bool positional = mode == "position";
		const auto a = shape ? loadLook("a", *shape) : std::nullopt;
		const auto b = shape ? loadLook("b", *shape) : std::nullopt;
		const auto selected = mode == "a" ? a : b;
		position->setEnabled(positional);
		browser->setEnabled(positional);
		captureA->setEnabled(positional && shape.has_value() && !directory.isEmpty());
		captureB->setEnabled(positional && shape.has_value() && !directory.isEmpty());
		if (!positional && selected) {
			browser->setCurrentIndex(browser->findData(selected->browser));
			opacity->setValue(selected->opacity);
		}
		opacity->setEnabled(positional && browser->currentIndex() > 0);
		buttons->button(QDialogButtonBox::Ok)
			->setEnabled(shape.has_value() && (positional || selected.has_value()));
		lookStatus->setText(
			QString("A: %1 · B: %2")
				.arg(a ? "Ready" : "Missing or incompatible", b ? "Ready" : "Missing or incompatible"));
	};
	auto capture = [&](const QString &slot) {
		auto shape = currentShape();
		if (!shape || destination->currentData().toString() != "position")
			return;
		const auto uuid = browser->currentData().toString();
		QString identityHash;
		if (!uuid.isEmpty()) {
			OBSSourceAutoRelease source(obs_get_source_by_uuid(uuid.toUtf8().constData()));
			const auto identity = browserIdentity(source);
			if (identity.isEmpty()) {
				lookStatus->setText("Browser source unavailable");
				return;
			}
			identityHash = ProductionSnapshot::hash(identity.toUtf8());
		}
		const bool saved =
			ProductionSnapshot::save(slotPath(slot), *shape, uuid, identityHash, opacity->value());
		refresh();
		if (!saved)
			lookStatus->setText("Capture failed; previous saved file preserved.");
	};
	connect(captureA, &QPushButton::clicked, &dialog, [&] { capture("a"); });
	connect(captureB, &QPushButton::clicked, &dialog, [&] { capture("b"); });
	connect(target, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&] { refresh(); });
	connect(destination, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&] { refresh(); });
	refresh();
	const bool accepted = dialog.exec() == QDialog::Accepted;
	dialog_.clear();
	if (!accepted || !ready_ || blocked_() || obs_frontend_preview_program_mode_active() ||
	    original != collection() || target->currentIndex() < 0)
		return;
	const auto chosen = available.at(target->currentIndex());
	start(chosen, original, destination->currentData().toString(), position->value(), duration->value(),
	      easing->currentData().toString(), browser->currentData().toString(), opacity->value());
}

void ProductionMorph::requestLook(const QString &target, const QString &slot, int duration, const QString &easing)
{
	if (!dock_)
		return;
	if (!ready_ || dialog_ || blocked_() || obs_frontend_preview_program_mode_active()) {
		emit dock_->morphStatusChanged(target, "Morph unavailable while another operation owns the controls");
		return;
	}
	if (slot != "a" && slot != "b")
		return;
	const auto available = choices(dock_);
	const auto chosen = std::find_if(available.begin(), available.end(),
					 [&](const auto &entry) { return entry.id == target; });
	if (chosen == available.end()) {
		emit dock_->morphStatusChanged(target, "Linked control unavailable");
		return;
	}
	// Do not interrupt a running transition with another widget click.
	if (!lanes_.isEmpty()) {
		emit dock_->morphStatusChanged(target, "Morph already running; stop from Tools to cancel");
		return;
	}
	start(*chosen, collection(), slot, 50, duration, easing, {}, 100);
}

void ProductionMorph::start(const Choice &chosen, const QString &scope, const QString &mode, int position,
			    int duration, const QString &easing, const QString &browser, int opacity)
{
	if (!ready_ || !dock_ || blocked_() || obs_frontend_preview_program_mode_active() ||
	    scope.isEmpty() || scope != collection() || !lanes_.isEmpty() || duration < 250 || duration > 30000 ||
	    (easing != "linear" && easing != "ease-in" && easing != "ease-out" && easing != "ease-in-out"))
		return;
	target_ = chosen.id;
	const auto fresh = choices(dock_);
	if (std::none_of(fresh.begin(), fresh.end(),
			 [&](const auto &entry) { return entry.id == chosen.id && entry.record == chosen.record; })) {
		stop("Linked control changed");
		return;
	}
	const auto macro = decode(chosen.record);
	if (!macro) {
		stop("Invalid control");
		return;
	}
	const auto spec = MacroParameter::describe(macro->binding);
	if (!spec || spec->steps() <= 0) {
		stop("Primary unavailable");
		return;
	}
	auto values = MacroParameter::linkedValues(
		macro->binding, spec->valueAt(int(std::round(spec->steps() * position / 100.0))),
		macro->links);
	if (!values) {
		stop("Linked target unavailable");
		return;
	}
	std::optional<ProductionSnapshot::Look> saved;
	if (mode != "position") {
		const auto shape = ProductionSnapshot::captureShape(*macro);
		char *raw = obs_module_config_path("production-morph-snapshots");
		const auto directory = QString::fromUtf8(raw ? raw : "");
		bfree(raw);
		saved = ProductionSnapshot::read(ProductionSnapshot::path(directory, scope, chosen.id, mode));
		if (!shape || !saved || !ProductionSnapshot::matches(*saved, *shape)) {
			stop("Saved look unavailable");
			return;
		}
		values = shape->values;
		for (qsizetype i = 0; i < values->size(); ++i)
			(*values)[i].value = saved->values[i];
	}
	QList<Lane> prepared;
	for (const auto &entry : *values) {
		const auto live = MacroParameter::describe(entry.binding);
		const auto actual = MacroParameter::read(entry.binding);
		if (!live || !actual || !std::isfinite(*actual) || *actual < live->min - 1e-6 ||
		    *actual > live->max + 1e-6) {
			stop("Cannot capture current values");
			return;
		}
		prepared.append({{{entry.binding, *actual}, entry.value.toDouble(), easing},
				 *live,
				 *actual});
	}
	browserUuid_ = saved ? saved->browser : browser;
	browserIdentity_.clear();
	if (!browserUuid_.isEmpty()) {
		OBSSourceAutoRelease source(obs_get_source_by_uuid(browserUuid_.toUtf8().constData()));
		browserIdentity_ = browserIdentity(source);
		if (browserIdentity_.isEmpty() || (saved && ProductionSnapshot::hash(browserIdentity_.toUtf8()) != saved->browserHash)) {
			stop("Browser source unavailable");
			return;
		}
	}
	browserOpacity_ = saved ? saved->opacity : opacity;
	lanes_ = std::move(prepared);
	record_ = chosen.record;
	target_ = chosen.id;
	scope_ = scope;
	duration_ = duration;
	position_ = position;
	easing_ = easing;
	++generation_;
	status_ = "Running";
	if (menu_)
		menu_->setText("Timeline Production Morph (stop)");
	if (dock_)
		emit dock_->morphStatusChanged(target_, status_);
	if (++nextSession == 0)
		++nextSession;
	session_ = nextSession;
	lastProgress_ = 0;
	clock_.start();
	publish(0, synapse::MorphRunning);
	timer_.start();
}
void ProductionMorph::tick()
{
	if (lanes_.isEmpty() || applying_)
		return;
	if (!ready_ || !dock_ || blocked_() || scope_ != collection() || obs_frontend_preview_program_mode_active() ||
	    !browserValid()) {
		stop("Playback, collection or control ownership changed");
		return;
	}
	const auto available = choices(dock_);
	if (std::none_of(available.begin(), available.end(),
			 [&](const auto &entry) { return entry.id == target_ && entry.record == record_; })) {
		stop("Linked control changed");
		return;
	}
	// Preflight every lane before any write, and reject manual or external
	// changes rather than fighting the operator. Exact schema must still match.
	for (const auto &lane : lanes_) {
		const auto spec = MacroParameter::describe(lane.ramp.start.binding);
		const auto actual = MacroParameter::read(lane.ramp.start.binding);
		if (!spec || !(*spec == lane.spec) || !actual || std::abs(*actual - lane.last) > 1e-6) {
			stop("Target changed externally or disappeared");
			return;
		}
	}
	const auto revision = generation_;
	const double progress = std::min(1.0, double(clock_.elapsed()) / duration_);
	// Copy because synchronous provider callbacks may stop the morph.
	const auto snapshot = lanes_;
	applying_ = true;
	for (const auto &lane : snapshot) {
		if (generation_ != revision)
			break;
		if (!MacroParameter::write(lane.ramp.start.binding, MacroParameter::rampValue(lane.ramp, progress),
					   true)) {
			stop("Destination refused a write");
			break;
		}
	}
	applying_ = false;
	if (generation_ != revision)
		return;
	for (auto &lane : lanes_) {
		const auto actual = MacroParameter::read(lane.ramp.start.binding);
		const auto expected =
			lane.spec.valueAt(lane.spec.indexOf(MacroParameter::rampValue(lane.ramp, progress)));
		if (!actual || !std::isfinite(*actual) ||
		    std::abs(*actual - expected) > std::max(1e-6, lane.spec.step * .5)) {
			stop("Destination readback refused");
			return;
		}
		lane.last = *actual;
	}
	publish(progress, progress >= 1.0 ? synapse::MorphCompleted : synapse::MorphRunning);
	if (progress >= 1.0)
		stop("Completed");
}
void ProductionMorph::frontend(obs_frontend_event event, void *ptr)
{
	auto &self = *static_cast<ProductionMorph *>(ptr);
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		self.ready_ = true;
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		self.exited_ = true;
		[[fallthrough]];
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		self.ready_ = false;
		[[fallthrough]];
	case OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED:
		self.stop("Collection or studio mode changed");
		if (self.dialog_)
			self.dialog_->reject();
		break;
	default:
		break;
	}
}
