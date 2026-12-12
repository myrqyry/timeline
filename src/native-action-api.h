#pragma once

#include <QJsonObject>

class ProductionMorph;
namespace NativeActionApi {
// GUI-thread-only, called only when the current scene collection is ready.
// Responses are deliberately bounded; no arbitrary code or settings access.
QJsonObject dispatch(const QJsonObject &request, const QString &collection, ProductionMorph *morph = nullptr);
} // namespace NativeActionApi
