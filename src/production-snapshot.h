#pragma once
#include "linked-control-targets.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <cmath>

namespace ProductionSnapshot {
struct Shape {
	QList<MacroParameter::DefinedValue> values;
	QList<MacroParameter::Spec> specs;
	QString signature;
};
struct Look {
	QString signature;
	QList<double> values;
	QString browser, browserHash;
	int opacity = 100;
};
inline QString hash(const QByteArray &bytes)
{
	return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
inline std::optional<Shape> captureShape(const MacroButton &macro)
{
	if (macro.links.isEmpty() || !MacroParameter::validLinks(macro.binding, macro.links))
		return {};
	QList<MacroParameterBinding> bindings{macro.binding};
	for (const auto &link : macro.links)
		bindings.append(link.binding);
	Shape out;
	QJsonArray identity;
	for (const auto &binding : bindings) {
		auto spec = MacroParameter::describe(binding);
		auto value = MacroParameter::read(binding);
		if (!spec || spec->steps() <= 0 || !value || !std::isfinite(*value) || *value < spec->min - 1e-6 ||
		    *value > spec->max + 1e-6)
			return {};
		out.values.append({binding, *value});
		out.specs.append(*spec);
		identity.append(
			QJsonArray{MacroParameter::encodeValue({binding, 0.0}), spec->min, spec->max, spec->step});
	}
	out.signature = hash(QJsonDocument(identity).toJson(QJsonDocument::Compact));
	return out;
}
inline QString path(const QString &directory, const QString &scope, const QString &id, const QString &slot)
{
	if (directory.isEmpty() || scope.isEmpty() || id.isEmpty() || (slot != "a" && slot != "b"))
		return {};
	return QDir(directory).filePath(hash(QJsonDocument(QJsonArray{scope, id}).toJson(QJsonDocument::Compact)) +
					"-" + slot + ".json");
}
inline std::optional<Look> read(const QString &path)
{
	if (path.isEmpty())
		return {};
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly) || file.size() > 16384)
		return {};
	auto doc = QJsonDocument::fromJson(file.read(16385));
	if (!doc.isObject())
		return {};
	const auto obj = doc.object();
	Look look;
	if (obj["version"].toInt(-1) != 1 || !obj["signature"].isString() || !obj["values"].isArray() ||
	    !obj["browser"].isString() || !obj["browserHash"].isString() || !obj["opacity"].isDouble())
		return {};
	look.signature = obj["signature"].toString();
	look.browser = obj["browser"].toString();
	look.browserHash = obj["browserHash"].toString();
	const double opacity = obj["opacity"].toDouble(-1);
	if (look.signature.size() != 64 || look.browser.size() > 128 ||
	    (look.browser.isEmpty() ? !look.browserHash.isEmpty() : look.browserHash.size() != 64) ||
	    !std::isfinite(opacity) || opacity < 0 || opacity > 100 || opacity != std::round(opacity))
		return {};
	look.opacity = int(opacity);
	const auto values = obj["values"].toArray();
	if (values.size() < 2 || values.size() > 1 + MacroParameter::MaxLinkedMappings)
		return {};
	for (const auto v : values) {
		if (!v.isDouble() || !std::isfinite(v.toDouble()))
			return {};
		look.values.append(v.toDouble());
	}
	return look;
}
inline bool matches(const Look &look, const Shape &shape)
{
	if (look.signature != shape.signature || look.values.size() != shape.specs.size())
		return false;
	for (qsizetype i = 0; i < look.values.size(); ++i) {
		const auto &spec = shape.specs[i];
		const double value = look.values[i];
		if (value < spec.min || value > spec.max || std::abs(spec.valueAt(spec.indexOf(value)) - value) > 1e-6)
			return false;
	}
	return true;
}
inline bool save(const QString &path, const Shape &shape, const QString &browser, const QString &browserHash,
		 int opacity)
{
	if (path.isEmpty() || shape.values.size() != shape.specs.size() ||
	    !QDir().mkpath(QFileInfo(path).absolutePath()))
		return false;
	// An unreadable or unknown-version file is evidence, not permission to overwrite.
	if (QFileInfo::exists(path) && !read(path))
		return false;
	QJsonArray values;
	for (qsizetype i = 0; i < shape.values.size(); ++i) {
		const auto &spec = shape.specs[i];
		values.append(spec.valueAt(spec.indexOf(shape.values[i].value.toDouble())));
	}
	const auto bytes = QJsonDocument(QJsonObject{{"version", 1},
						     {"signature", shape.signature},
						     {"values", values},
						     {"browser", browser},
						     {"browserHash", browserHash},
						     {"opacity", opacity}})
				   .toJson(QJsonDocument::Compact);
	QSaveFile file(path);
	return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
} // namespace ProductionSnapshot
