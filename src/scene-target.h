#pragma once

#include <obs-frontend-api.h>
#include <QString>
#include <QUuid>

namespace SceneTarget {
inline QString encode(obs_source_t *scene)
{
	return scene ? QStringLiteral("scene:v1:") + QString::fromUtf8(obs_source_get_uuid(scene)) : QString();
}
inline bool valid(const QString &target)
{
	const auto id = target.mid(9);
	const QUuid uuid(id);
	return target.startsWith("scene:v1:") && !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}
// Only frontend-listed scenes of the current collection are eligible.
// Caller owns the returned reference.
inline obs_source_t *resolve(const QString &target)
{
	if (!valid(target))
		return nullptr;
	obs_frontend_source_list scenes{};
	obs_frontend_get_scenes(&scenes);
	obs_source_t *result = nullptr;
	for (size_t i = 0; i < scenes.sources.num; ++i) {
		auto *scene = scenes.sources.array[i];
		if (scene && !obs_source_removed(scene) && encode(scene) == target) {
			result = obs_source_get_ref(scene);
			break;
		}
	}
	obs_frontend_source_list_free(&scenes);
	return result;
}
} // namespace SceneTarget
