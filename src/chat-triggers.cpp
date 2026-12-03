#include "chat-triggers.h"
#include "headless-timeline.h"
#include <QFileDialog>
#include <QFileInfo>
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
#include <QPushButton>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QRegularExpression>
#include <QThread>
#include <util/bmem.h>
#include <cstring>
#include <limits>

namespace {
constexpr auto variablesKey = "timeline_automation_variables_v1";
constexpr auto storageKey = "timeline_chat_trigger_v1";
constexpr int maxRules = 32;
constexpr auto eventName = "chatterino7_chat_event_v1";
struct LifecycleEvent {
	obs_frontend_event event;
	const char *id;
	const char *label;
};
constexpr LifecycleEvent lifecycleEvents[] = {
	{OBS_FRONTEND_EVENT_STREAMING_STARTED, "streaming-started", "Streaming started"},
	{OBS_FRONTEND_EVENT_STREAMING_STOPPED, "streaming-stopped", "Streaming stopped"},
	{OBS_FRONTEND_EVENT_RECORDING_STARTED, "recording-started", "Recording started"},
	{OBS_FRONTEND_EVENT_RECORDING_STOPPED, "recording-stopped", "Recording stopped"},
	{OBS_FRONTEND_EVENT_REPLAY_BUFFER_STARTED, "replay-buffer-started", "Replay buffer started"},
	{OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPED, "replay-buffer-stopped", "Replay buffer stopped"},
};
bool validLifecycle(const QString &id)
{
	for (const auto &entry : lifecycleEvents)
		if (id == entry.id)
			return true;
	return false;
}
QString matchKey(const QJsonObject &rule)
{
	if (rule["trigger"] == "hotkey")
		return QString("hotkey:%1").arg(rule["slot"].toInt());
	if (rule["trigger"] == "timer")
		return "timer:" + rule["timerName"].toString();
	if (rule["trigger"] == "lifecycle")
		return "lifecycle:" + rule["event"].toString();
	if (rule["trigger"] == "reward")
		return "reward:" +
		       QString::fromUtf8(QJsonDocument(QJsonArray{rule["platform"], rule["channel"], rule["rewardId"]})
						 .toJson(QJsonDocument::Compact));
	return QString::fromUtf8(
		QJsonDocument(QJsonArray{rule["platform"], rule["channel"], rule["user"], rule["command"]})
			.toJson(QJsonDocument::Compact));
}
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
ChatTriggers::ChatTriggers(Run run)
	: run_(std::move(run)),
	  sequences_([this](const QString &scope) {
		  return ready_ && !dialog_ && !obs_frontend_preview_program_mode_active() && scope == collection();
	  })
{
	clock_.start();
	intervalTimer_.setSingleShot(true);
	intervalTimer_.setTimerType(Qt::PreciseTimer);
	connect(&intervalTimer_, &QTimer::timeout, this, &ChatTriggers::timerTick);
	for (size_t i = 0; i < hotkeys_.size(); ++i) {
		auto &slot = hotkeys_[i];
		slot.owner = this;
		slot.slot = int(i) + 1;
		const auto name = QString("Timeline.Automation.%1").arg(slot.slot).toUtf8();
		const auto label = QString("Timeline Automation: Slot %1").arg(slot.slot).toUtf8();
		slot.id = obs_hotkey_register_frontend(name.constData(), label.constData(), hotkey, &slot);
	}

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
	suspendInputs();
	for (auto &slot : hotkeys_)
		if (slot.id != OBS_INVALID_HOTKEY_ID)
			obs_hotkey_unregister(slot.id);
	sequences_.cancel();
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
	const auto version = rule["version"].toInt(-1);
	const bool local = rule["trigger"] == "hotkey";
	if (!rule["enabled"].isBool())
		return false;
	if (local) {
		if (version != 4 || !rule["slot"].isDouble() || rule["slot"].toInt(-1) < 1 ||
		    rule["slot"].toInt(-1) > 8)
			return false;
	} else if (rule["trigger"] == "timer") {
		const int seconds = rule["seconds"].toInt(-1);
		if (version != 5 || !AutomationVariables::validName(rule["timerName"].toString()) ||
		    !rule["seconds"].isDouble() || seconds < 2 || seconds > 86400)
			return false;
	} else if (rule["trigger"] == "reward") {
		if (version != 6 || (platform != "twitch" && platform != "kick") ||
		    !channel.match(rule["channel"].toString()).hasMatch() ||
		    !user.match(rule["rewardId"].toString()).hasMatch())
			return false;
	} else if (rule["trigger"] == "lifecycle") {
		if (version != 7 || !validLifecycle(rule["event"].toString()))
			return false;
	} else if (rule.contains("trigger") || version >= 4 || (platform != "twitch" && platform != "kick") ||
		   !channel.match(rule["channel"].toString()).hasMatch() ||
		   !user.match(rule["user"].toString()).hasMatch() ||
		   !command.match(rule["command"].toString()).hasMatch()) {
		return false;
	}
	if (rule.contains("condition") &&
	    ((version != 3 && version != 4 && version != 5 && version != 6 && version != 7) ||
	     !rule["condition"].isObject() || !AutomationVariables::validCondition(rule["condition"].toObject())))
		return false;
	if ((version == 3 || version == 4 || version == 5 || version == 6 || version == 7) && rule["kind"] == "counter")
		return AutomationVariables::validName(rule["name"].toString()) &&
		       (rule["operation"] == "set" || rule["operation"] == "add") &&
		       AutomationVariables::validNumber(rule["amount"]);
	if ((version == 2 || version == 3 || version == 4 || version == 5 || version == 6 || version == 7) &&
	    rule["kind"] == "timeline") {
		const auto path = rule["path"].toString();
		return path.size() <= 1024 && !path.contains(QChar::Null) && QFileInfo(path).isAbsolute() &&
		       (!rule.contains("busy") || rule["busy"] == "drop" || rule["busy"] == "fifo");
	}
	return (version == 1 || ((version == 3 || version == 4 || version == 5 || version == 6 || version == 7) &&
				 rule["kind"] == "visibility")) &&
	       SceneItemTarget::isExplicit(target) && target.size() <= 256 && !target.contains(QChar::Null) &&
	       rule["visible"].isBool();
}
void ChatTriggers::suspendInputs()
{
	hotkeyEpoch_.store((hotkeyEpoch_.load() + 1) | quint64(1));
	intervalTimer_.stop();
	timerDue_.clear();
}
void ChatTriggers::resumeInputs()
{
	if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active())
		return;
	hotkeyEpoch_.store((hotkeyEpoch_.load() + 1) & ~quint64(1));
	intervalTimer_.stop();
	timerDue_.clear();
	const auto now = clock_.elapsed();
	for (int i = 0; i < rules_.size(); ++i) {
		const auto rule = rules_.at(i).toObject();
		if (rule["enabled"].toBool() && rule["trigger"] == "timer")
			timerDue_.insert(i, now + qint64(rule["seconds"].toInt()) * 1000);
	}
	armTimer();
}
void ChatTriggers::armTimer()
{
	if (timerDue_.isEmpty())
		return;
	qint64 earliest = std::numeric_limits<qint64>::max();
	for (auto due : timerDue_)
		earliest = qMin(earliest, due);
	intervalTimer_.start(int(qMax(qint64(1), earliest - clock_.elapsed())));
}
void ChatTriggers::timerTick()
{
	if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active()) {
		intervalTimer_.stop();
		timerDue_.clear();
		return;
	}
	const auto now = clock_.elapsed();
	// At most one delivery per due rule. Never replay missed intervals.
	for (int i = 0; i < rules_.size(); ++i) {
		auto due = timerDue_.find(i);
		if (due == timerDue_.end() || due.value() > now)
			continue;
		const auto rule = rules_.at(i).toObject();
		due.value() = now + qint64(rule["seconds"].toInt()) * 1000;
		dispatch(i, rule);
	}
	armTimer();
}
void ChatTriggers::hotkey(void *ptr, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed)
		return;
	auto &slot = *static_cast<HotkeySlot *>(ptr);
	auto *self = slot.owner;
	const auto epoch = self->hotkeyEpoch_.load();
	if ((epoch & 1) || slot.pending.exchange(true))
		return;
	// The OBS callback can be on its hotkey thread; only atomics above.
	QMetaObject::invokeMethod(
		self,
		[self, &slot, epoch] {
			slot.pending.store(false);
			if (self->hotkeyEpoch_.load() != epoch || !self->ready_ || self->dialog_)
				return;
			for (int i = 0; i < self->rules_.size(); ++i) {
				const auto rule = self->rules_.at(i).toObject();
				if (rule["enabled"].toBool() && rule["trigger"] == "hotkey" &&
				    rule["slot"] == slot.slot) {
					self->dispatch(i, rule);
					break;
				}
			}
		},
		Qt::QueuedConnection);
}
void ChatTriggers::invalidate()
{
	suspendInputs();
	sequences_.cancel();
	++generation_;
	seen_.clear();
	seenOrder_.clear();
	lastDispatch_.clear();
	pending_.clear();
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
	suspendInputs();
	++generation_;
	sequences_.cancel();
	pending_.clear();
	const auto generation = generation_;
	QDialog dialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
	dialog_ = &dialog;
	dialog.setWindowTitle("Timeline Automation Triggers");
	auto *form = new QFormLayout(&dialog);
	QJsonArray drafts = rules_;
	if (drafts.isEmpty())
		drafts.append(QJsonObject{});
	int current = 0;
	auto *selector = new QComboBox;
	selector->setObjectName("chat-trigger-rules");
	auto *add = new QPushButton("Add");
	add->setObjectName("chat-trigger-add");
	auto *remove = new QPushButton("Remove");
	remove->setObjectName("chat-trigger-remove");
	auto *ruleRow = new QHBoxLayout;
	ruleRow->addWidget(selector, 1);
	ruleRow->addWidget(add);
	ruleRow->addWidget(remove);
	form->addRow("Rule", ruleRow);

	auto *enabled = new QCheckBox("Enable this trigger");
	enabled->setObjectName("chat-trigger-enabled");

	form->addRow(enabled);
	auto *hint = new QLabel(
		"Chat requires Chatterino12 native event sharing and an authorized user ID. For local hotkeys, assign the selected automation slot in OBS Settings > Hotkeys. Actions are suspended in Studio Mode and while editing.");
	hint->setWordWrap(true);
	form->addRow(hint);
	auto *trigger = new QComboBox;
	trigger->setObjectName("chat-trigger-source");
	trigger->addItem("Chat command", "chat");
	trigger->addItem("OBS hotkey", "hotkey");
	trigger->addItem("Interval timer", "timer");
	trigger->addItem("Channel reward redemption", "reward");
	trigger->addItem("OBS lifecycle event", "lifecycle");
	form->addRow("Trigger", trigger);
	auto *lifecycle = new QComboBox;
	lifecycle->setObjectName("chat-trigger-lifecycle-event");
	for (const auto &entry : lifecycleEvents)
		lifecycle->addItem(entry.label, entry.id);
	form->addRow("OBS event", lifecycle);
	auto *hotkeySlot = new QComboBox;
	hotkeySlot->setObjectName("chat-trigger-hotkey-slot");
	for (int i = 1; i <= int(hotkeys_.size()); ++i)
		hotkeySlot->addItem(QString("Automation slot %1").arg(i), i);
	form->addRow("Hotkey slot", hotkeySlot);

	auto *platform = new QComboBox;
	platform->setObjectName("chat-trigger-platform");
	platform->addItem("Twitch", "twitch");
	platform->addItem("Kick", "kick");

	form->addRow("Platform", platform);
	auto line = [&](const char *name, int max) {
		auto *edit = new QLineEdit;
		edit->setObjectName(name);
		edit->setMaxLength(max);
		return edit;
	};
	auto *channel = line("chat-trigger-channel", 100);
	auto *user = line("chat-trigger-user", 128);
	auto *command = line("chat-trigger-command", 64);
	form->addRow("Channel", channel);
	form->addRow("Authorized provider user ID", user);
	form->addRow("Exact command", command);
	auto *rewardId = line("chat-trigger-reward-id", 128);
	form->addRow("Exact reward ID (any viewer)", rewardId);
	auto *timerName = line("chat-trigger-timer-name", 64);
	auto *seconds = new QSpinBox;
	seconds->setObjectName("chat-trigger-timer-seconds");
	seconds->setRange(2, 86400);
	seconds->setValue(60);
	seconds->setSuffix(" s");
	form->addRow("Timer name", timerName);
	form->addRow("Interval", seconds);
	auto updateTrigger = [&] {
		const bool hotkey = trigger->currentData() == "hotkey";
		const bool timer = trigger->currentData() == "timer";
		const bool reward = trigger->currentData() == "reward";
		const bool native = trigger->currentData() == "lifecycle";
		lifecycle->setEnabled(native);
		hotkeySlot->setEnabled(hotkey);
		timerName->setEnabled(timer);
		seconds->setEnabled(timer);
		platform->setEnabled(!hotkey && !timer && !native);
		channel->setEnabled(!hotkey && !timer && !native);
		user->setEnabled(!hotkey && !timer && !reward && !native);
		command->setEnabled(!hotkey && !timer && !reward && !native);
		rewardId->setEnabled(reward);
	};
	connect(trigger, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateTrigger(); });

	auto *kind = new QComboBox;
	kind->setObjectName("chat-trigger-kind");
	kind->addItem("Scene item visibility", "visibility");
	kind->addItem("Run saved timeline", "timeline");
	kind->addItem("Update integer variable", "counter");
	form->addRow("Action type", kind);
	auto *path = new QLineEdit;
	path->setObjectName("chat-trigger-sequence");
	path->setMaxLength(1024);
	auto *browse = new QPushButton("Browse…");
	auto *fileRow = new QHBoxLayout;
	fileRow->addWidget(path, 1);
	fileRow->addWidget(browse);
	form->addRow("Sequence file", fileRow);
	auto *queue = new QComboBox;
	queue->setObjectName("chat-trigger-queue");
	queue->addItem("Refuse if busy", "drop");
	queue->addItem("Wait in shared queue", "fifo");
	form->addRow("When sequence busy", queue);

	connect(browse, &QPushButton::clicked, &dialog, [&] {
		const auto selected = QFileDialog::getOpenFileName(&dialog, "Choose saved timeline", path->text(),
								   "Timeline JSON (*.json)");
		if (!selected.isEmpty())
			path->setText(selected);
	});

	auto *target = new QComboBox;
	target->setObjectName("chat-trigger-target");
	target->addItem("Select a scene item", QString());
	for (const auto &entry : MacroParameter::targets())
		if (SceneItemTarget::isExplicit(entry.sourceUuid))
			target->addItem(entry.label, entry.sourceUuid);
	form->addRow("Scene item", target);
	auto *visible = new QComboBox;
	visible->addItem("Hide", false);
	visible->addItem("Show", true);

	form->addRow("Action", visible);
	auto *varName = line("chat-trigger-variable", 64);
	auto *varOp = new QComboBox;
	varOp->setObjectName("chat-trigger-variable-op");
	varOp->addItem("Set", "set");
	varOp->addItem("Add", "add");
	auto spin = [](const char *name) {
		auto *box = new QSpinBox;
		box->setObjectName(name);
		box->setRange(-AutomationVariables::limit, AutomationVariables::limit);
		return box;
	};
	auto *amount = spin("chat-trigger-variable-value");
	auto *variableRow = new QHBoxLayout;
	variableRow->addWidget(varName, 1);
	variableRow->addWidget(varOp);
	variableRow->addWidget(amount);
	form->addRow("Variable", variableRow);
	auto *conditionName = line("chat-trigger-condition-name", 64);
	auto *conditionOp = new QComboBox;
	conditionOp->setObjectName("chat-trigger-condition-op");
	conditionOp->addItem("Always", "");
	for (const auto *op : {"==", "!=", ">=", "<=", ">", "<"})
		conditionOp->addItem(op, op);
	auto *threshold = spin("chat-trigger-condition-value");
	auto *conditionRow = new QHBoxLayout;
	conditionRow->addWidget(conditionName, 1);
	conditionRow->addWidget(conditionOp);
	conditionRow->addWidget(threshold);
	form->addRow("Only if variable", conditionRow);
	auto *status = new QLabel(variables_.valid() ? QString("Stored variables: %1").arg(variables_.values().size())
						     : "Stored variables are invalid; variable actions disabled.");
	form->addRow(status);
	auto updateCondition = [&] {
		const bool gated = !conditionOp->currentData().toString().isEmpty();
		conditionName->setEnabled(gated);
		threshold->setEnabled(gated);
	};
	connect(conditionOp, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateCondition(); });

	auto updateKind = [&] {
		const bool timeline = kind->currentData() == "timeline";
		path->setEnabled(timeline);
		queue->setEnabled(timeline);
		browse->setEnabled(timeline);
		const bool counter = kind->currentData() == "counter";
		target->setEnabled(!timeline && !counter);
		visible->setEnabled(!timeline && !counter);
		varName->setEnabled(counter);
		varOp->setEnabled(counter);
		amount->setEnabled(counter);
	};
	connect(kind, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateKind(); });

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
	form->addRow(buttons);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	auto capture = [&]() {
		QJsonObject result{{"version", 1},
				   {"enabled", enabled->isChecked()},
				   {"platform", platform->currentData().toString()},
				   {"channel", channel->text().trimmed().toLower()},
				   {"user", user->text().trimmed()},
				   {"command", command->text()},
				   {"target", target->currentData().toString()},
				   {"visible", visible->currentData().toBool()}};
		if (kind->currentData() == "timeline") {
			result["version"] = 2;
			result["kind"] = "timeline";
			result["path"] = path->text();
			result["busy"] = queue->currentData().toString();
			result.remove("target");
			result.remove("visible");
		}
		if (kind->currentData() == "counter") {
			result["version"] = 3;
			result["kind"] = "counter";
			result["name"] = varName->text().trimmed();
			result["operation"] = varOp->currentData().toString();
			result["amount"] = amount->value();
			result.remove("target");
			result.remove("visible");
		}
		if (!conditionOp->currentData().toString().isEmpty()) {
			result["version"] = 3;
			result["kind"] = kind->currentData().toString();
			result["condition"] = QJsonObject{{"name", conditionName->text().trimmed()},
							  {"op", conditionOp->currentData().toString()},
							  {"value", threshold->value()}};
		}
		if (trigger->currentData() == "hotkey") {
			result["version"] = 4;
			result["trigger"] = "hotkey";
			result["slot"] = hotkeySlot->currentData().toInt();
			result["kind"] = kind->currentData().toString();
			for (const auto *key : {"platform", "channel", "user", "command"})
				result.remove(key);
		}
		if (trigger->currentData() == "timer") {
			result["version"] = 5;
			result["trigger"] = "timer";
			result["timerName"] = timerName->text().trimmed();
			result["seconds"] = seconds->value();
			result["kind"] = kind->currentData().toString();
			for (const auto *key : {"platform", "channel", "user", "command"})
				result.remove(key);
		}
		if (trigger->currentData() == "reward") {
			result["version"] = 6;
			result["trigger"] = "reward";
			result["rewardId"] = rewardId->text().trimmed();
			result["kind"] = kind->currentData().toString();
			result.remove("user");
			result.remove("command");
		}
		if (trigger->currentData() == "lifecycle") {
			result["version"] = 7;
			result["trigger"] = "lifecycle";
			result["event"] = lifecycle->currentData().toString();
			result["kind"] = kind->currentData().toString();
			for (const auto *key : {"platform", "channel", "user", "command"})
				result.remove(key);
		}
		return result;
	};
	auto load = [&]() {
		const auto rule = drafts.at(current).toObject();
		enabled->setChecked(rule["enabled"].toBool());
		trigger->setCurrentIndex(qMax(0, trigger->findData(rule["trigger"].toString())));
		timerName->setText(rule["timerName"].toString());
		lifecycle->setCurrentIndex(qMax(0, lifecycle->findData(rule["event"].toString())));
		rewardId->setText(rule["rewardId"].toString());
		seconds->setValue(rule["seconds"].toInt(60));
		hotkeySlot->setCurrentIndex(qMax(0, hotkeySlot->findData(rule["slot"].toInt())));
		updateTrigger();

		platform->setCurrentIndex(qMax(0, platform->findData(rule["platform"].toString())));
		channel->setText(rule["channel"].toString());
		user->setText(rule["user"].toString());
		command->setText(rule["command"].toString());
		const auto saved = rule["target"].toString();
		if (!saved.isEmpty() && target->findData(saved) < 0)
			target->addItem("Unavailable saved target", saved);
		target->setCurrentIndex(qMax(0, target->findData(saved)));
		visible->setCurrentIndex(rule["visible"].toBool() ? 1 : 0);
		kind->setCurrentIndex(qMax(0, kind->findData(rule["kind"].toString())));
		path->setText(rule["path"].toString());
		queue->setCurrentIndex(rule["busy"] == "fifo" ? 1 : 0);
		varName->setText(rule["name"].toString());
		varOp->setCurrentIndex(qMax(0, varOp->findData(rule["operation"].toString())));
		amount->setValue(rule["amount"].toInt());
		const auto condition = rule["condition"].toObject();
		conditionName->setText(condition["name"].toString());
		conditionOp->setCurrentIndex(qMax(0, conditionOp->findData(condition["op"].toString())));
		threshold->setValue(condition["value"].toInt());
		updateCondition();
		updateKind();
	};
	auto refresh = [&]() {
		const QSignalBlocker blocked(selector);
		selector->clear();
		for (int i = 0; i < drafts.size(); ++i) {
			const auto rule = drafts.at(i).toObject();
			const auto cmd = rule["trigger"] == "hotkey"   ? QString("Hotkey %1").arg(rule["slot"].toInt())
					 : rule["trigger"] == "timer"  ? "Timer: " + rule["timerName"].toString()
					 : rule["trigger"] == "reward" ? "Reward: " + rule["rewardId"].toString()
					 : rule["trigger"] == "lifecycle" ? "OBS: " + rule["event"].toString()
									  : rule["command"].toString();
			selector->addItem(QString::number(i + 1) + ". " +
					  (cmd.isEmpty() ? "New rule" : cmd + " — " + rule["channel"].toString()));
		}
		selector->setCurrentIndex(current);
		add->setEnabled(drafts.size() < maxRules);
	};
	connect(selector, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
		if (index < 0 || index >= drafts.size() || index == current)
			return;
		drafts.replace(current, capture());
		current = index;
		refresh();
		load();
	});
	connect(add, &QPushButton::clicked, &dialog, [&] {
		if (drafts.size() >= maxRules)
			return;
		drafts.replace(current, capture());
		drafts.append(QJsonObject{});
		current = drafts.size() - 1;
		refresh();
		load();
	});
	connect(remove, &QPushButton::clicked, &dialog, [&] {
		drafts.removeAt(current);
		if (drafts.isEmpty())
			drafts.append(QJsonObject{});
		current = qMin(current, int(drafts.size()) - 1);
		refresh();
		load();
	});
	refresh();
	load();
	connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
		drafts.replace(current, capture());
		QJsonArray next;
		QSet<QString> keys;
		for (int i = 0; i < drafts.size(); ++i) {
			const auto rule = drafts.at(i).toObject();
			if (!rule["enabled"].toBool() && !rule.contains("trigger") &&
			    rule["channel"].toString().isEmpty() && rule["user"].toString().isEmpty() &&
			    rule["command"].toString().isEmpty() && rule["target"].toString().isEmpty() &&
			    rule["path"].toString().isEmpty() && rule["name"].toString().isEmpty() &&
			    !rule.contains("condition"))
				continue;
			const auto key = matchKey(rule);
			QJsonDocument sequenceDoc;
			const bool available =
				!rule["enabled"].toBool() || rule["kind"] == "counter" ||
				(rule["kind"] == "timeline"
					 ? HeadlessTimeline::readAutomationFile(rule["path"].toString(), sequenceDoc)
					 : SceneItemTarget::exists(rule["target"].toString()));
			if (!validRule(rule) || keys.contains(key) || !available) {
				current = i;
				refresh();
				load();
				QMessageBox::warning(
					&dialog, "Invalid trigger",
					"Each chat rule needs a valid channel, provider user ID and exact command; reward rules need an exact provider, channel and reward ID; lifecycle rules need a unique event; hotkey rules need a unique slot; timers need a unique identifier and interval of 2–86400 seconds. Enabled targets must exist; sequence files must contain only bounded, exact visibility/filter/parameter cues with looping off. Variable names must be identifiers; conditions need a comparison and integer. Duplicate commands for the same identity are not allowed.");
				return;
			}
			keys.insert(key);
			next.append(rule);
		}
		if (!ready_ || generation != generation_) {
			dialog.reject();
			return;
		}
		rules_ = next;
		invalidSaved_.clear();
		invalidate();
		obs_frontend_save();
		dialog.accept();
	});
	dialog.resize(520, 280);
	dialog.exec();
	dialog_.clear();
	resumeInputs();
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
	if (!ready_ || dialog_ || rules_.isEmpty() || obs_frontend_preview_program_mode_active())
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
	const auto type = event["type"].toString();
	const auto platform = event["platform"].toString();
	const auto channel = event["channelName"].toString();
	const auto id = event["id"].toString();
	const auto timestamp = event["timestamp"];
	const double age = double(QDateTime::currentMSecsSinceEpoch()) - timestamp.toDouble();
	if (event["origin"] != "live" || (platform != "twitch" && platform != "kick") || id.isEmpty() ||
	    id.size() > 256 || id.contains(QChar::Null) || !timestamp.isDouble() || age < -5000 || age > 30000)
		return;
	const auto message = event["message"].toObject();
	const auto user = message["user"].toObject();
	const auto payload = event["data"].toObject();
	const auto reward = payload["reward"].toObject();
	const auto rewardId = reward["id"].toString();
	if (type == "message") {
		if (message["platform"] != platform || message["channelName"] != channel ||
		    user["platform"] != platform || event["user"].toObject()["id"] != user["id"] || message["id"] != id)
			return;
	} else if (type == "reward-redemption") {
		const auto status = payload["status"].toString();
		const auto actor = event["user"].toObject();
		static const QRegularExpression identity("^[A-Za-z0-9_-]{1,128}$");
		if (!identity.match(rewardId).hasMatch() || payload["redemptionId"] != id ||
		    actor["platform"] != platform || actor["username"].toString().isEmpty() ||
		    (payload.contains("status") && status != "unfulfilled" && status != "fulfilled") ||
		    reward.contains("kind") || reward.contains("type") || payload.contains("bits"))
			return;
	} else {
		return;
	}
	int index = -1;
	QJsonObject rule;
	for (int i = 0; i < rules_.size(); ++i) {
		const auto candidate = rules_.at(i).toObject();
		if (!candidate["enabled"].toBool() || candidate["platform"] != platform ||
		    candidate["channel"] != channel)
			continue;
		const bool match = type == "message"
					   ? !candidate.contains("trigger") && candidate["user"] == user["id"] &&
						     candidate["command"] == message["text"]
					   : candidate["trigger"] == "reward" && candidate["rewardId"] == rewardId;
		if (match) {
			index = i;
			rule = candidate;
			break;
		}
	}
	if (index < 0)
		return;
	const auto identity = QString::fromUtf8(
		QJsonDocument(QJsonArray{type, platform, channel, id}).toJson(QJsonDocument::Compact));
	if (seen_.contains(identity))
		return;
	if (seenOrder_.size() >= 512)
		seen_.remove(seenOrder_.dequeue());
	seen_.insert(identity);
	seenOrder_.enqueue(identity);
	dispatch(index, rule);
}

