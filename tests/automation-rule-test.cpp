#include "automation-rule.h"
#include "visual-event-input.h"
#include <QCoreApplication>
#include <QJsonDocument>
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
	const auto collectionBytes = collection.serialize();
	check("legacy_metadata_retained",
	      collection.rules().first().legacyMetadata["futureMetadata"] == extended["futureMetadata"]);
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
	      !collection.replace({base, base}) && collection.serialize() == collectionBytes);
	check("bad_version_refused_transactionally",
	      !collection.replace({base, with(v13, 99, {})}) && collection.serialize() == collectionBytes);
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
	check("clear_replaces_both", collection.replace({}) && collection.rules().isEmpty());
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
	// Every historical rule must migrate into the flat envelope and reload
	// with the same trigger, condition and action semantics and identity.
	for (int i = 0; i < fixtures.size(); ++i) {
		RuleCollection migrated, loaded;
		const auto bytes = QJsonDocument(fixtures.at(i)).toJson(QJsonDocument::Compact);
		const bool ok = migrated.load(bytes);
		const auto flat = QJsonDocument::fromJson(migrated.serialize()).object();
		const auto row = flat["rules"].toArray().at(0).toObject();
		const bool roundtrip =
			ok && flat["version"] == 3 && row["schema"] == 2 && !row["id"].toString().isEmpty() &&
			row["trigger"].isObject() && row["actions"].isObject() && !row.contains("previousVersion") &&
			loaded.load(migrated.serialize()) && loaded.serialize() == migrated.serialize() &&
			loaded.rules().first().id == migrated.rules().first().id &&
			matchKey(loaded.rules().first().trigger) == matchKey(migrated.rules().first().trigger);
		check(qPrintable(QString("flat_roundtrip_%1").arg(i + 1)), roundtrip);
	}
	RuleCollection flat;
	check("legacy_envelope_migrates",
	      flat.load(QJsonDocument(QJsonObject{{"version", 2}, {"rules", records}}).toJson()));
	const auto canonical = flat.serialize();
	auto root = QJsonDocument::fromJson(canonical).object();
	auto rows = root["rules"].toArray();
	auto first = rows.first().toObject();
	const auto stable = first["id"].toString();
	auto invalid = first;
	invalid["schema"] = 99;
	rows.replace(0, invalid);
	root["rules"] = rows;
	check("unknown_flat_schema_atomic", !flat.load(QJsonDocument(root).toJson()) && flat.serialize() == canonical);
	invalid = first;
	invalid["unexpected"] = true;
	rows.replace(0, invalid);
	root["rules"] = rows;
	check("unknown_flat_field_atomic", !flat.load(QJsonDocument(root).toJson()) && flat.serialize() == canonical);
	rows = QJsonDocument::fromJson(canonical).object()["rules"].toArray();
	auto duplicate = rows.at(1).toObject();
	duplicate["id"] = stable;
	rows.replace(1, duplicate);
	root["rules"] = rows;
	check("duplicate_flat_id_atomic", !flat.load(QJsonDocument(root).toJson()) && flat.serialize() == canonical);
	auto edited = base;
	edited["command"] = "!changed";
	check("stable_id_on_edit", flat.replace({edited}, {stable}) && flat.rules().first().id == stable);
	check("unknown_payload_refused", !flat.load("{not JSON") && flat.rules().first().id == stable);
	check("oversize_refused", !flat.load(QByteArray(65537, 'x')) && flat.rules().first().id == stable);
	check("metadata_survives_edit",
	      flat.rules().first().legacyMetadata["futureMetadata"] == extended["futureMetadata"]);
	RuleCollection reloaded;
	check("metadata_survives_flat_reload",
	      reloaded.load(flat.serialize()) &&
		      reloaded.rules().first().legacyMetadata["futureMetadata"] == extended["futureMetadata"]);
	check("legacy_load_does_not_inherit_metadata",
	      reloaded.load(QJsonDocument(base).toJson()) && reloaded.rules().first().legacyMetadata.isEmpty());
	// Legacy data at the byte limit remains operable if the new envelope
	// would grow beyond it. Ordinary edits must fit the new format.
	auto large = base;
	large["opaque"] = QString(65200, 'x');
	auto oldBytes = QJsonDocument(large).toJson(QJsonDocument::Compact);
	large["opaque"] = QString(65200 + (65536 - oldBytes.size()), 'x');
	oldBytes = QJsonDocument(large).toJson(QJsonDocument::Compact);
	RuleCollection nearLimit;
	check("near_limit_legacy_kept",
	      oldBytes.size() == 65536 && nearLimit.load(oldBytes) && nearLimit.serialize() == oldBytes &&
		      nearLimit.matchSocial("twitch", "room", false, "123", "!go").action == 0);
	check("new_oversize_replacement_refused", !nearLimit.replace({large}) && nearLimit.serialize() == oldBytes);
	check("near_limit_explicit_smaller_replacement",
	      nearLimit.replace({base}) && QJsonDocument::fromJson(nearLimit.serialize()).object()["version"] == 3);
	auto roundTrip = [&](const QJsonObject &legacy, const QJsonObject &expectedAction) {
		RuleCollection a, b, c;
		if (!a.load(QJsonDocument(legacy).toJson()))
			return false;
		const auto saved = a.serialize();
		const auto row = QJsonDocument::fromJson(saved).object()["rules"].toArray().at(0).toObject();
		return row["actions"].toObject()["primary"] == expectedAction && b.load(saved) &&
		       c.replaceTyped(b.rules()) && c.serialize() == saved;
	};
	check("flat_filter_typed_roundtrip", roundTrip(filterRule, filter));
	check("flat_parameter_typed_roundtrip", roundTrip(with(base, 3, paramAction), paramAction));
	check("flat_scene_typed_roundtrip", roundTrip(with(base, 3, scene), scene));
	check("flat_media_typed_roundtrip", roundTrip(with(base, 3, media), media));
	check("flat_morph_typed_roundtrip", roundTrip(with(base, 3, morph), morph));
	const auto mediaTrigger = with(v7, 7,
				       {{"trigger", "media"},
					{"event", "media-ended"},
					{"mediaSource", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"}});
	check("flat_media_trigger_typed_roundtrip", roundTrip(mediaTrigger, counter));
	auto rewardViewer = v13;
	rewardViewer.remove("command");
	rewardViewer["trigger"] = "reward";
	rewardViewer["rewardId"] = "reward-id";
	check("flat_viewer_reward_typed_roundtrip", roundTrip(rewardViewer, QJsonObject{{"kind", "viewer-counter"},
											{"name", "points"},
											{"operation", "add"},
											{"amount", 2}}));
	// A later schema in a legacy envelope must not be interpreted as a
	// historical rule just because it also happens to contain valid fields.
	auto tagged = base;
	tagged["schema"] = 99;
	check("legacy_unknown_schema_refused",
	      !nearLimit.load(QJsonDocument(QJsonObject{{"version", 2}, {"rules", QJsonArray{tagged}}}).toJson()));
	RuleCollection typedDrafts;
	auto draft = *migrateLegacyRule(v10);
	draft.id = "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa";
	check("typed_draft_admitted", typedDrafts.replaceTyped({draft}));
	const auto typedBytes = typedDrafts.serialize();
	auto invalidDraft = draft;
	invalidDraft.trigger.kind = TriggerKind::ViewerChat;
	check("typed_viewer_cannot_execute_native_action",
	      !typedDrafts.replaceTyped({invalidDraft}) && typedDrafts.serialize() == typedBytes);
	invalidDraft = draft;
	invalidDraft.condition.reset();
	check("typed_alternate_requires_condition", !typedDrafts.replaceTyped({invalidDraft}));
	invalidDraft = draft;
	invalidDraft.onTrueFailure = {draft.primary};
	check("typed_recovery_requires_sequence", !typedDrafts.replaceTyped({invalidDraft}));
	invalidDraft = draft;
	invalidDraft.primary.kind = static_cast<ActionKind>(999);
	check("typed_unknown_action_refused", !typedDrafts.replaceTyped({invalidDraft}));
	invalidDraft = draft;
	invalidDraft.condition->mode = static_cast<ConditionMode>(999);
	check("typed_unknown_condition_mode_refused", !typedDrafts.replaceTyped({invalidDraft}));
	draft.trigger.command = "!edited";
	check("typed_edit_id_retained",
	      typedDrafts.replaceTyped({draft}) && typedDrafts.rules().first().id == draft.id);
	auto visual = draft;
	visual.trigger.kind = TriggerKind::Visual;
	visual.trigger.watcherId = "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa";
	visual.trigger.event = "matched";
	RuleCollection visualRules, roundtripVisual;
	check("visual_typed_roundtrip",
	      visualRules.replaceTyped({visual}) && roundtripVisual.load(visualRules.serialize()) &&
		      roundtripVisual.rules().first().trigger.watcherId == visual.trigger.watcherId);
	check("visual_match_key", matchKey(visual.trigger) == "visual:aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa:matched");
	visual.trigger.event = "unknown";
	check("visual_invalid_edge", !visualRules.replaceTyped({visual}));
	using namespace VisualEventInput;
	const QString id = "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa", epoch = "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb";
	auto snapshot = [&](int seq, int first, const QString &e = QString()) {
		QJsonArray events;
		for (int i = first; i <= seq; ++i)
			events.append(QJsonObject{{"sequence", QString::number(i)},
						  {"watcher_id", id},
						  {"edge", "matched"},
						  {"score", 1},
						  {"age_ms", 50}});
		return QJsonObject{{"version", 1},
				   {"available", true},
				   {"armed", true},
				   {"epoch", e.isEmpty() ? epoch : e},
				   {"sequence", QString::number(seq)},
				   {"watchers", QJsonArray{QJsonObject{{"id", id},
								       {"name", "Test"},
								       {"source_uuid", id},
								       {"mode", "color"},
								       {"armed", true},
								       {"state", "matched"},
								       {"score", 1}}}},
				   {"events", events}};
	};
	Cursor cursor;
	check("visual_baseline", cursor.consume(parse(snapshot(2, 1))).isEmpty());
	check("visual_new_edge", cursor.consume(parse(snapshot(3, 1))).size() == 1);
	check("visual_duplicate", cursor.consume(parse(snapshot(3, 1))).isEmpty());
	check("visual_gap", cursor.consume(parse(snapshot(40, 9))).isEmpty());
	check("visual_after_gap", cursor.consume(parse(snapshot(41, 10))).size() == 1);
	check("visual_epoch_change",
	      cursor.consume(parse(snapshot(2, 1, "cccccccc-cccc-cccc-cccc-cccccccccccc"))).isEmpty());
	auto malformed = snapshot(3, 1);
	malformed["sequence"] = "03";
	check("visual_malformed", !parse(malformed));
	cursor.consume({});
	check("visual_reconnect_baseline", cursor.consume(parse(snapshot(5, 1))).isEmpty());
	check("visual_rewind_refused",
	      cursor.consume(parse(snapshot(4, 1))).isEmpty() && cursor.consume(parse(snapshot(5, 1))).isEmpty());
	auto stale = snapshot(6, 1);
	auto staleEvents = stale["events"].toArray();
	auto last = staleEvents.last().toObject();
	last["age_ms"] = 1501;
	staleEvents.replace(staleEvents.size() - 1, last);
	stale["events"] = staleEvents;
	check("visual_stale_edge_skipped", cursor.consume(parse(stale)).isEmpty());
	auto current = parse(snapshot(7, 1));
	auto fresh = cursor.consume(current);
	check("visual_current_edge", fresh.size() == 1 && stillCurrent(*current, fresh.first()));
	check("visual_recheck_superseded", fresh.size() == 1 && !stillCurrent(*parse(snapshot(8, 1)), fresh.first()));
	check("visual_recheck_epoch",
	      fresh.size() == 1 &&
		      !stillCurrent(*parse(snapshot(7, 1, "cccccccc-cccc-cccc-cccc-cccccccccccc")), fresh.first()));
	auto missing = snapshot(7, 1);
	missing["watchers"] = QJsonArray{};
	check("visual_missing_watcher_rejected", !parse(missing));
	auto duplicateVisual = snapshot(7, 1);
	auto visualRows = duplicateVisual["watchers"].toArray();
	visualRows.append(visualRows.first());
	duplicateVisual["watchers"] = visualRows;
	check("visual_duplicateVisual_watcher_rejected", !parse(duplicateVisual));
	auto oldVisual = with(v7, 7, {{"trigger", "visual"}, {"watcherId", id}, {"event", "matched"}});
	check("visual_not_legacy_trigger", !migrateLegacyRule(oldVisual));
	return failures ? 1 : 0;
}
