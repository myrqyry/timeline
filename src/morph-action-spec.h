#pragma once
#include <QJsonObject>
#include <cmath>

namespace MorphActionSpec {
inline bool validTarget(const QString &target)
{
	return target.startsWith("morph:v1:") && target.size() > 9 && target.size() <= 137 &&
	       !target.contains(QChar::Null);
}
inline bool valid(const QJsonObject &action)
{
	const auto duration = action["durationMs"];
	const auto ms = duration.toDouble(-1);
	const auto easing = action["easing"].toString();
	return validTarget(action["target"].toString()) && (action["look"] == "a" || action["look"] == "b") &&
	       duration.isDouble() && std::isfinite(ms) && ms == std::floor(ms) && ms >= 250 && ms <= 30000 &&
	       (easing == "linear" || easing == "ease-in" || easing == "ease-out" || easing == "ease-in-out");
}
} // namespace MorphActionSpec
