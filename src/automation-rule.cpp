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
bool legacyField(const QString &key)
{
	static const QSet<QString> fields{"version",       "enabled",
					  "trigger",       "platform",
					  "channel",       "user",
					  "command",       "rewardId",
					  "timerName",     "event",
					  "mediaSource",   "slot",
					  "seconds",       "kind",
					  "target",        "visible",
					  "name",          "operation",
					  "amount",        "path",
					  "busy",          "parameter",
					  "positionMs",    "look",
					  "easing",        "durationMs",
					  "condition",     "otherwise",
					  "then",          "otherwiseThen",
					  "onFailure",     "otherwiseFailure",
					  "baseVersion",   "previousVersion",
					  "outcomeVersion"};
	return fields.contains(key);
}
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
Trigger decodeTrigger(const QJsonObject &value)
{
	Trigger t;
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
	return t;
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
	if (value.contains("schema") || !validRule(value))
		return std::nullopt;
	Rule rule;
	rule.enabled = value["enabled"].toBool();
	for (auto it = value.begin(); it != value.end(); ++it)
		if (!legacyField(it.key()))
			rule.legacyMetadata.insert(it.key(), it.value());
	rule.trigger = decodeTrigger(value);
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

namespace {
QJsonObject encodeTrigger(const Trigger &t)
{
	switch (t.kind) {
	case TriggerKind::Chat:
		return {{"kind", "chat"},
			{"platform", t.platform},
			{"channel", t.channel},
			{"user", t.user},
			{"command", t.command}};
	case TriggerKind::ViewerChat:
		return {{"kind", "viewer-chat"},
			{"platform", t.platform},
			{"channel", t.channel},
			{"command", t.command}};
	case TriggerKind::Reward:
		return {{"kind", "reward"}, {"platform", t.platform}, {"channel", t.channel}, {"rewardId", t.rewardId}};
	case TriggerKind::Hotkey:
		return {{"kind", "hotkey"}, {"slot", t.slot}};
	case TriggerKind::Timer:
		return {{"kind", "timer"}, {"timerName", t.timerName}, {"seconds", t.seconds}};
	case TriggerKind::Lifecycle:
		return {{"kind", "lifecycle"}, {"event", t.event}};
	case TriggerKind::Media:
		return {{"kind", "media"}, {"event", t.event}, {"mediaSource", t.mediaSource}};
	}
	return {};
}
QJsonObject encodeAction(const Action &a)
{
	switch (a.kind) {
	case ActionKind::Visibility:
	case ActionKind::Filter:
		return {{"kind", a.kind == ActionKind::Filter ? "filter" : "visibility"},
			{"target", a.target},
			{"visible", a.visible}};
	case ActionKind::Counter:
	case ActionKind::ViewerCounter:
		return {{"kind", a.kind == ActionKind::Counter ? "counter" : "viewer-counter"},
			{"name", a.name},
			{"operation", a.operation},
			{"amount", a.amount}};
	case ActionKind::Timeline:
		return {{"kind", "timeline"}, {"path", a.path}, {"busy", a.fifo ? "fifo" : "drop"}};
	case ActionKind::Parameter:
		return {{"kind", "parameter"}, {"parameter", a.parameter}};
	case ActionKind::Scene:
		return {{"kind", "scene"}, {"target", a.target}};
	case ActionKind::Media: {
		QJsonObject result{{"kind", "media"}, {"target", a.target}, {"operation", a.operation}};
		if (a.operation == "seek")
			result["positionMs"] = a.positionMs;
		return result;
	}
	case ActionKind::Morph:
		return {{"kind", "morph"},
			{"target", a.target},
			{"look", a.look},
			{"durationMs", a.durationMs},
			{"easing", a.easing}};
	}
	return {};
}
QJsonArray encodeActions(const QList<Action> &actions)
{
	QJsonArray result;
	for (const auto &a : actions)
		result.append(encodeAction(a));
	return result;
}
QJsonObject encodeFlat(const Rule &r)
{
	QJsonObject actions{{"primary", encodeAction(r.primary)}};
	if (r.alternate)
		actions["alternate"] = encodeAction(*r.alternate);
	if (!r.onTrueThen.isEmpty())
		actions["onTrueThen"] = encodeActions(r.onTrueThen);
	if (!r.onFalseThen.isEmpty())
		actions["onFalseThen"] = encodeActions(r.onFalseThen);
	if (!r.onTrueFailure.isEmpty())
		actions["onTrueFailure"] = encodeActions(r.onTrueFailure);
	if (!r.onFalseFailure.isEmpty())
		actions["onFalseFailure"] = encodeActions(r.onFalseFailure);
	QJsonValue condition(QJsonValue::Null);
	if (r.condition) {
		QJsonArray terms;
		for (const auto &c : r.condition->terms)
			terms.append(QJsonObject{{"name", c.name}, {"op", c.op}, {"value", c.value}});
		condition = QJsonObject{{"mode", r.condition->mode == ConditionMode::Any ? "any" : "all"},
					{"terms", terms}};
	}
	QJsonObject row{{"schema", 2},
			{"id", r.id},
			{"enabled", r.enabled},
			{"cooldownMs", r.cooldownMs},
			{"trigger", encodeTrigger(r.trigger)},
			{"condition", condition},
			{"actions", actions}};
	if (!r.legacyMetadata.isEmpty())
		row["legacyMetadata"] = r.legacyMetadata;
	return row;
}
QByteArray encodeEnvelope(const QList<Rule> &rules)
{
	QJsonArray rows;
	for (const auto &rule : rules)
		rows.append(encodeFlat(rule));
	return QJsonDocument(QJsonObject{{"version", 3}, {"rules", rows}}).toJson(QJsonDocument::Compact);
}
bool validFlatTrigger(const Trigger &t)
{
	static const QRegularExpression channel("^[a-z0-9_-]{1,100}$"), user("^[A-Za-z0-9_-]{1,128}$"),
		command("^![A-Za-z0-9_-]{1,63}$");
	const bool social = (t.platform == "twitch" || t.platform == "kick") && channel.match(t.channel).hasMatch();
	switch (t.kind) {
	case TriggerKind::Chat:
		return social && user.match(t.user).hasMatch() && command.match(t.command).hasMatch();
	case TriggerKind::ViewerChat:
		return social && command.match(t.command).hasMatch();
	case TriggerKind::Reward:
		return social && user.match(t.rewardId).hasMatch();
	case TriggerKind::Hotkey:
		return t.slot >= 1 && t.slot <= 8;
	case TriggerKind::Timer:
		return AutomationVariables::validName(t.timerName) && t.seconds >= 2 && t.seconds <= 86400;
	case TriggerKind::Lifecycle:
		return validLifecycle(t.event);
	case TriggerKind::Media:
		return validMediaUuid(t.mediaSource) && mediaSignalName(t.event);
	}
	return false;
}
std::optional<Rule> decodeFlat(const QJsonObject &row)
{
	if (row["schema"] != 2 || !row["enabled"].isBool() || row["cooldownMs"] != 1000 ||
	    !validMediaUuid(row["id"].toString()) || !row["trigger"].isObject() || !row["actions"].isObject())
		return {};
	Rule r;
	r.id = row["id"].toString();
	r.enabled = row["enabled"].toBool();
	const auto trigger = row["trigger"].toObject();
	auto legacyTrigger = trigger;
	legacyTrigger["trigger"] = legacyTrigger.take("kind");
	r.trigger = decodeTrigger(legacyTrigger);
	if (!validFlatTrigger(r.trigger) || encodeTrigger(r.trigger) != trigger)
		return {};
	const auto actions = row["actions"].toObject();
	const auto primary = actions["primary"].toObject();
	const bool viewer = primary["kind"] == "viewer-counter";
	if (viewer) {
		auto counter = primary;
		counter["kind"] = "counter";
		if (!validAlternateAction(counter) ||
		    (r.trigger.kind != TriggerKind::ViewerChat && r.trigger.kind != TriggerKind::Reward) ||
		    actions.size() != 1 || !row["condition"].isNull())
			return {};
	} else if (!validAlternateAction(primary) || r.trigger.kind == TriggerKind::ViewerChat) {
		return {};
	}
	r.primary = decodeAction(primary);
	if (!row["condition"].isNull()) {
		const auto c = row["condition"].toObject();
		const auto terms = c["terms"].toArray();
		if (c.size() != 2 || (c["mode"] != "all" && c["mode"] != "any") || terms.isEmpty() ||
		    terms.size() > AutomationVariables::maxTerms || (terms.size() == 1 && c["mode"] != "all"))
			return {};
		Condition condition;
		condition.mode = c["mode"] == "any" ? ConditionMode::Any : ConditionMode::All;
		for (const auto term : terms) {
			const auto t = term.toObject();
			if (!AutomationVariables::validComparison(t))
				return {};
			condition.terms.append({t["name"].toString(), t["op"].toString(), t["value"].toInt()});
		}
		r.condition = condition;
	}
	if (actions.contains("alternate")) {
		const auto alt = actions["alternate"].toObject();
		if (!r.condition || !validAlternateAction(alt))
			return {};
		r.alternate = decodeAction(alt);
	}
	auto list = [&](const char *key, QList<Action> &out, bool allowed) {
		if (!actions.contains(key))
			return true;
		if (!allowed || !validFollowups(actions[key]))
			return false;
		out = decodeActions(actions[key]);
		return true;
	};
	if (!list("onTrueThen", r.onTrueThen, true) || !list("onFalseThen", r.onFalseThen, r.alternate.has_value()) ||
	    !list("onTrueFailure", r.onTrueFailure, r.primary.kind == ActionKind::Timeline) ||
	    !list("onFalseFailure", r.onFalseFailure, r.alternate && r.alternate->kind == ActionKind::Timeline))
		return {};
	if (row.contains("legacyMetadata")) {
		r.legacyMetadata = row["legacyMetadata"].toObject();
		for (auto it = r.legacyMetadata.begin(); it != r.legacyMetadata.end(); ++it)
			if (legacyField(it.key()))
				return {};
	}
	// Refuse unknown keys, types, missing fields and noncanonical payloads.
	return encodeFlat(r) == row ? std::optional<Rule>(r) : std::nullopt;
}
// The existing widget editor still uses a flat-in-memory legacy field layout.
// Project the typed record for that UI only; no wrappers are written to disk.
QJsonObject editorRecord(const Rule &r)
{
	auto result = encodeAction(r.primary);
	const auto trigger = encodeTrigger(r.trigger);
	for (auto it = trigger.begin(); it != trigger.end(); ++it)
		if (it.key() != "kind")
			result[it.key()] = it.value();
	if (r.trigger.kind != TriggerKind::Chat)
		result["trigger"] = trigger["kind"];
	result["enabled"] = r.enabled;
	int version = r.trigger.kind == TriggerKind::Hotkey                                                ? 4
		      : r.trigger.kind == TriggerKind::Timer                                               ? 5
		      : r.trigger.kind == TriggerKind::Reward                                              ? 6
		      : (r.trigger.kind == TriggerKind::Lifecycle || r.trigger.kind == TriggerKind::Media) ? 7
													   : 3;
	if (r.primary.kind == ActionKind::ViewerCounter)
		version = 13;
	if (r.condition)
		result["condition"] = r.condition->toJson();
	if (r.alternate)
		result["otherwise"] = encodeAction(*r.alternate);
	if (r.alternate || (r.condition && r.condition->terms.size() > 1)) {
		result["baseVersion"] = version;
		version = r.condition->terms.size() > 1 ? 9 : 8;
	}
	if (!r.onTrueThen.isEmpty() || !r.onFalseThen.isEmpty()) {
		result["previousVersion"] = version;
		if (!r.onTrueThen.isEmpty())
			result["then"] = encodeActions(r.onTrueThen);
		if (!r.onFalseThen.isEmpty())
			result["otherwiseThen"] = encodeActions(r.onFalseThen);
		version = ((!r.onTrueThen.isEmpty() && r.primary.kind == ActionKind::Timeline) ||
			   (!r.onFalseThen.isEmpty() && r.alternate && r.alternate->kind == ActionKind::Timeline))
				  ? 11
				  : 10;
	}
	if (!r.onTrueFailure.isEmpty() || !r.onFalseFailure.isEmpty()) {
		result["outcomeVersion"] = version;
		if (!r.onTrueFailure.isEmpty())
			result["onFailure"] = encodeActions(r.onTrueFailure);
		if (!r.onFalseFailure.isEmpty())
			result["otherwiseFailure"] = encodeActions(r.onFalseFailure);
		version = 12;
	}
	result["version"] = version;
	return result;
}
QString migratedId(const Trigger &t)
{
	static const QUuid ns("{ec0ab08c-bc70-5fd3-b20b-7412602ec3b6}");
	return QUuid::createUuidV5(ns, matchKey(t).toUtf8()).toString(QUuid::WithoutBraces);
}
} // namespace

bool RuleCollection::replace(const QJsonArray &records, const QList<QString> &ids)
{
	return replaceLegacy(records, ids, {});
}
bool RuleCollection::replaceLegacy(const QJsonArray &records, const QList<QString> &ids, const QByteArray &original)
{
	if (records.size() > capacity || (!ids.isEmpty() && ids.size() != records.size()))
		return false;
	QList<Rule> next;
	QSet<QString> keys, usedIds;
	for (qsizetype i = 0; i < records.size(); ++i) {
		auto decoded = migrateLegacyRule(records.at(i).toObject());
		if (!decoded)
			return false;
		const auto key = matchKey(decoded->trigger);
		const auto id = ids.isEmpty() || ids.at(i).isEmpty() ? migratedId(decoded->trigger) : ids.at(i);
		if (keys.contains(key) || usedIds.contains(id) || !validMediaUuid(id))
			return false;
		decoded->id = id;
		for (const auto &old : rules_)
			if (!ids.isEmpty() && old.id == id)
				for (auto it = old.legacyMetadata.begin(); it != old.legacyMetadata.end(); ++it)
					if (!decoded->legacyMetadata.contains(it.key()))
						decoded->legacyMetadata[it.key()] = it.value();
		// Validate the canonical representation before admitting it.
		if (!decodeFlat(encodeFlat(*decoded)))
			return false;
		keys.insert(key);
		usedIds.insert(id);
		next.append(*decoded);
	}
	const auto encoded = encodeEnvelope(next);
	// A previously valid near-limit legacy payload must remain active even
	// if migration overhead exceeds the ceiling. Preserve its original bytes
	// until the operator saves a smaller configuration.
	if (encoded.size() > 65536 && original.isEmpty())
		return false;
	preservedLegacy_ = encoded.size() > 65536 ? original : QByteArray{};
	records_ = records;
	rules_ = std::move(next);
	return true;
}
bool RuleCollection::load(const QByteArray &bytes)
{
	if (bytes.isEmpty())
		return replace({});
	if (bytes.size() > 65536)
		return false;
	const auto doc = QJsonDocument::fromJson(bytes);
	if (!doc.isObject())
		return false;
	const auto root = doc.object();
	if (root.isEmpty())
		return replace({});
	if (root.contains("rules")) {
		if (root.size() != 2 || !root["rules"].isArray())
			return false;
		const auto rows = root["rules"].toArray();
		if (root["version"] == 2)
			return replaceLegacy(rows, {}, bytes);
		if (root["version"] != 3 || rows.size() > capacity)
			return false;
		QList<Rule> next;
		QJsonArray records;
		QSet<QString> keys, ids;
		for (const auto row : rows) {
			const auto decoded = decodeFlat(row.toObject());
			if (!decoded)
				return false;
			const auto key = matchKey(decoded->trigger);
			if (keys.contains(key) || ids.contains(decoded->id))
				return false;
			keys.insert(key);
			ids.insert(decoded->id);
			records.append(editorRecord(*decoded));
			next.append(*decoded);
		}
		preservedLegacy_.clear();
		records_ = std::move(records);
		rules_ = std::move(next);
		return true;
	}
	if (root.contains("schema"))
		return false;
	return replaceLegacy({root}, {}, bytes);
}
QByteArray RuleCollection::serialize() const
{
	return preservedLegacy_.isEmpty() ? encodeEnvelope(rules_) : preservedLegacy_;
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
