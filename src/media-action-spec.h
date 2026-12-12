#pragma once
#include <QJsonObject>
#include <QUuid>
#include <cmath>

namespace MediaActionSpec {
inline constexpr int MaxPositionMs = 86400000;
inline bool validTarget(const QString &target)
{
	const auto id = target.mid(9);
	const QUuid uuid(id);
	return target.startsWith("media:v1:") && !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}
inline bool valid(const QJsonObject &action)
{
	if (!validTarget(action["target"].toString()))
		return false;
	const auto op = action["operation"].toString();
	if (op == "seek") {
		const auto position = action["positionMs"];
		const double ms = position.toDouble(-1);
		return position.isDouble() && std::isfinite(ms) && ms >= 0 && ms <= MaxPositionMs &&
		       ms == std::floor(ms);
	}
	return !action.contains("positionMs") && (op == "restart" || op == "stop" || op == "pause" || op == "resume");
}
} // namespace MediaActionSpec
