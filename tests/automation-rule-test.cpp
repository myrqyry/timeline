#include "automation-rule.h"
#include <QCoreApplication>
#include <cstdio>

using namespace AutomationRule;
int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	int failures = 0;
	auto check = [&](const char *label, bool ok) {
		std::printf("%s=%d\n", label, ok);
		failures += !ok;
	};
	const QJsonObject visibility{{"kind", "visibility"},
				     {"target", "scene-item:v1:owner:1:source"},
				     {"visible", true}};
	const QJsonObject counter{{"kind", "counter"}, {"name", "points"}, {"operation", "add"}, {"amount", 2}};
	const QJsonObject comparison{{"name", "points"}, {"op", ">="}, {"value", 1}};
	const QJsonObject timeline{{"kind", "timeline"}, {"path", "/tmp/look.json"}, {"busy", "fifo"}};
	auto base =
		QJsonObject{{"version", 1},  {"enabled", true},  {"platform", "twitch"},           {"channel", "room"},
			    {"user", "123"}, {"command", "!go"}, {"target", visibility["target"]}, {"visible", true}};
	auto with = [](QJsonObject r, int version, const QJsonObject &fields) {
		r["version"] = version;
		for (auto it = fields.begin(); it != fields.end(); ++it)
			r.insert(it.key(), it.value());
		return r;
	};
	const auto v2 = with(base, 2, timeline);
	const auto v3 = with(base, 3, counter);
	const auto v4 = with(v3, 4, {{"trigger", "hotkey"}, {"slot", 2}});
	const auto v5 = with(v3, 5, {{"trigger", "timer"}, {"timerName", "pulse"}, {"seconds", 3}});
	const auto v6 = with(v3, 6, {{"trigger", "reward"}, {"rewardId", "abc"}});
	const auto v7 = with(v3, 7, {{"trigger", "lifecycle"}, {"event", "streaming-started"}});
	const auto v8 = with(v3, 8, {{"baseVersion", 3}, {"condition", comparison}, {"otherwise", visibility}});
	const auto v9 = with(
		v8, 9, {{"condition", QJsonObject{{"mode", "any"}, {"terms", QJsonArray{comparison, comparison}}}}});
	const auto v10 = with(
		v9, 10,
		{{"previousVersion", 9}, {"then", QJsonArray{visibility}}, {"otherwiseThen", QJsonArray{counter}}});
	const auto v11 = with(v2, 11, {{"previousVersion", 2}, {"then", QJsonArray{counter}}});
	const auto v12 = with(v11, 12, {{"outcomeVersion", 11}, {"onFailure", QJsonArray{visibility}}});
	const QJsonObject v13{{"version", 13},     {"enabled", true},          {"platform", "kick"},
			      {"channel", "room"}, {"trigger", "viewer-chat"}, {"kind", "viewer-counter"},
			      {"name", "points"},  {"operation", "add"},       {"amount", 2},
			      {"command", "!go"}};
	const QList<QJsonObject> fixtures{base, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13};
	for (int i = 0; i < fixtures.size(); ++i) {
		const auto rule = migrateLegacyRule(fixtures.at(i));
		check(qPrintable(QString("legacy_%1").arg(i + 1)), rule.has_value());
	}
	const auto branch = migrateLegacyRule(v10);
	check("branch_chain", branch && branch->condition && branch->condition->terms.size() == 2 &&
				      branch->condition->mode == ConditionMode::Any &&
				      branch->primary.kind == ActionKind::Counter && branch->alternate &&
				      branch->alternate->kind == ActionKind::Visibility &&
				      branch->onTrueThen.size() == 1 && branch->onFalseThen.size() == 1);
	const auto outcome = migrateLegacyRule(v12);
	check("timeline_outcome", outcome && outcome->primary.kind == ActionKind::Timeline && outcome->primary.fifo &&
					  outcome->onTrueThen.size() == 1 && outcome->onTrueFailure.size() == 1);
	const auto viewer = migrateLegacyRule(v13);
	check("viewer_isolated", viewer && viewer->trigger.kind == TriggerKind::ViewerChat &&
					 viewer->primary.kind == ActionKind::ViewerCounter && !viewer->condition &&
					 !viewer->alternate);
	check("unknown_version", !migrateLegacyRule(with(v12, 99, {})));
	check("invalid_wrapper", !migrateLegacyRule(with(v12, 12, {{"outcomeVersion", 13}})));
	check("viewer_followup_refused", !migrateLegacyRule(with(v13, 13, {{"then", QJsonArray{visibility}}})));
	check("v1_malformed_kind_refused", !migrateLegacyRule(with(base, 1, {{"kind", "timeline"}})));
	return failures ? 1 : 0;
}
