#include "automation-rule.h"
#include "media-action-spec.h"
#include "morph-action-spec.h"
#include "automation-variables.h"
#include <QFileInfo>
#include <QUuid>
#include <cmath>

namespace AutomationRule {
namespace {
constexpr int maxFollowups = 3;
bool validLifecycle(const QString &id)
{
	return id == "streaming-started" || id == "streaming-stopped" || id == "recording-started" ||
	       id == "recording-stopped" || id == "replay-buffer-started" || id == "replay-buffer-stopped";
}
bool validMediaUuid(const QString &id)
{
	const QUuid uuid(id);
	return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}
const char *mediaSignalName(const QString &id)
{
	if (id == "media-started")
		return "media_started";
	if (id == "media-ended")
		return "media_ended";
	return nullptr;
}
bool validSceneTarget(const QString &target)
{
	return target.startsWith("scene:v1:") && validMediaUuid(target.mid(9));
}
bool validFilterTarget(const QString &target)
{
	const auto parts = target.split(QLatin1Char(':'));
	return target.size() <= 256 && !target.contains(QChar::Null) && parts.size() == 4 && parts[0] == "filter" &&
	       parts[1] == "v1" && !parts[2].isEmpty() && !parts[3].isEmpty();
}
bool validParameter(const QJsonObject &p)
{
	if (p.size() != 7 || p["version"].toInt(-1) != 1)
		return false;
	for (const auto *key : {"sourceUuid", "filterUuid", "domain", "key", "type"}) {
		if (!p[key].isString() || p[key].toString().size() > 256 || p[key].toString().contains(QChar::Null))
			return false;
	}
	const auto source = p["sourceUuid"].toString();
	const auto filter = p["filterUuid"].toString();
	const auto domain = p["domain"].toString();
	const auto key = p["key"].toString();
	const auto type = p["type"].toString();
	const auto value = p["value"];
	if (source.isEmpty() || key.isEmpty())
		return false;
	if (domain == "transform") {
		if (!source.startsWith("scene-item:v1:") || !filter.isEmpty() || type != "float")
			return false;
	} else {
		if (source.contains(':') || filter.contains(':'))
			return false;
		if (domain == "mixer") {
			if (!filter.isEmpty() || !((key == "timeline:mixer:mute" && type == "bool") ||
						   (key == "timeline:mixer:volume" && type == "float")))
				return false;
		} else if (!domain.isEmpty()) {
			return false;
		}
	}
	if (type == "text")
		return domain.isEmpty() && value.isString() && !value.toString().contains(QChar::Null) &&
		       value.toString().toUtf8().size() <= 512;
	if (!value.isDouble() || !std::isfinite(value.toDouble()))
		return false;
	const auto v = value.toDouble();
	return type == "float" || (type == "int" && v == std::round(v)) || (type == "bool" && (v == 0 || v == 1));
}
bool validAlternateAction(const QJsonObject &action)
{
	const auto kind = action["kind"].toString();
	if (kind == "visibility") {
		const auto target = action["target"].toString();
		return action.size() == 3 && target.startsWith(QStringLiteral("scene-item:")) && target.size() <= 256 &&
		       !target.contains(QChar::Null) && action["visible"].isBool();
	}
	if (kind == "morph")
		return action.size() == 5 && MorphActionSpec::valid(action);
	if (kind == "media")
		return action.size() == (action["operation"] == "seek" ? 4 : 3) && MediaActionSpec::valid(action);
	if (kind == "scene")
		return action.size() == 2 && validSceneTarget(action["target"].toString());
	if (kind == "parameter")
		return action.size() == 2 && validParameter(action["parameter"].toObject());
	if (kind == "filter")
		return action.size() == 3 && validFilterTarget(action["target"].toString()) &&
		       action["visible"].isBool();
	if (kind == "counter")
		return action.size() == 4 && AutomationVariables::validName(action["name"].toString()) &&
		       (action["operation"] == "set" || action["operation"] == "add") &&
		       AutomationVariables::validNumber(action["amount"]);
	if (kind == "timeline") {
		const auto path = action["path"].toString();
		return action.size() == 3 && path.size() <= 1024 && !path.contains(QChar::Null) &&
		       QFileInfo(path).isAbsolute() && (action["busy"] == "fifo" || action["busy"] == "drop");
	}
	return false;
}
} // namespace
bool validFollowups(const QJsonValue &value)
{
	if (!value.isArray())
		return false;
	const auto actions = value.toArray();
	if (actions.isEmpty() || actions.size() > maxFollowups)
		return false;
	for (const QJsonValue step : actions)
		if (!step.isObject() || step.toObject()["kind"] == "timeline" || !validAlternateAction(step.toObject()))
			return false;
	return true;
}
namespace {
bool validRule(const QJsonObject &rule)
{
	static const QRegularExpression channel("^[a-z0-9_-]{1,100}$");
	static const QRegularExpression user("^[A-Za-z0-9_-]{1,128}$");
	static const QRegularExpression command("^![A-Za-z0-9_-]{1,63}$");
	const auto platform = rule["platform"].toString();
	const auto target = rule["target"].toString();
	const auto version = rule["version"].toInt(-1);
	if (version == 1 && rule.contains("kind") && rule["kind"] != "visibility")
		return false;
	if (version == 13) {
		const bool reward = rule["trigger"] == "reward";
		return rule.size() == 10 && rule["enabled"].isBool() && (platform == "twitch" || platform == "kick") &&
		       channel.match(rule["channel"].toString()).hasMatch() &&
		       (reward ? user.match(rule["rewardId"].toString()).hasMatch()
			       : rule["trigger"] == "viewer-chat" &&
					 command.match(rule["command"].toString()).hasMatch()) &&
		       rule["kind"] == "viewer-counter" && AutomationVariables::validName(rule["name"].toString()) &&
		       (rule["operation"] == "set" || rule["operation"] == "add") &&
		       AutomationVariables::validNumber(rule["amount"]);
	}
	if (version == 12) {
		const int prior = rule["outcomeVersion"].toInt(-1);
		if (prior < 2 || prior > 11 || (!rule.contains("onFailure") && !rule.contains("otherwiseFailure")))
			return false;
		if (rule.contains("onFailure") && (rule["kind"] != "timeline" || !validFollowups(rule["onFailure"])))
			return false;
		if (rule.contains("otherwiseFailure") &&
		    (!rule["otherwise"].isObject() || rule["otherwise"].toObject()["kind"] != "timeline" ||
		     !validFollowups(rule["otherwiseFailure"])))
			return false;
		auto base = rule;
		base["version"] = prior;
		base.remove("outcomeVersion");
		base.remove("onFailure");
		base.remove("otherwiseFailure");
		return validRule(base);
	}
	if (rule.contains("outcomeVersion") || rule.contains("onFailure") || rule.contains("otherwiseFailure"))
		return false;
	if (version == 10 || version == 11) {
		const int previous = rule["previousVersion"].toInt(-1);
		if (previous < 1 || previous > 9 || (!rule.contains("then") && !rule.contains("otherwiseThen")))
			return false;
		const bool primarySequence = rule.contains("then") && rule["kind"] == "timeline";
		const bool alternateSequence = rule.contains("otherwiseThen") &&
					       rule["otherwise"].toObject()["kind"] == "timeline";
		if ((version == 11) != (primarySequence || alternateSequence))
			return false;
		if (rule.contains("then") &&
		    ((rule.contains("kind") && rule["kind"] != "visibility" && rule["kind"] != "counter" &&
		      rule["kind"] != "timeline" && rule["kind"] != "filter" && rule["kind"] != "parameter" &&
		      rule["kind"] != "scene" && rule["kind"] != "media" && rule["kind"] != "morph") ||
		     !validFollowups(rule["then"])))
			return false;
		if (rule.contains("otherwiseThen") &&
		    (!rule["otherwise"].isObject() || !validFollowups(rule["otherwiseThen"])))
			return false;
		auto base = rule;
		base["version"] = previous;
		base.remove("previousVersion");
		base.remove("then");
		base.remove("otherwiseThen");
		return validRule(base);
	}
	if (rule.contains("previousVersion") || rule.contains("then") || rule.contains("otherwiseThen"))
		return false;
	if (version == 9) {
		const int baseVersion = rule["baseVersion"].toInt(-1);
		const auto condition = rule["condition"].toObject();
		if (baseVersion < 3 || baseVersion > 7 || !condition.contains("terms") ||
		    !AutomationVariables::validCondition(condition) ||
		    (rule.contains("otherwise") &&
		     (!rule["otherwise"].isObject() || !validAlternateAction(rule["otherwise"].toObject()))))
			return false;
		auto base = rule;
		base["version"] = baseVersion;
		base["condition"] = condition["terms"].toArray().first().toObject();
		base.remove("baseVersion");
		base.remove("otherwise");
		return validRule(base);
	}
	if (version == 8) {
		const int baseVersion = rule["baseVersion"].toInt(-1);
		if (baseVersion < 3 || baseVersion > 7 || !rule["condition"].isObject() ||
		    !rule["otherwise"].isObject() || !validAlternateAction(rule["otherwise"].toObject()))
			return false;
		auto base = rule;
		base["version"] = baseVersion;
		base.remove("baseVersion");
		base.remove("otherwise");
		return validRule(base);
	}
	if (rule.contains("otherwise") || rule.contains("baseVersion"))
		return false;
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
	} else if (rule["trigger"] == "media") {
		if (version != 7 || !validMediaUuid(rule["mediaSource"].toString()) ||
		    !mediaSignalName(rule["event"].toString()))
			return false;
	} else if (rule.contains("trigger") || version >= 4 || (platform != "twitch" && platform != "kick") ||
		   !channel.match(rule["channel"].toString()).hasMatch() ||
		   !user.match(rule["user"].toString()).hasMatch() ||
		   !command.match(rule["command"].toString()).hasMatch()) {
		return false;
	}
	if (rule.contains("condition") &&
	    ((version != 3 && version != 4 && version != 5 && version != 6 && version != 7) ||
	     !rule["condition"].isObject() || !AutomationVariables::validComparison(rule["condition"].toObject())))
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
	if ((version == 3 || version == 4 || version == 5 || version == 6 || version == 7) && rule["kind"] == "filter")
		return validFilterTarget(target) && rule["visible"].isBool();
	if ((version == 3 || version == 4 || version == 5 || version == 6 || version == 7) &&
	    rule["kind"] == "parameter")
		return validParameter(rule["parameter"].toObject());
	if ((version >= 3 && version <= 7) && rule["kind"] == "morph")
		return MorphActionSpec::valid(rule);
	if ((version >= 3 && version <= 7) && rule["kind"] == "media")
		return MediaActionSpec::valid(rule);
	if ((version >= 3 && version <= 7) && rule["kind"] == "scene")
		return validSceneTarget(target);
	return (version == 1 || ((version == 3 || version == 4 || version == 5 || version == 6 || version == 7) &&
				 rule["kind"] == "visibility")) &&
	       target.startsWith(QStringLiteral("scene-item:")) && target.size() <= 256 &&
	       !target.contains(QChar::Null) && rule["visible"].isBool();
}

Action decodeAction(const QJsonObject &value)
{
	Action a;
	const auto kind = value["kind"].toString();
	a.kind = kind == "counter"          ? ActionKind::Counter
		 : kind == "timeline"       ? ActionKind::Timeline
		 : kind == "filter"         ? ActionKind::Filter
		 : kind == "parameter"      ? ActionKind::Parameter
		 : kind == "scene"          ? ActionKind::Scene
		 : kind == "media"          ? ActionKind::Media
		 : kind == "morph"          ? ActionKind::Morph
		 : kind == "viewer-counter" ? ActionKind::ViewerCounter
					    : ActionKind::Visibility;
	a.parameter = value["parameter"].toObject();
	a.target = value["target"].toString();
	a.visible = value["visible"].toBool();
	a.name = value["name"].toString();
	a.operation = value["operation"].toString();
	a.amount = value["amount"].toInt();
	a.positionMs = value["positionMs"].toInt();
	a.look = value["look"].toString();
	a.easing = value["easing"].toString();
	a.durationMs = value["durationMs"].toInt();
	a.path = value["path"].toString();
	a.fifo = value["busy"] == "fifo";
	return a;
}
QList<Action> decodeActions(const QJsonValue &value)
{
	QList<Action> result;
	for (const auto entry : value.toArray())
		result.append(decodeAction(entry.toObject()));
	return result;
}
} // namespace

