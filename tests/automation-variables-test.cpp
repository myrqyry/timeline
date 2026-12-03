#include "automation-variables.h"
#include <QCoreApplication>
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
	return failed ? 1 : 0;
}
