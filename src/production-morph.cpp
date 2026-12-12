#include "production-morph.h"
#include "production-snapshot.h"
#include "morph-action-spec.h"
#include <QScopedValueRollback>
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
		if (dock_->linkedControlRecord(chosen.id) != chosen.record)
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

QList<Choice> ProductionMorph::recallChoices() const
{
	return choices(dock_);
}

bool ProductionMorph::recall(const QJsonObject &request, bool checkOnly)
{
	if (!MorphActionSpec::valid(request) || !dock_ || !ready_ || dialog_ || starting_ || applying_ || blocked_() ||
	    obs_frontend_preview_program_mode_active() || request["collection"].toString() != collection())
		return false;
	const auto id = request["target"].toString().mid(9);
	const auto record = dock_->linkedControlRecord(id);
	if (record.isEmpty())
		return false;
	return start({{}, id, record}, request["collection"].toString(), request["look"].toString(), 50,
		     request["durationMs"].toInt(), request["easing"].toString(), {}, 100, checkOnly);
}

void ProductionMorph::requestLook(const QString &target, const QString &slot, int duration, const QString &easing)
{
	if (!recall({{"target", "morph:v1:" + target},
		     {"collection", collection()},
		     {"look", slot},
		     {"durationMs", duration},
		     {"easing", easing}}) &&
	    dock_)
		emit dock_->morphStatusChanged(target, "Morph unavailable or busy");
}

