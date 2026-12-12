#pragma once

#include <QJsonObject>
#include <QJsonArray>
#include <QList>
#include <optional>

namespace AutomationRule {
enum class TriggerKind { Chat, Hotkey, Timer, Reward, Lifecycle, Media, ViewerChat };
enum class ActionKind { Visibility, Counter, Timeline, ViewerCounter, Filter, Parameter, Scene, Media, Morph };
enum class ConditionMode { All, Any };
struct Trigger {
	TriggerKind kind = TriggerKind::Chat;
	QString platform, channel, user, command, rewardId, timerName, event, mediaSource;
	int slot = 0, seconds = 0;
};
struct Action {
	ActionKind kind = ActionKind::Visibility;
	QString target, name, operation, path, look, easing;
	bool visible = false, fifo = false;
	int amount = 0, positionMs = 0, durationMs = 0;
	QJsonObject parameter;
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
QString matchKey(const Trigger &trigger);

struct SocialMatch {
	int action = -1;
	int viewer = -1;
};

// Keep the original records for the editor and persistence, and decode
// atomically at the boundary. Runtime consumers only see validated rules.
class RuleCollection {
public:
	static constexpr int capacity = 32;
	bool replace(const QJsonArray &records);
	const QJsonArray &records() const { return records_; }
	const QList<Rule> &rules() const { return rules_; }
	SocialMatch matchSocial(const QString &platform, const QString &channel, bool reward, const QString &actor,
				const QString &commandOrReward) const;

private:
	QJsonArray records_;
	QList<Rule> rules_;
};
} // namespace AutomationRule