QJsonObject Condition::toJson() const
{
	QJsonArray values;
	for (const auto &term : terms)
		values.append(QJsonObject{{"name", term.name}, {"op", term.op}, {"value", term.value}});
	if (values.size() == 1)
		return values.first().toObject();
	return {{"mode", mode == ConditionMode::Any ? "any" : "all"}, {"terms", values}};
}

std::optional<Rule> migrateLegacyRule(const QJsonObject &value)
{
	if (!validRule(value))
		return std::nullopt;
	Rule rule;
	rule.enabled = value["enabled"].toBool();
	auto &t = rule.trigger;
	const auto kind = value["trigger"].toString();
	t.kind = kind == "hotkey"        ? TriggerKind::Hotkey
		 : kind == "timer"       ? TriggerKind::Timer
		 : kind == "reward"      ? TriggerKind::Reward
		 : kind == "lifecycle"   ? TriggerKind::Lifecycle
		 : kind == "media"       ? TriggerKind::Media
		 : kind == "viewer-chat" ? TriggerKind::ViewerChat
					 : TriggerKind::Chat;
	t.platform = value["platform"].toString();
	t.channel = value["channel"].toString();
	t.user = value["user"].toString();
	t.command = value["command"].toString();
	t.rewardId = value["rewardId"].toString();
	t.timerName = value["timerName"].toString();
	t.event = value["event"].toString();
	t.mediaSource = value["mediaSource"].toString();
	t.slot = value["slot"].toInt();
	t.seconds = value["seconds"].toInt();
	rule.primary = decodeAction(value);
	if (value.contains("otherwise"))
		rule.alternate = decodeAction(value["otherwise"].toObject());
	if (value.contains("condition")) {
		Condition c;
		const auto raw = value["condition"].toObject();
		c.mode = raw["mode"] == "any" ? ConditionMode::Any : ConditionMode::All;
		const auto terms = raw.contains("terms") ? raw["terms"].toArray() : QJsonArray{raw};
		for (const auto entry : terms) {
			const auto term = entry.toObject();
			c.terms.append({term["name"].toString(), term["op"].toString(), term["value"].toInt()});
		}
		rule.condition = c;
	}
	rule.onTrueThen = decodeActions(value["then"]);
	rule.onFalseThen = decodeActions(value["otherwiseThen"]);
	rule.onTrueFailure = decodeActions(value["onFailure"]);
	rule.onFalseFailure = decodeActions(value["otherwiseFailure"]);
	return rule;
}

