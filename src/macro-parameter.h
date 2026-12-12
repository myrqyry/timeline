#pragma once

#include <QList>
#include <QString>
#include <QVariant>
#include <optional>

enum class MacroControlKind { Action, Slider, Knob, Toggle, Text, XY, ButtonGrid, Morph };
enum class MacroParameterType { Integer, Float, Boolean, Text };

struct MacroParameterBinding {
	QString sourceUuid; // Source UUID, or exact scene-item key for transform controls.
	QString filterUuid;
	QString key;
	MacroParameterType type = MacroParameterType::Float;
	QString domain; // Empty: OBS setting; mixer: native audio control; transform: exact scene item.
};

namespace MacroParameter {
struct DefinedValue {
	MacroParameterBinding binding;
	QVariant value;
};
struct LinkedMapping {
	MacroParameterBinding binding;
	double from = 0, to = 100; // Percent of the destination's current declared range.
	QString curve = "linear";
};
inline constexpr int MaxLinkedMappings = 4;
bool validLinks(const MacroParameterBinding &primary, const QList<LinkedMapping> &links);
std::optional<QList<DefinedValue>> linkedValues(const MacroParameterBinding &primary, double value,
						const QList<LinkedMapping> &links);
struct ToggleValues {
	QVariant a, b;
};
bool validToggleValues(MacroParameterType type, const ToggleValues &values);
struct Ramp {
	DefinedValue start;
	double end;
	QString easing;
};
QString encodeRamp(const Ramp &ramp);
std::optional<Ramp> decodeRamp(const QString &payload);
double rampValue(const Ramp &ramp, double progress);
QString bindingIdentity(const MacroParameterBinding &binding);
QString encodeValue(const DefinedValue &value);
std::optional<DefinedValue> decodeValue(const QString &payload);
QString displayValue(const DefinedValue &value);
QString mixerVolumeLabel(double position);

struct Target {
	QString sourceUuid;
	QString filterUuid;
	QString label;
	bool operator==(const Target &other) const
	{
		return sourceUuid == other.sourceUuid && filterUuid == other.filterUuid && label == other.label;
	}
};

struct Spec {
	QString key;
	QString label;
	QString suffix;
	MacroParameterType type;
	double min;
	double max;
	double step;
	QString domain;
	bool multiline = false;
	bool operator==(const Spec &other) const
	{
		return key == other.key && label == other.label && suffix == other.suffix && type == other.type &&
		       min == other.min && max == other.max && step == other.step && domain == other.domain &&
		       multiline == other.multiline;
	}
	int steps() const;
	double valueAt(int index) const;
	int indexOf(double value) const;
};

bool toggleValuesFit(const Spec &spec, const ToggleValues &values);
std::optional<int> toggleState(const MacroParameterBinding &binding, const Spec &spec, const ToggleValues &values);
std::optional<int> toggleStateForValue(const Spec &spec, const ToggleValues &values, const QVariant &current);
QList<Target> targets();
QList<Spec> properties(const MacroParameterBinding &binding);
std::optional<Spec> describe(const MacroParameterBinding &binding);
// Fresh, synchronous preflight; one property enumeration per source.
QList<std::optional<Spec>> describeMany(const QList<MacroParameterBinding> &bindings);
std::optional<double> read(const MacroParameterBinding &binding);
bool write(const MacroParameterBinding &binding, double value, bool skipUnchanged = false);
bool numericPair(const MacroParameterBinding &x, const MacroParameterBinding &y);
bool writePair(const MacroParameterBinding &x, double xValue, const MacroParameterBinding &y, double yValue);
std::optional<QString> readText(const MacroParameterBinding &binding);
bool writeText(const MacroParameterBinding &binding, const QString &value);
} // namespace MacroParameter
