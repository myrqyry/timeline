#pragma once

#include <QJsonObject>
#include <QJsonArray>
#include <QList>
#include <optional>

namespace AutomationRule {
enum class TriggerKind { Chat, Hotkey, Timer, Reward, Lifecycle, Media, ViewerChat };
enum class ActionKind { Visibility, Counter, Timeline, ViewerCounter };
enum class ConditionMode { All, Any };
struct Trigger {
	TriggerKind kind = TriggerKind::Chat;
	QString platform, channel, user, command, rewardId, timerName, event, mediaSource;
	int slot = 0, seconds = 0;
};
struct Action {
	ActionKind kind = ActionKind::Visibility;
	QString target, name, operation, path;
	bool visible = false, fifo = false;
	int amount = 0;
};
struct Comparison {
	QString name, op;
	int value = 0;
};
struct Condition {
	ConditionMode mode = ConditionMode::All;
	QList<Comparison> terms;
	QJsonObject toJson() const;
};
struct Rule {
	bool enabled = false;
	Trigger trigger;
	Action primary;
	std::optional<Condition> condition;
	std::optional<Action> alternate;
	QList<Action> onTrueThen, onFalseThen, onTrueFailure, onFalseFailure;
};

bool validFollowups(const QJsonValue &value);
std::optional<Rule> migrateLegacyRule(const QJsonObject &rule);
} // namespace AutomationRule
