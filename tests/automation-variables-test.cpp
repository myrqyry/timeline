#include "automation-variables.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <cstdio>
int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	int failed = 0;
	auto check = [&](const char *label, bool pass) {
		std::printf("%s=%d\n", label, pass);
		if (!pass)
			++failed;
	};
	AutomationVariables v;
	auto condition = [](const char *op, int n) {
		return QJsonObject{{"name", "points"}, {"op", op}, {"value", n}};
	};
	check("missing_not_equal_fails", !v.matches(condition("!=", 1)));
	check("missing_indeterminate", !v.evaluate(condition("==", 0)).has_value());
	check("add_initializes", v.update("points", "add", 2) && v.matches(condition("==", 2)));
	check("false_distinct", v.evaluate(condition("==", 1)) == std::optional<bool>(false));
	check("negative_add", v.update("points", "add", -1) && v.matches(condition("==", 1)));
	check("comparisons", v.matches(condition(">", 0)) && v.matches(condition(">=", 1)) &&
				     v.matches(condition("<", 2)) && v.matches(condition("<=", 1)) &&
				     v.matches(condition("!=", 2)));
	auto group = [&](const char *mode, const QJsonArray &terms) {
		return QJsonObject{{"mode", mode}, {"terms", terms}};
	};
	check("compound_all_true",
	      v.evaluate(group("all", {condition(">=", 1), condition("<", 2)})) == std::optional<bool>(true));
	check("compound_all_false",
	      v.evaluate(group("all", {condition(">=", 1), condition(">", 2)})) == std::optional<bool>(false));
	check("compound_any_true",
	      v.evaluate(group("any", {condition(">", 2), condition("==", 1)})) == std::optional<bool>(true));
	check("compound_any_false",
	      v.evaluate(group("any", {condition(">", 2), condition("==", 3)})) == std::optional<bool>(false));
	auto missing = condition("==", 0);
	missing["name"] = "missing";
	check("compound_missing_all", !v.evaluate(group("all", {condition(">", 2), missing})).has_value());
	check("compound_missing_any", !v.evaluate(group("any", {condition("==", 1), missing})).has_value());
	check("compound_nested_refused",
	      !v.evaluate(group("all", {condition("==", 1), group("any", {condition("==", 1), condition("==", 2)})}))
		       .has_value());
	check("compound_empty_refused", !AutomationVariables::validCondition(group("all", {})));
	check("compound_one_refused", !AutomationVariables::validCondition(group("all", {condition("==", 1)})));
	check("compound_overlimit", !AutomationVariables::validCondition(
					    group("any", {condition("==", 1), condition("==", 1), condition("==", 1),
							  condition("==", 1), condition("==", 1)})));
	check("set", v.update("points", "set", AutomationVariables::limit));
	check("overflow_refused",
	      !v.update("points", "add", 1) && v.matches(condition("==", AutomationVariables::limit)));
	check("invalid_value_refused", !v.update("points", "set", 1.5) && !v.update("points", "set", true));
	check("invalid_name_refused", !v.update("bad name", "set", 1));
	AutomationVariables copy;
	copy.load(v.serialize());
	check("round_trip", copy.matches(condition("==", AutomationVariables::limit)));
	const QByteArray invalid = "{\"version\":1,\"values\":{\"points\":true}}";
	copy.load(invalid);
	check("invalid_preserved", !copy.valid() && copy.serialize() == invalid && !copy.update("points", "set", 1) &&
					   !copy.matches(condition("!=", 0)));
	check("invalid_indeterminate", !copy.evaluate(condition("==", 0)).has_value());
	copy.load({});
	check("collection_reset", copy.valid() && copy.values().isEmpty());
	bool filled = true;
	for (int i = 0; i < AutomationVariables::capacity; ++i)
		filled &= copy.update(QString("n%1").arg(i), "set", i);
	check("capacity", filled && !copy.update("overflow", "set", 0) && copy.update("n0", "set", 5));
	ViewerCounters viewers;
	check("viewer_distinct_identity",
	      viewers.update("twitch", "room", "points", "7", "alice", "add", 5) &&
	      viewers.update("twitch", "room", "points", "8", "bob", "add", 10) &&
	      viewers.update("twitch", "room", "points", "7", "alice2", "add", 2) &&
	      viewers.ranking("twitch/room/points") == QStringList{"bob [8] = 10", "alice2 [7] = 7"});
	check("viewer_platform_room_metric_isolation",
	      viewers.update("kick", "room", "points", "7", "alice", "set", 99) &&
	      viewers.update("twitch", "other", "points", "7", "alice", "set", 55) &&
	      viewers.update("twitch", "room", "wins", "7", "alice", "set", 3) &&
	      viewers.groups().size() == 4 &&
	      viewers.ranking("twitch/room/points").size() == 2);
	check("viewer_bad_identity_and_type",
	      !viewers.update("twitch", "room", "points", "", "alice", "add", 2) &&
	      !viewers.update("twitch", "room", "points", "7/8", "alice", "add", 2) &&
	      !viewers.update("twitch", "room", "points", "7", "alice", "add", 1.5) &&
	      !viewers.update("twitch", "room", "points", "7", "alice", "add", true));
	check("viewer_overflow_no_mutation",
	      viewers.update("twitch", "room", "wins", "7", "alice", "set", AutomationVariables::limit) &&
	      !viewers.update("twitch", "room", "wins", "7", "alice", "add", 1) &&
	      viewers.ranking("twitch/room/wins") == QStringList{"alice [7] = 1000000000"});
	ViewerCounters restored;
	restored.load(viewers.serialize());
	check("viewer_persistence", restored.valid() && restored.groups() == viewers.groups() &&
	      restored.ranking("twitch/room/points") == viewers.ranking("twitch/room/points"));
	const QByteArray corrupt = R"({"version":1,"entries":{"twitch/room/points/7":{"value":true,"username":"alice"}}})";
	restored.load(corrupt);
	check("viewer_corrupt_preserved", !restored.valid() && restored.serialize() == corrupt &&
	      !restored.update("twitch", "room", "points", "7", "alice", "add", 1));
	restored.load({});
	check("viewer_collection_reset", restored.valid() && restored.groups().isEmpty());
	bool viewersFilled = true;
	for (int i = 0; i < ViewerCounters::capacity; ++i)
		viewersFilled &= restored.update("twitch", "room", "points", QString::number(i), "", "set", i);
	check("viewer_capacity_and_top_limit", viewersFilled &&
	      !restored.update("twitch", "room", "points", "overflow", "", "set", 1) &&
	      restored.update("twitch", "room", "points", "0", "", "add", 1) &&
	      restored.ranking("twitch/room/points").size() == 50);
	return failed ? 1 : 0;
}