void ChatTriggers::dispatch(int index, const QJsonObject &rule)
{
	if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active())
		return;
	if (pending_.contains(index) || clock_.elapsed() - lastDispatch_.value(index, -1000) < 1000)
		return;
	const auto current = collection();
	if (current.isEmpty())
		return;
	const auto generation = generation_;
	const QJsonObject request{{"action", "scene-item.visibility.set"},
				  {"collection", current},
				  {"target", rule["target"]},
				  {"value", rule["visible"]}};
	pending_.insert(index);
	QMetaObject::invokeMethod(
		this,
		[this, generation, request, index, rule] {
			if (generation != generation_)
				return;
			pending_.remove(index);
			if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active())
				return;
			lastDispatch_.insert(index, clock_.elapsed());
			if (request["collection"] != collection())
				return;
			const auto condition = [this, rule] {
				return !rule.contains("condition") || variables_.matches(rule["condition"].toObject());
			};
			if (rule["kind"] == "counter") {
				const bool ok = condition() &&
						variables_.update(rule["name"].toString(), rule["operation"].toString(),
								  rule["amount"]);
				if (ok)
					obs_frontend_save();
				blog(ok ? LOG_INFO : LOG_WARNING, "[Timeline] Automation variable %s",
				     ok ? "updated" : "refused");
				return;
			}
			if (rule["kind"] == "timeline") {
				const auto admitted = sequences_.submit(rule["path"].toString(),
									request["collection"].toString(),
									rule["busy"] == "fifo", condition);
				using Admission = AutomationSequenceQueue::Admission;
				blog(admitted == Admission::Refused ? LOG_WARNING : LOG_INFO,
				     "[Timeline] Chat trigger sequence %s",
				     admitted == Admission::Queued    ? "queued"
				     : admitted == Admission::Started ? "admitted"
								      : "refused");
			} else {
				const bool ok = condition() && run_(request);
				blog(ok ? LOG_INFO : LOG_WARNING, "[Timeline] Chat trigger %s",
				     ok ? "applied" : "refused");
			}
		},
		Qt::QueuedConnection);
}
void ChatTriggers::save(obs_data_t *data, bool saving, void *ptr)
{
	auto &self = *static_cast<ChatTriggers *>(ptr);
	if (saving) {
		const auto bytes = self.invalidSaved_.isEmpty()
					   ? QJsonDocument(QJsonObject{{"version", 2}, {"rules", self.rules_}})
						     .toJson(QJsonDocument::Compact)
					   : self.invalidSaved_;
		obs_data_set_string(data, storageKey, bytes.constData());
		obs_data_set_string(data, variablesKey, self.variables_.serialize().constData());
		return;
	}
	self.invalidate();
	self.rules_ = {};
	self.variables_.load(QByteArray(obs_data_get_string(data, variablesKey)));
	self.invalidSaved_.clear();
	const char *raw = obs_data_get_string(data, storageKey);
	if (!raw || !*raw)
		return;
	const QByteArray bytes(raw);
	if (bytes.size() <= 65536) {
		const auto doc = QJsonDocument::fromJson(bytes);
		const auto obj = doc.object();
		if (doc.isObject() && obj.isEmpty())
			return;
		if (validRule(obj)) {
			self.rules_.append(obj);
			return;
		}
		if (obj["version"] == 2 && obj["rules"].isArray()) {
			const auto rules = obj["rules"].toArray();
			bool valid = rules.size() <= maxRules;
			QSet<QString> keys;
			for (const auto &entry : rules) {
				const auto rule = entry.toObject();
				const auto key = matchKey(rule);
				if (!validRule(rule) || keys.contains(key)) {
					valid = false;
					break;
				}
				keys.insert(key);
			}
			if (valid) {
				self.rules_ = rules;
				return;
			}
		}
	}
	self.invalidSaved_ = bytes;
}
void ChatTriggers::frontend(enum obs_frontend_event event, void *ptr)
{
	auto &self = *static_cast<ChatTriggers *>(ptr);
	// Only completed lifecycle edges; startup/shutdown requests are not triggers.
	// The GUI-thread dispatch applies the same readiness/generation checks as
	// other producers, and never invokes the action inline.
	if (guiThread() && self.ready_ && !self.dialog_ && !obs_frontend_preview_program_mode_active()) {
		for (const auto &entry : lifecycleEvents) {
			if (entry.event != event)
				continue;
			for (int i = 0; i < self.rules_.size(); ++i) {
				const auto rule = self.rules_.at(i).toObject();
				if (rule["enabled"].toBool() && rule["trigger"] == "lifecycle" &&
				    rule["event"] == entry.id) {
					self.dispatch(i, rule);
					break;
				}
			}
			return;
		}
	}
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		self.loaded_ = self.ready_ = true;
		self.resumeInputs();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		self.ready_ = self.loaded_;
		self.resumeInputs();
		break;
	case OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED:
		self.invalidate();
		break;
	case OBS_FRONTEND_EVENT_STUDIO_MODE_DISABLED:
		self.resumeInputs();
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