QString matchKey(const Trigger &t)
{
	auto tuple = [](const QJsonArray &a) {
		return QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact));
	};
	switch (t.kind) {
	case TriggerKind::Hotkey:
		return QString("hotkey:%1").arg(t.slot);
	case TriggerKind::Timer:
		return "timer:" + t.timerName;
	case TriggerKind::Lifecycle:
		return "lifecycle:" + t.event;
	case TriggerKind::Media:
		return "media:" + t.mediaSource + ":" + t.event;
	case TriggerKind::ViewerChat:
		return "viewer-chat:" + tuple({t.platform, t.channel, t.command});
	case TriggerKind::Reward:
		return "reward:" + tuple({t.platform, t.channel, t.rewardId});
	case TriggerKind::Chat:
		return tuple({t.platform, t.channel, t.user, t.command});
	}
	return {};
}

bool RuleCollection::replace(const QJsonArray &records)
{
	if (records.size() > capacity ||
	    QJsonDocument(QJsonObject{{"version", 2}, {"rules", records}}).toJson(QJsonDocument::Compact).size() >
		    65536)
		return false;
	QList<Rule> next;
	QSet<QString> keys;
	next.reserve(records.size());
	for (const auto entry : records) {
		if (!entry.isObject())
			return false;
		const auto decoded = migrateLegacyRule(entry.toObject());
		if (!decoded)
			return false;
		const auto key = matchKey(decoded->trigger);
		if (keys.contains(key))
			return false;
		keys.insert(key);
		next.append(*decoded);
	}
	records_ = records;
	rules_ = std::move(next);
	return true;
}

SocialMatch RuleCollection::matchSocial(const QString &platform, const QString &channel, bool reward,
					const QString &actor, const QString &commandOrReward) const
{
	SocialMatch result;
	for (int i = 0; i < rules_.size(); ++i) {
		const auto &rule = rules_.at(i);
		const auto &t = rule.trigger;
		if (!rule.enabled || t.platform != platform || t.channel != channel)
			continue;
		const bool viewer = rule.primary.kind == ActionKind::ViewerCounter;
		const bool match = reward   ? t.kind == TriggerKind::Reward && t.rewardId == commandOrReward
				   : viewer ? t.kind == TriggerKind::ViewerChat && t.command == commandOrReward
					    : t.kind == TriggerKind::Chat && t.user == actor &&
						      t.command == commandOrReward;
		if (!match)
			continue;
		if (viewer) {
			if (ViewerCounters::validIdentity(actor))
				result.viewer = i;
		} else {
			result.action = i;
		}
	}
	return result;
}
} // namespace AutomationRule