bool ProductionMorph::start(const Choice &chosen, const QString &scope, const QString &mode, int position, int duration,
			    const QString &easing, const QString &browser, int opacity, bool checkOnly)
{
	if (starting_ || applying_ || !ready_ || !dock_ || blocked_() || obs_frontend_preview_program_mode_active() ||
	    scope.isEmpty() || scope != collection() || duration < 250 || duration > 30000 ||
	    (easing != "linear" && easing != "ease-in" && easing != "ease-out" && easing != "ease-in-out"))
		return false;
	QScopedValueRollback<bool> starting(starting_, true);
	const auto revision = generation_;
	const auto previous = lanes_;
	const bool retargeting = !previous.isEmpty();
	// Only the current exact linked instrument may supersede its native
	// morph. Browser consumers do not yet expose actual opacity readback.
	if (retargeting &&
	    (chosen.id != target_ || scope != scope_ || chosen.record != record_ || !browserUuid_.isEmpty()))
		return false;
	auto refuse = [&](const QString &reason) {
		// A refused request must not cancel or replace a healthy running morph.
		if (!retargeting && !checkOnly && generation_ == revision) {
			target_ = chosen.id;
			stop(reason);
		}
		return false;
	};
	if (dock_->linkedControlRecord(chosen.id) != chosen.record) {
		return refuse("Linked control changed");
	}
	const auto macro = decode(chosen.record);
	if (!macro) {
		return refuse("Invalid control");
	}
	const auto spec = MacroParameter::describe(macro->binding);
	if (!spec || spec->steps() <= 0) {
		return refuse("Primary unavailable");
	}
	auto values = MacroParameter::linkedValues(
		macro->binding, spec->valueAt(int(std::round(spec->steps() * position / 100.0))), macro->links);
	if (!values) {
		return refuse("Linked target unavailable");
	}
	std::optional<ProductionSnapshot::Look> saved;
	if (mode != "position") {
		const auto shape = ProductionSnapshot::captureShape(*macro);
		char *raw = obs_module_config_path("production-morph-snapshots");
		const auto directory = QString::fromUtf8(raw ? raw : "");
		bfree(raw);
		saved = ProductionSnapshot::read(ProductionSnapshot::path(directory, scope, chosen.id, mode));
		if (!shape || !saved || !ProductionSnapshot::matches(*saved, *shape)) {
			return refuse("Saved look unavailable");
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
			return refuse("Cannot capture current values");
		}
		prepared.append({{{entry.binding, *actual}, entry.value.toDouble(), easing}, *live, *actual});
	}
	const auto browserUuid = saved ? saved->browser : browser;
	if (retargeting) {
		if (!browserUuid.isEmpty() || prepared.size() != previous.size())
			return false;
		for (qsizetype i = 0; i < prepared.size(); ++i) {
			const auto &old = previous.at(i);
			const auto &next = prepared.at(i);
			if (MacroParameter::bindingIdentity(old.ramp.start.binding) !=
				    MacroParameter::bindingIdentity(next.ramp.start.binding) ||
			    !(old.spec == next.spec) || std::abs(old.last - next.last) > 1e-6)
				return false; // Preserve external/manual ownership checks.
		}
	}
	QString identity;
	if (!browserUuid.isEmpty()) {
		OBSSourceAutoRelease source(obs_get_source_by_uuid(browserUuid.toUtf8().constData()));
		identity = browserIdentity(source);
		if (identity.isEmpty() ||
		    (saved && ProductionSnapshot::hash(identity.toUtf8()) != saved->browserHash)) {
			return refuse("Browser source unavailable");
		}
	}
	if (generation_ != revision || !ready_ || !dock_ || blocked_() || scope != collection() ||
	    obs_frontend_preview_program_mode_active() || dock_->linkedControlRecord(chosen.id) != chosen.record ||
	    prepared.isEmpty())
		return false;
	if (checkOnly || (retargeting && mode != "position" && mode == mode_))
		return true;
	if (retargeting) {
		// Supersede without emitting an aborted frame. The next running
		// session begins exactly at the last verified live values.
		timer_.stop();
	}
	browserUuid_ = browserUuid;
	browserIdentity_ = identity;
	browserOpacity_ = saved ? saved->opacity : opacity;
	lanes_ = std::move(prepared);
	record_ = chosen.record;
	target_ = chosen.id;
	mode_ = mode;
	scope_ = scope;
	duration_ = duration;
	position_ = position;
	easing_ = easing;
	++generation_;
	status_ = "Running";
	if (menu_)
		menu_->setText("Timeline Production Morph (stop)");
	if (++nextSession == 0)
		++nextSession;
	session_ = nextSession;
	lastProgress_ = 0;
	clock_.start();
	const auto started = generation_;
	publish(0, synapse::MorphRunning);
	if (generation_ != started || lanes_.isEmpty())
		return false;
	if (dock_)
		emit dock_->morphStatusChanged(target_, status_);
	if (generation_ != started || lanes_.isEmpty())
		return false;
	timer_.start();
	return true;
}
void ProductionMorph::tick()
{
	if (lanes_.isEmpty() || applying_ || starting_)
		return;
	if (!ready_ || !dock_ || blocked_() || scope_ != collection() || obs_frontend_preview_program_mode_active() ||
	    !browserValid()) {
		stop("Playback, collection or control ownership changed");
		return;
	}
	if (dock_->linkedControlRecord(target_) != record_) {
		stop("Linked control changed");
		return;
	}
	// Preflight every lane before any write, and reject manual or external
	// changes rather than fighting the operator. Exact schema must still match.
	// Copy before provider calls: synchronous callbacks may stop the morph.
	const auto revision = generation_;
	const auto snapshot = lanes_;
	QList<MacroParameterBinding> bindings;
	bindings.reserve(snapshot.size());
	for (const auto &lane : snapshot)
		bindings.append(lane.ramp.start.binding);
	const auto specs = MacroParameter::describeMany(bindings);
	if (generation_ != revision)
		return;
	for (qsizetype i = 0; i < snapshot.size(); ++i) {
		const auto &lane = snapshot.at(i);
		const auto &spec = specs.at(i);
		const auto actual = MacroParameter::read(lane.ramp.start.binding);
		if (generation_ != revision)
			return;
		if (!spec || !(*spec == lane.spec) || !actual || std::abs(*actual - lane.last) > 1e-6) {
			stop("Target changed externally or disappeared");
			return;
		}
	}
	const double progress = std::min(1.0, double(clock_.elapsed()) / duration_);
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
	for (qsizetype i = 0; i < snapshot.size(); ++i) {
		const auto &lane = snapshot.at(i);
		const auto actual = MacroParameter::read(lane.ramp.start.binding);
		if (generation_ != revision)
			return;
		const auto expected =
			lane.spec.valueAt(lane.spec.indexOf(MacroParameter::rampValue(lane.ramp, progress)));
		if (!actual || !std::isfinite(*actual) ||
		    std::abs(*actual - expected) > std::max(1e-6, lane.spec.step * .5)) {
			stop("Destination readback refused");
			return;
		}
		lanes_[i].last = *actual;
	}
	publish(progress, progress >= 1.0 ? synapse::MorphCompleted : synapse::MorphRunning);
	if (generation_ == revision && progress >= 1.0)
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
