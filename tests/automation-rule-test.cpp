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
	RuleCollection collection;
	auto extended = base;
	extended["futureMetadata"] = QJsonObject{{"label", "keep"}};
	const QJsonArray records{extended, v13, v4, v5, v6, v7};
	check("collection_load", collection.replace(records));
	check("legacy_metadata_retained", collection.records() == records);
	check("typed_order", collection.rules().size() == records.size() &&
				     collection.rules().at(2).trigger.kind == TriggerKind::Hotkey);
	const auto chat = collection.matchSocial("twitch", "room", false, "123", "!go");
	check("exact_chat", chat.action == 0 && chat.viewer == -1);
	const auto points = collection.matchSocial("kick", "room", false, "7", "!go");
	check("viewer_chat", points.action == -1 && points.viewer == 1);
	check("wrong_actor", collection.matchSocial("twitch", "room", false, "wrong", "!go").action == -1);
	check("wrong_channel", collection.matchSocial("twitch", "other", false, "123", "!go").action == -1);
	check("wrong_command", collection.matchSocial("twitch", "room", false, "123", "!GO").action == -1);
	check("reward", collection.matchSocial("twitch", "room", true, "7", "abc").action == 4);
	check("duplicate_refused_transactionally",
	      !collection.replace({base, base}) && collection.records() == records);
	check("bad_version_refused_transactionally",
	      !collection.replace({base, with(v13, 99, {})}) && collection.records() == records);
	auto disabled = base;
	disabled["enabled"] = false;
	auto sameRoomViewer = v13;
	sameRoomViewer["platform"] = "twitch";
	check("coexisting_viewer_and_action",
	      collection.replace({base, sameRoomViewer}) &&
		      collection.matchSocial("twitch", "room", false, "123", "!go").action == 0 &&
		      collection.matchSocial("twitch", "room", false, "123", "!go").viewer == 1);
	check("disabled_not_matched",
	      collection.replace({disabled}) &&
		      collection.matchSocial("twitch", "room", false, "123", "!go").action == -1);
	check("clear_replaces_both",
	      collection.replace({}) && collection.records().isEmpty() && collection.rules().isEmpty());
	const QJsonObject filter{{"kind", "filter"}, {"target", "filter:v1:owner:effect"}, {"visible", false}};
	const auto filterRule = with(base, 3, filter);
	const auto direct = migrateLegacyRule(filterRule);
	check("filter_direct", direct && direct->primary.kind == ActionKind::Filter &&
				       direct->primary.target == "filter:v1:owner:effect" && !direct->primary.visible);
	const auto filterBranch = migrateLegacyRule(with(v8, 8, {{"otherwise", filter}}));
	check("filter_alternate",
	      filterBranch && filterBranch->alternate && filterBranch->alternate->kind == ActionKind::Filter);
	const auto filterChain = migrateLegacyRule(with(v10, 10, {{"then", QJsonArray{filter}}}));
	check("filter_followup", filterChain && filterChain->onTrueThen.first().kind == ActionKind::Filter);
	const auto filterFailure = migrateLegacyRule(with(v12, 12, {{"onFailure", QJsonArray{filter}}}));
	check("filter_failure", filterFailure && filterFailure->onTrueFailure.first().kind == ActionKind::Filter);
	check("filter_wrong_domain", !migrateLegacyRule(with(filterRule, 3, {{"target", base["target"]}})));
	check("filter_inexact", !migrateLegacyRule(with(filterRule, 3, {{"target", "filter:v1:owner"}})));
	check("filter_wrong_value_type", !migrateLegacyRule(with(filterRule, 3, {{"visible", 1}})));
	check("filter_v1_refused", !migrateLegacyRule(with(base, 1, filter)));
	const QJsonObject parameter{{"version", 1}, {"sourceUuid", "owner"}, {"filterUuid", "effect"},
				    {"domain", ""}, {"key", "gain"},         {"type", "float"},
				    {"value", 0.5}};
	const QJsonObject paramAction{{"kind", "parameter"}, {"parameter", parameter}};
	const auto directParam = migrateLegacyRule(with(base, 3, paramAction));
	check("parameter_direct", directParam && directParam->primary.kind == ActionKind::Parameter &&
					  directParam->primary.parameter == parameter);
	const auto paramBranch = migrateLegacyRule(with(v8, 8, {{"otherwise", paramAction}}));
	check("parameter_alternate",
	      paramBranch && paramBranch->alternate && paramBranch->alternate->kind == ActionKind::Parameter);
	const auto paramChain = migrateLegacyRule(with(v10, 10, {{"then", QJsonArray{paramAction}}}));
	check("parameter_followup", paramChain && paramChain->onTrueThen.first().parameter == parameter);
	const auto paramRecovery = migrateLegacyRule(with(v12, 12, {{"onFailure", QJsonArray{paramAction}}}));
	check("parameter_recovery", paramRecovery && paramRecovery->onTrueFailure.first().parameter == parameter);
	auto invalidParam = parameter;
	invalidParam["type"] = "int";
	check("parameter_fractional_int_refused",
	      !migrateLegacyRule(with(base, 3, {{"kind", "parameter"}, {"parameter", invalidParam}})));
	invalidParam = parameter;
	invalidParam["domain"] = "mixer";
	check("parameter_filter_mixer_refused",
	      !migrateLegacyRule(with(base, 3, {{"kind", "parameter"}, {"parameter", invalidParam}})));
	invalidParam = parameter;
	invalidParam["type"] = "text";
	invalidParam["value"] = QString(513, 'x');
	check("parameter_oversize_text_refused",
	      !migrateLegacyRule(with(base, 3, {{"kind", "parameter"}, {"parameter", invalidParam}})));
	const QJsonObject scene{{"kind", "scene"}, {"target", "scene:v1:aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"}};
	const auto sceneRule = migrateLegacyRule(with(base, 3, scene));
	check("scene_direct", sceneRule && sceneRule->primary.kind == ActionKind::Scene &&
				      sceneRule->primary.target == scene["target"].toString());
	const auto sceneBranch = migrateLegacyRule(with(v8, 8, {{"otherwise", scene}}));
	check("scene_alternate",
	      sceneBranch && sceneBranch->alternate && sceneBranch->alternate->kind == ActionKind::Scene);
	const auto sceneChain = migrateLegacyRule(with(v10, 10, {{"then", QJsonArray{scene}}}));
	check("scene_followup", sceneChain && sceneChain->onTrueThen.first().kind == ActionKind::Scene);
	const auto sceneRecovery = migrateLegacyRule(with(v12, 12, {{"onFailure", QJsonArray{scene}}}));
	check("scene_recovery", sceneRecovery && sceneRecovery->onTrueFailure.first().kind == ActionKind::Scene);
	check("scene_name_refused", !migrateLegacyRule(with(base, 3, {{"kind", "scene"}, {"target", "Main"}})));
	check("scene_item_refused", !migrateLegacyRule(with(base, 3, {{"kind", "scene"}, {"target", base["target"]}})));
	check("scene_null_uuid_refused",
	      !migrateLegacyRule(
		      with(base, 3, {{"kind", "scene"}, {"target", "scene:v1:00000000-0000-0000-0000-000000000000"}})));
	const QJsonObject media{{"kind", "media"},
				{"target", "media:v1:aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"},
				{"operation", "seek"},
				{"positionMs", 1250}};
	const auto mediaRule = migrateLegacyRule(with(base, 3, media));
	check("media_direct", mediaRule && mediaRule->primary.kind == ActionKind::Media &&
				      mediaRule->primary.operation == "seek" && mediaRule->primary.positionMs == 1250);
	const auto mediaBranch = migrateLegacyRule(with(v8, 8, {{"otherwise", media}}));
	check("media_alternate",
	      mediaBranch && mediaBranch->alternate && mediaBranch->alternate->kind == ActionKind::Media);
	const auto mediaChain = migrateLegacyRule(with(v10, 10, {{"then", QJsonArray{media}}}));
	check("media_followup", mediaChain && mediaChain->onTrueThen.first().kind == ActionKind::Media);
	const auto mediaRecovery = migrateLegacyRule(with(v12, 12, {{"onFailure", QJsonArray{media}}}));
	check("media_recovery", mediaRecovery && mediaRecovery->onTrueFailure.first().kind == ActionKind::Media);
	auto invalidMedia = media;
	invalidMedia["positionMs"] = -1;
	check("media_negative_refused", !migrateLegacyRule(with(base, 3, invalidMedia)));
	invalidMedia["positionMs"] = 1.5;
	check("media_fractional_refused", !migrateLegacyRule(with(base, 3, invalidMedia)));
	invalidMedia["positionMs"] = 86400001;
	check("media_oversize_refused", !migrateLegacyRule(with(base, 3, invalidMedia)));
	invalidMedia = media;
	invalidMedia["operation"] = "arbitrary";
	check("media_unknown_operation_refused", !migrateLegacyRule(with(base, 3, invalidMedia)));
	invalidMedia = media;
	invalidMedia["target"] = "Media source";
	check("media_name_refused", !migrateLegacyRule(with(base, 3, invalidMedia)));
	for (const auto *op : {"restart", "pause", "resume", "stop"}) {
		auto action = media;
		action["operation"] = op;
		action.remove("positionMs");
		check(op, migrateLegacyRule(with(base, 3, action)).has_value());
	}
	const QJsonObject morph{{"kind", "morph"},
				{"target", "morph:v1:instrument"},
				{"look", "a"},
				{"durationMs", 1500},
				{"easing", "ease-in-out"}};
	const auto morphRule = migrateLegacyRule(with(base, 3, morph));
	check("morph_direct", morphRule && morphRule->primary.kind == ActionKind::Morph &&
				      morphRule->primary.look == "a" && morphRule->primary.durationMs == 1500);
	const auto morphBranch = migrateLegacyRule(with(v8, 8, {{"otherwise", morph}}));
	check("morph_alternate",
	      morphBranch && morphBranch->alternate && morphBranch->alternate->kind == ActionKind::Morph);
	const auto morphChain = migrateLegacyRule(with(v10, 10, {{"then", QJsonArray{morph}}}));
	check("morph_followup", morphChain && morphChain->onTrueThen.first().kind == ActionKind::Morph);
	const auto morphRecovery = migrateLegacyRule(with(v12, 12, {{"onFailure", QJsonArray{morph}}}));
	check("morph_recovery", morphRecovery && morphRecovery->onTrueFailure.first().kind == ActionKind::Morph);
	for (const auto &bad : QList<QJsonObject>{{{"target", "instrument"}},
						  {{"look", "c"}},
						  {{"durationMs", 249}},
						  {{"durationMs", 30001}},
						  {{"durationMs", 1500.5}},
						  {{"easing", "unknown"}}}) {
		auto invalid = morph;
		for (auto it = bad.begin(); it != bad.end(); ++it)
			invalid[it.key()] = it.value();
		check("invalid_morph", !migrateLegacyRule(with(base, 3, invalid)));
	}
	return failures ? 1 : 0;
}
