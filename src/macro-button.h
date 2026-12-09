#pragma once

#include <QString>
#include <QColor>
#include <QUuid>
#include <vector>

enum class MacroActionMode { Click, Hold, Latch };

enum class MacroOrientation { FollowStrip, Horizontal, Vertical };
#include "event-types.h"
#include "macro-parameter.h"

struct MacroButton {
	QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	QString label;
	TimelineEventType type = TimelineEventType::SceneSwitch;
	QString sourceName;
	QString filterName;
	QString data; // Serialized string; ObsExecutor reads via QVariant conversion when present
	QColor color = QColor(0, 200, 255);
	bool themeGridColor = false; // Assigned grid slots can follow their palette role.
	MacroControlKind kind = MacroControlKind::Action;
	MacroActionMode actionMode = MacroActionMode::Click;
	QString morphTarget;
	int morphDuration = 1500;
	QString morphEasing = QStringLiteral("ease-in-out");
	bool validMorph() const
	{
		return !morphTarget.isEmpty() && morphTarget.size() <= 256 && morphDuration >= 250 &&
		       morphDuration <= 30000 && (morphEasing == "linear" || morphEasing == "ease-in" ||
						  morphEasing == "ease-out" || morphEasing == "ease-in-out");
	}
	MacroParameterBinding binding;
	QList<MacroParameter::LinkedMapping> links;               // Slider/knob followers only.
	MacroParameterBinding bindingY;                           // XY controls only.
	std::optional<MacroParameter::ToggleValues> toggleValues; // Non-boolean toggle presets.
	QString bottomLabel;
	bool showValue = false;
	int xySize = 40;
	static constexpr int MaxGap = 2048;
	int gapBefore = 0;
	MacroOrientation orientation = MacroOrientation::FollowStrip;
	// A grid owns exactly four action records; an empty ID denotes an unassigned cell.
	std::vector<MacroButton> gridActions;
	bool supportsActionMode() const
	{
		if (kind != MacroControlKind::Action)
			return false;
		const auto parts = data.split(QLatin1Char(':'));
		if (type == TimelineEventType::SourceShow || type == TimelineEventType::SourceHide) {
			bool valid = false;
			if (parts.size() != 5)
				return false;
			parts[3].toLongLong(&valid);
			return parts[0] == "scene-item" && parts[1] == "v1" && !parts[2].isEmpty() &&
			       valid && !parts[4].isEmpty();
		}
		return (type == TimelineEventType::FilterEnable || type == TimelineEventType::FilterDisable) &&
		       parts.size() == 4 && parts[0] == "filter" && parts[1] == "v1" &&
		       !parts[2].isEmpty() && !parts[3].isEmpty();
	}
	bool verticalSlider(bool stripVertical = false) const
	{
		return kind == MacroControlKind::Slider &&
		       (orientation == MacroOrientation::Vertical ||
			(orientation == MacroOrientation::FollowStrip && stripVertical));
	}
	bool supportsLiveCaption() const
	{
		return kind != MacroControlKind::Action && kind != MacroControlKind::Text &&
		       kind != MacroControlKind::ButtonGrid && kind != MacroControlKind::Morph;
	}
	bool showsLiveCaption() const { return showValue && supportsLiveCaption(); }
	bool hasBottomCaption() const { return showsLiveCaption() || !bottomLabel.isEmpty(); }
	int padSize() const { return xySize == 48 || xySize == 64 ? xySize : 40; }
};
