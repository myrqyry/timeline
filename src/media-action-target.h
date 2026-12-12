#pragma once
#include "media-action-spec.h"
#include "media-target.h"

namespace MediaActionTarget {
inline obs_source_t *resolve(const QString &target)
{
	if (!MediaActionSpec::validTarget(target))
		return nullptr;
	return MediaTarget::resolve({}, {target.mid(9), 0, true});
}
inline bool available(const QJsonObject &action, bool runtime)
{
	if (!MediaActionSpec::valid(action))
		return false;
	OBSSourceAutoRelease source(resolve(action["target"].toString()));
	if (!source)
		return false;
	if (runtime && action["operation"] == "seek") {
		const auto duration = obs_source_media_get_duration(source);
		return duration > 0 && action["positionMs"].toInt() <= duration;
	}
	return true;
}
} // namespace MediaActionTarget
