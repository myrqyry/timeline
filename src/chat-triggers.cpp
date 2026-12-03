#include "chat-triggers.h"
#include "macro-parameter.h"
#include "scene-item-target.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QRegularExpression>
#include <QThread>
#include <util/bmem.h>
#include <cstring>

namespace {
constexpr auto storageKey = "timeline_chat_trigger_v1";
constexpr auto eventName = "chatterino7_chat_event_v1";
QString collection()
{
	char *raw = obs_frontend_get_current_scene_collection();
	const QString result = raw ? QString::fromUtf8(raw) : QString();
	bfree(raw);
	return result;
}
bool guiThread()
{
	return QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread();
}
} // namespace
ChatTriggers::ChatTriggers(Run run) : run_(std::move(run))
{
	clock_.start();
	menu_ = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("Timeline Chat Trigger"));
	if (menu_) {
		menu_->setObjectName("timeline-chat-triggers");
		connect(menu_, &QAction::triggered, this, [this] { open(); });
	}
	obs_frontend_add_save_callback(save, this);
	obs_frontend_add_event_callback(frontend, this);
	signal_handler_connect_global(obs_get_signal_handler(), signal, this);
}
ChatTriggers::~ChatTriggers()
{
	signal_handler_disconnect_global(obs_get_signal_handler(), signal, this);
	obs_frontend_remove_event_callback(frontend, this);
	obs_frontend_remove_save_callback(save, this);
	if (dialog_)
		dialog_->reject();
	if (menu_)
		delete menu_.data();
}
bool ChatTriggers::validRule(const QJsonObject &rule)
{
	static const QRegularExpression channel("^[a-z0-9_-]{1,100}$");
	static const QRegularExpression user("^[A-Za-z0-9_-]{1,128}$");
	static const QRegularExpression command("^![A-Za-z0-9_-]{1,63}$");
	const auto platform = rule["platform"].toString();
	const auto target = rule["target"].toString();
	return rule["version"] == 1 && rule["enabled"].isBool() && (platform == "twitch" || platform == "kick") &&
	       channel.match(rule["channel"].toString()).hasMatch() && user.match(rule["user"].toString()).hasMatch() &&
	       command.match(rule["command"].toString()).hasMatch() && SceneItemTarget::isExplicit(target) &&
	       target.size() <= 256 && !target.contains(QChar::Null) && rule["visible"].isBool();
}
void ChatTriggers::invalidate()
{
	++generation_;
	seen_.clear();
	seenOrder_.clear();
	lastDispatch_ = -1000;
}
void ChatTriggers::open()
{
	if (!ready_)
		return;
	if (dialog_) {
		dialog_->raise();
		return;
	}
	// An event already queued before editing must not run after the dialog closes.
	++generation_;
	const auto generation = generation_;
	QDialog dialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
	dialog_ = &dialog;
	dialog.setWindowTitle("Timeline Chat Trigger");
	auto *form = new QFormLayout(&dialog);
	auto *enabled = new QCheckBox("Enable this command");
	enabled->setObjectName("chat-trigger-enabled");
	enabled->setChecked(rule_["enabled"].toBool());
	form->addRow(enabled);
	auto *hint = new QLabel(
		"Requires Chatterino12 native OBS event sharing for this channel. Only the specified provider user ID can run the exact command. Actions are suspended in Studio Mode and while editing.");
	hint->setWordWrap(true);
	form->addRow(hint);
	auto *platform = new QComboBox;
	platform->addItem("Twitch", "twitch");
	platform->addItem("Kick", "kick");
	platform->setCurrentIndex(qMax(0, platform->findData(rule_["platform"].toString())));
	form->addRow("Platform", platform);
	auto line = [&](const char *name, const char *key, int max) {
		auto *edit = new QLineEdit(rule_[key].toString());
		edit->setObjectName(name);
		edit->setMaxLength(max);
		return edit;
	};
	auto *channel = line("chat-trigger-channel", "channel", 100);
	auto *user = line("chat-trigger-user", "user", 128);
	auto *command = line("chat-trigger-command", "command", 64);
	form->addRow("Channel", channel);
	form->addRow("Authorized provider user ID", user);
	form->addRow("Exact command", command);
	auto *target = new QComboBox;
	target->setObjectName("chat-trigger-target");
	target->addItem("Select a scene item", QString());
	for (const auto &entry : MacroParameter::targets())
		if (SceneItemTarget::isExplicit(entry.sourceUuid))
			target->addItem(entry.label, entry.sourceUuid);
	const auto savedTarget = rule_["target"].toString();
	if (!savedTarget.isEmpty() && target->findData(savedTarget) < 0)
		target->addItem("Unavailable saved target", savedTarget);
	target->setCurrentIndex(qMax(0, target->findData(savedTarget)));
	form->addRow("Scene item", target);
	auto *visible = new QComboBox;
	visible->addItem("Hide", false);
	visible->addItem("Show", true);
	visible->setCurrentIndex(rule_["visible"].toBool() ? 1 : 0);
	form->addRow("Action", visible);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
	form->addRow(buttons);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
		QJsonObject next{{"version", 1},
				 {"enabled", enabled->isChecked()},
				 {"platform", platform->currentData().toString()},
				 {"channel", channel->text().trimmed().toLower()},
				 {"user", user->text().trimmed()},
				 {"command", command->text()},
				 {"target", target->currentData().toString()},
				 {"visible", visible->currentData().toBool()}};
		if (enabled->isChecked() && (!validRule(next) || !SceneItemTarget::exists(next["target"].toString()))) {
			QMessageBox::warning(
				&dialog, "Invalid trigger",
				"Enter a valid channel, provider user ID, exact !command and available scene item.");
			return;
		}
		if (!ready_ || generation != generation_) {
			dialog.reject();
			return;
		}
		rule_ = validRule(next) ? next : QJsonObject{};
		invalidSaved_.clear();
		invalidate();
		obs_frontend_save();
		dialog.accept();
	});
	dialog.resize(520, 280);
	dialog.exec();
	dialog_.clear();
}
void ChatTriggers::signal(void *ptr, const char *name, calldata_t *data)
{
	// Current Chatterino12 publishes on the GUI thread. Refuse other threads;
	// never read configuration or queue work on a foreign render/audio thread.
	if (std::strcmp(name, eventName) == 0 && guiThread())
		static_cast<ChatTriggers *>(ptr)->receive(data);
}
void ChatTriggers::receive(calldata_t *data)
{
	if (!ready_ || dialog_ || !rule_["enabled"].toBool() || obs_frontend_preview_program_mode_active())
		return;
	const char *raw = nullptr;
	if (!calldata_get_string(data, "json", &raw) || !raw)
		return;
	size_t length = 0;
	while (length <= 65536 && raw[length])
		++length;
	if (!length || length > 65536)
		return;
	const auto event = QJsonDocument::fromJson(QByteArray(raw, int(length))).object();
	const auto message = event["message"].toObject();
	const auto user = message["user"].toObject();
	const auto platform = rule_["platform"].toString();
	const auto channel = rule_["channel"].toString();
	const auto id = event["id"].toString();
	const auto timestamp = event["timestamp"];
	const double age = double(QDateTime::currentMSecsSinceEpoch()) - timestamp.toDouble();
	if (event["type"] != "message" || event["origin"] != "live" || event["platform"] != platform ||
	    event["channelName"] != channel || message["platform"] != platform || message["channelName"] != channel ||
	    user["platform"] != platform || user["id"] != rule_["user"] ||
	    event["user"].toObject()["id"] != user["id"] || message["text"] != rule_["command"] || id.isEmpty() ||
	    id.size() > 256 || message["id"] != id || !timestamp.isDouble() || age < -5000 || age > 30000 ||
	    seen_.contains(id))
		return;
	// Bound remembered IDs and pending dispatch. Never substitute chat text for
	// an executable action, target or parameter. No retries or chat replies.
	if (seenOrder_.size() >= 512)
		seen_.remove(seenOrder_.dequeue());
	seen_.insert(id);
	seenOrder_.enqueue(id);
	if (pending_ || clock_.elapsed() - lastDispatch_ < 1000)
		return;
	const auto current = collection();
	if (current.isEmpty())
		return;
	const auto generation = generation_;
	const QJsonObject request{{"action", "scene-item.visibility.set"},
				  {"collection", current},
				  {"target", rule_["target"]},
				  {"value", rule_["visible"]}};
	pending_ = true;
	QMetaObject::invokeMethod(
		this,
		[this, generation, request] {
			pending_ = false;
			if (!ready_ || generation != generation_ || dialog_ ||
			    obs_frontend_preview_program_mode_active())
				return;
			lastDispatch_ = clock_.elapsed();
			const bool ok = run_(request);
			blog(ok ? LOG_INFO : LOG_WARNING, "[Timeline] Chat trigger %s", ok ? "applied" : "refused");
		},
		Qt::QueuedConnection);
}
void ChatTriggers::save(obs_data_t *data, bool saving, void *ptr)
{
	auto &self = *static_cast<ChatTriggers *>(ptr);
	if (saving) {
		const auto bytes = self.invalidSaved_.isEmpty()
					   ? QJsonDocument(self.rule_).toJson(QJsonDocument::Compact)
					   : self.invalidSaved_;
		obs_data_set_string(data, storageKey, bytes.constData());
		return;
	}
	self.invalidate();
	self.rule_ = {};
	self.invalidSaved_.clear();
	const char *raw = obs_data_get_string(data, storageKey);
	if (!raw || !*raw)
		return;
	const QByteArray bytes(raw);
	if (bytes.size() <= 4096) {
		const auto obj = QJsonDocument::fromJson(bytes).object();
		if (validRule(obj)) {
			self.rule_ = obj;
			return;
		}
	}
	self.invalidSaved_ = bytes;
}
void ChatTriggers::frontend(enum obs_frontend_event event, void *ptr)
{
	auto &self = *static_cast<ChatTriggers *>(ptr);
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		self.loaded_ = self.ready_ = true;
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		self.ready_ = self.loaded_;
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		self.loaded_ = false;
		[[fallthrough]];
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		self.ready_ = false;
		self.invalidate();
		if (self.dialog_)
			self.dialog_->reject();
		break;
	default:
		break;
	}
}
