#include "native-action-api.h"
#include "macro-parameter.h"
#include "filter-target.h"
#include "scene-item-target.h"
#include <QJsonArray>
#include <cmath>

namespace NativeActionApi {
namespace {
QJsonObject error(const char *reason)
{
	return {{"ok", false}, {"error", reason}};
}
QJsonObject value(const QJsonValue &result)
{
	return {{"ok", true}, {"value", result}};
}
} // namespace
QJsonObject dispatch(const QJsonObject &request, const QString &collection)
{
	const auto action = request["action"].toString();
	if (action == "describe")
		return {{"ok", true},
			{"version", 1},
			{"actions",
			 QJsonArray{"scene-item.visibility.get", "scene-item.visibility.set", "transform.get",
				    "transform.set", "filter.enabled.get", "filter.enabled.set"}}};
	if (collection.isEmpty() || !request["collection"].isString() || request["collection"].toString() != collection)
		return error("collection-mismatch");
	const auto target = request["target"].toString();
	if (target.isEmpty() || target.size() > 256 || target.contains(QChar::Null))
		return error("invalid-target");
	if (action == "filter.enabled.get" || action == "filter.enabled.set") {
		if (!FilterTarget::isExplicit(target))
			return error("invalid-target");
		const bool write = action.endsWith(".set");
		if (write && !request["value"].isBool())
			return error("invalid-value");
		OBSSourceAutoRelease filter(FilterTarget::resolve(target));
		if (!filter)
			return error("target-unavailable");
		if (write)
			obs_source_set_enabled(filter, request["value"].toBool());
		const bool observed = obs_source_enabled(filter);
		if (write && observed != request["value"].toBool())
			return error("readback-mismatch");
		return value(observed);
	}
	if (!SceneItemTarget::isExplicit(target))
		return error("invalid-target");
	if (action == "scene-item.visibility.get" || action == "scene-item.visibility.set") {
		const bool write = action.endsWith(".set");
		if (write && !request["value"].isBool())
			return error("invalid-value");
		bool observed = false;
		const bool found = SceneItemTarget::withExact(target, [&](obs_sceneitem_t *item) {
			if (write)
				obs_sceneitem_set_visible(item, request["value"].toBool());
			observed = obs_sceneitem_visible(item);
		});
		if (!found)
			return error("target-unavailable");
		if (write && observed != request["value"].toBool())
			return error("readback-mismatch");
		return value(observed);
	}
	if (action == "transform.get" || action == "transform.set") {
		const auto key = request["key"].toString();
		MacroParameterBinding binding{target, {}, key, MacroParameterType::Float, "transform"};
		const auto spec = MacroParameter::describe(binding);
		if (!spec)
			return error("unsupported-parameter");
		const bool write = action.endsWith(".set");
		if (write) {
			const auto requested = request["value"];
			const double number = requested.toDouble();
			if (!requested.isDouble() || !std::isfinite(number) || number < spec->min || number > spec->max)
				return error("invalid-value");
			if (!MacroParameter::write(binding, number))
				return error("target-unavailable");
		}
		const auto observed = MacroParameter::read(binding);
		if (!observed)
			return error("target-unavailable");
		if (write &&
		    std::abs(*observed - spec->valueAt(spec->indexOf(request["value"].toDouble()))) > spec->step * 0.01)
			return error("readback-mismatch");
		return value(*observed);
	}
	return error("unknown-action");
}
} // namespace NativeActionApi
