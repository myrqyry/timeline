#include "crowd-conductor.h"
#include "shared-synapse/audience_scope_v1.hpp"
#include <obs-module.h>
#include <mutex>
#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QThread>
#include <util/bmem.h>
#include <cmath>
#include <cstring>

namespace {
std::mutex audienceMutex;
synapse::AudienceEnvelopeV1 audienceSnapshot{};
QByteArray audienceScope;
uint64_t audienceSession = 0; // GUI thread only.
void invalidateAudience()
{
	std::lock_guard<std::mutex> lock(audienceMutex);
	audienceSnapshot = {};
	audienceScope.clear();
}
void publishAudience(double level, int participants, const QString &scope)
{
	synapse::AudienceEnvelopeV1 frame{};
	frame.timestamp_ns = os_gettime_ns();
	frame.session = audienceSession;
	frame.level = float(level);
	frame.participants = uint32_t(participants);
	std::lock_guard<std::mutex> lock(audienceMutex);
	audienceSnapshot = frame;
	audienceScope = scope.toUtf8();
}
bool guiThread()
{
	return QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread();
}
QString collection()
{
	char *raw = obs_frontend_get_current_scene_collection();
	const QString value = QString::fromUtf8(raw ? raw : "");
	bfree(raw);
	return value;
}
struct Choice {
	QString label, id;
	QJsonObject record;
};
QList<Choice> choices(MacroStripDock *dock)
{
	QList<Choice> result;
	if (!dock)
		return result;
	const auto root = dock->toJson();
	auto append = [&](const QJsonObject &strip) {
		const auto name = strip["name"].toString("Macro Strip");
		for (const auto value : strip["buttons"].toArray()) {
			const auto record = value.toObject();
			const auto kind = record["control"].toString();
			if ((kind == "linked-knob" || kind == "linked-slider") && !record["id"].toString().isEmpty())
				result.append(
					{name + " / " + record["label"].toString(), record["id"].toString(), record});
		}
	};
	if (root["version"].toInt() == 2) {
		for (const auto value : root["strips"].toArray())
			append(value.toObject());
		for (const auto value : root["individualStrips"].toArray())
			append(value.toObject());
	} else
		append(root);
	// IDs duplicated across strips must never resolve to an arbitrary control.
	QHash<QString, int> counts;
	for (const auto &entry : result)
		++counts[entry.id];
	result.erase(std::remove_if(result.begin(), result.end(),
				    [&](const auto &entry) { return counts.value(entry.id) != 1; }),
		     result.end());
	return result;
}
std::optional<MacroButton> decode(const QJsonObject &record)
{
	MacroButtonModel model;
	if (!MacroSerialization::fromJsonDocument(QJsonDocument(QJsonObject{{"buttons", QJsonArray{record}}}), model) ||
	    model.count() != 1)
		return std::nullopt;
	return model.buttons().first();
}
bool sameValue(const MacroParameter::DefinedValue &entry)
{
	const auto now = MacroParameter::read(entry.binding);
	return now && std::abs(*now - entry.value.toDouble()) < 1e-6;
}
} // namespace
MODULE_EXPORT bool timeline_audience_envelope_v1(synapse::AudienceEnvelopeV1 *out, uint32_t size)
{
	if (!out || size != sizeof(*out))
		return false;
	*out = {};
	std::unique_lock<std::mutex> lock(audienceMutex, std::try_to_lock);
	if (!lock || !synapse::valid_audience_v1(audienceSnapshot, os_gettime_ns()))
		return false;
	*out = audienceSnapshot;
	return true;
}
MODULE_EXPORT bool timeline_audience_scope_v1(const char *scope, uint32_t length, synapse::AudienceEnvelopeV1 *out,
					      uint32_t size)
{
	if (!out || size != sizeof(*out))
		return false;
	*out = {};
	if (!scope || length < 6 || length > 107)
		return false;
	std::unique_lock<std::mutex> lock(audienceMutex, std::try_to_lock);
	if (!lock || audienceScope.size() != length || memcmp(audienceScope.constData(), scope, length) != 0 ||
	    !synapse::valid_audience_v1(audienceSnapshot, os_gettime_ns()))
		return false;
	*out = audienceSnapshot;
	return true;
}
CrowdConductor::CrowdConductor(MacroStripDock *dock) : dock_(dock)
{
	clock_.start();
	timer_.setInterval(200);
	connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
	menu_ = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("Timeline Crowd Conductor"));
	if (menu_) {
		menu_->setObjectName("timeline-crowd-conductor");
		connect(menu_, &QAction::triggered, this, [this] { open(); });
	}
	connect(dock, &MacroStripDock::parameterCommitted, this, [this](const MacroParameterBinding &, double) {
		if (activity_ && !applying_)
			stop("Manual Macro Strip adjustment");
	});
	obs_frontend_add_event_callback(frontend, this);
	signal_handler_connect_global(obs_get_signal_handler(), signal, this);
}
CrowdConductor::~CrowdConductor()
{
	stop("Unloaded");
	signal_handler_disconnect_global(obs_get_signal_handler(), signal, this);
	if (!exited_)
		obs_frontend_remove_event_callback(frontend, this);
	if (dialog_)
		dialog_->reject();
	if (menu_)
		delete menu_.data();
}
void CrowdConductor::stop(const QString &reason)
{
	invalidateAudience();
	timer_.stop();
	activity_.reset();
	last_.clear();
	started_ = false;
	status_ = reason;
	if (menu_)
		menu_->setText("Timeline Crowd Conductor");
}
void CrowdConductor::open()
{
	if (!ready_ || dialog_)
		return;
	const auto prior = status_;
	stop("Disarmed while editing");
	QDialog dialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
	dialog_ = &dialog;
	dialog.setWindowTitle("Crowd Conductor");
	auto *form = new QFormLayout(&dialog);
	auto *info = new QLabel(
		"Previous state: " + prior +
		"\nDistinct live emote participants drive one linked control. Two viewers start the response; silence returns toward the configured low value. Manual changes or unavailable targets disarm. No settings are written just by arming.");
	info->setWordWrap(true);
	form->addRow(info);
	auto *platform = new QComboBox;
	platform->setObjectName("crowd-platform");
	platform->addItem("Twitch", "twitch");
	platform->addItem("Kick", "kick");
	platform->setCurrentIndex(platform->findData(platform_));
	auto *channel = new QLineEdit(channel_);
	channel->setObjectName("crowd-channel");
	channel->setMaxLength(100);
	auto *target = new QComboBox;
	target->setObjectName("crowd-target");
	const auto available = choices(dock_);
	for (const auto &entry : available)
		target->addItem(entry.label, entry.id);
	if (target->findData(target_) >= 0)
		target->setCurrentIndex(target->findData(target_));
	auto spin = [&](const char *id, int min, int max, int value) {
		auto *s = new QSpinBox;
		s->setObjectName(id);
		s->setRange(min, max);
		s->setValue(value);
		return s;
	};
	auto *full = spin("crowd-full", 2, 20, full_);
	auto *low = spin("crowd-low", 0, 100, low_);
	auto *high = spin("crowd-high", 0, 100, high_);
	low->setSuffix("%");
	high->setSuffix("%");
	form->addRow("Platform", platform);
	form->addRow("Channel", channel);
	form->addRow("Linked control", target);
	form->addRow("Viewers for full response", full);
	form->addRow("Low primary position", low);
	form->addRow("High primary position", high);
	auto *hint = new QLabel(
		"Session only. Requires Chatterino native events for the selected shared channel. Opening this dialog disarms the current conductor; closing leaves the last applied settings.");
	hint->setWordWrap(true);
	form->addRow(hint);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Arm");
	buttons->button(QDialogButtonBox::Cancel)->setText("Disarm");
	form->addRow(buttons);
	auto validate = [&] {
		static const QRegularExpression valid("^[a-z0-9_-]{1,100}$");
		buttons->button(QDialogButtonBox::Ok)
			->setEnabled(target->currentIndex() >= 0 &&
				     valid.match(channel->text().trimmed().toLower()).hasMatch() &&
				     low->value() != high->value() && !obs_frontend_preview_program_mode_active());
	};
	connect(channel, &QLineEdit::textChanged, &dialog, validate);
	connect(low, qOverload<int>(&QSpinBox::valueChanged), &dialog, validate);
	connect(high, qOverload<int>(&QSpinBox::valueChanged), &dialog, validate);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	validate();
	dialog.resize(460, dialog.sizeHint().height());
	const auto originalScope = collection();
	const bool accepted = dialog.exec() == QDialog::Accepted;
	dialog_.clear();
	if (!accepted || !ready_ || originalScope != collection() || obs_frontend_preview_program_mode_active() ||
	    target->currentIndex() < 0)
		return;
	const auto chosen = available.at(target->currentIndex());
	const auto fresh = choices(dock_);
	if (std::none_of(fresh.begin(), fresh.end(),
			 [&](const auto &entry) { return entry.id == chosen.id && entry.record == chosen.record; })) {
		stop("Control changed during editing");
		return;
	}
	const auto macro = decode(chosen.record);
	if (!macro) {
		stop("Invalid control");
		return;
	}
	const auto current = MacroParameter::read(macro->binding);
	if (!current || !MacroParameter::linkedValues(macro->binding, *current, macro->links)) {
		stop("Unavailable target");
		return;
	}
	last_ = {{macro->binding, *current}};
	for (const auto &link : macro->links) {
		const auto value = MacroParameter::read(link.binding);
		if (!value) {
			stop("Unavailable follower");
			return;
		}
		last_.append({link.binding, *value});
	}
	platform_ = platform->currentData().toString();
	channel_ = channel->text().trimmed().toLower();
	target_ = chosen.id;
	full_ = full->value();
	low_ = low->value();
	high_ = high->value();
	record_ = chosen.record;
	macro_ = *macro;
	scope_ = originalScope;
	activity_ = std::make_unique<CrowdActivity>(platform_, channel_);
	envelope_ = 0;
	started_ = false;
	status_ = "Armed";
	if (++audienceSession == 0)
		++audienceSession;
	publishAudience(0, 0, platform_ + ":" + channel_);
	menu_->setText("Timeline Crowd Conductor (armed)");
	timer_.start();
}
void CrowdConductor::signal(void *ptr, const char *name, calldata_t *data)
{
	if (guiThread() && std::strcmp(name, "chatterino7_chat_event_v1") == 0)
		static_cast<CrowdConductor *>(ptr)->receive(data);
}
void CrowdConductor::receive(calldata_t *data)
{
	if (!activity_ || !ready_ || applying_ || obs_frontend_preview_program_mode_active())
		return;
	const char *raw = nullptr;
	if (!calldata_get_string(data, "json", &raw) || !raw)
		return;
	size_t length = 0;
	while (length <= 65536 && raw[length])
		++length;
	if (!length || length > 65536)
		return;
	activity_->observe(QJsonDocument::fromJson(QByteArray(raw, int(length))).object(),
			   QDateTime::currentMSecsSinceEpoch(), clock_.elapsed());
}
void CrowdConductor::tick()
{
	if (!activity_ || applying_)
		return;
	if (!ready_ || !dock_ || scope_ != collection() || obs_frontend_preview_program_mode_active()) {
		stop("Collection or studio mode changed");
		return;
	}
	const auto available = choices(dock_);
	if (std::none_of(available.begin(), available.end(),
			 [&](const auto &entry) { return entry.id == target_ && entry.record == record_; })) {
		stop("Control changed or disappeared");
		return;
	}
	for (const auto &entry : last_)
		if (!sameValue(entry)) {
			stop("Parameter changed externally or disappeared");
			return;
		}
	const int participants = activity_->count(clock_.elapsed());
	const double target = CrowdActivity::level(participants, full_);
	if (!started_ && target == 0) {
		publishAudience(0, participants, platform_ + ":" + channel_);
		return;
	}
	started_ = true;
	envelope_ = CrowdActivity::smooth(envelope_, target);
	if (std::abs(envelope_ - target) < .005)
		envelope_ = target;
	const auto spec = MacroParameter::describe(macro_.binding);
	if (!spec || spec->steps() <= 0) {
		stop("Primary unavailable");
		return;
	}
	const int index = int(std::round(spec->steps() * (low_ + (high_ - low_) * envelope_) / 100.0));
	const auto values = MacroParameter::linkedValues(macro_.binding, spec->valueAt(index), macro_.links);
	if (!values) {
		stop("Linked target unavailable");
		return;
	}
	if (std::all_of(values->begin(), values->end(), sameValue)) {
		publishAudience(envelope_, participants, platform_ + ":" + channel_);
		return;
	}
	applying_ = true;
	for (const auto &entry : *values) {
		if (!MacroParameter::write(entry.binding, entry.value.toDouble(), true)) {
			applying_ = false;
			stop("Dispatch refused");
			return;
		}
		// Synchronous provider callbacks can invalidate this session.
		if (!activity_) {
			applying_ = false;
			return;
		}
	}
	applying_ = false;
	// Store the actual readback (for example a logarithmic mixer fader
	// can quantize differently from its requested percent).
	last_.clear();
	for (const auto &entry : *values) {
		const auto actual = MacroParameter::read(entry.binding);
		if (!actual) {
			stop("Readback unavailable");
			return;
		}
		last_.append({entry.binding, *actual});
	}
	publishAudience(envelope_, participants, platform_ + ":" + channel_);
}
void CrowdConductor::frontend(obs_frontend_event event, void *ptr)
{
	auto &self = *static_cast<CrowdConductor *>(ptr);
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
