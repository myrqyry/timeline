#pragma once

#include <QWidget>
#include <QColor>
#include <QString>
#include <QSvgRenderer>
#include "macro-button.h"
#include "interaction-motion.h"

class TestTimelineMacroButtonAccessor;

// MacroButtonWidget renders a circular event bubble that matches the timeline's
// compact event style (circle + label pill + theme-aware icon). It is a
// custom QWidget (not QPushButton) so paint() can mirror TimelineEventItem's
// bubble drawing. Clicking emits fireRequested.
class MacroButtonWidget : public QWidget {
	Q_OBJECT
	// Test class is allowed to invoke the protected mouse handlers directly.
	friend class TestTimelineMacroButtonAccessor;

public:
	explicit MacroButtonWidget(const MacroButton &button, QWidget *parent = nullptr);

	void setButton(const MacroButton &button);
	MacroButton button() const { return m_button; }

	enum class ActionState { Unknown, Active, Inactive, Unavailable };
	void setActionState(ActionState state);
	void setPressedAppearance(bool pressed);
	void cancelHold();
	void setGridCell(bool unassigned, int index);
	static QColor gridDefaultColor(const QPalette &palette, int index);
	QColor effectiveColor() const;

	void setBorderColor(const QColor &color)
	{
		m_borderColor = color;
		update();
	}
	void setLabelColors(const QColor &textColor, const QColor &bgColor)
	{
		m_labelTextColor = textColor;
		m_labelBgColor = bgColor;
		update();
	}

	// Macro Strip hit targets are larger than timeline event bubbles.
	static constexpr double kBubbleSize = 30.0;
	static constexpr int kKnobSize = 36;
	static constexpr int kCompactKnobSize = 28;
	// The entire 2x2 cluster fits one ordinary control band.
	static constexpr int kGridCellSize = 20;
	static constexpr int kCompactGridCellSize = 16;
	static constexpr int kCompactControlHeight = 32;
	static constexpr int kCompactLabelHeight = 16;
	void setCompactMode(bool compact);
	static constexpr int kLabelHeight = 18;
	static constexpr int kControlHeight = 40;
	static constexpr int kBottomHeight = 16;
	static constexpr int kWidgetHeight = kLabelHeight + kControlHeight;
	static constexpr int kControlCenterY = kLabelHeight + kControlHeight / 2;
	void setRowHeights(int labelHeight, int controlHeight, int bottomHeight = 0);

signals:
	void fireRequested(const MacroButton &button);
	void holdStarted();
	void holdEnded();

protected:
	bool event(QEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void paintEvent(QPaintEvent *event) override;
	void enterEvent(QEnterEvent *event) override;
	void leaveEvent(QEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	void changeEvent(QEvent *event) override;

public:
	QSize sizeHint() const override;
	QSize minimumSizeHint() const override;

private:
	void rebuildRenderer();
	void refreshInteractionMotion();

	int m_labelHeight = kLabelHeight;
	int m_controlHeight = kControlHeight;
	int m_bottomHeight = 0;
	MacroButton m_button;
	QSvgRenderer *m_renderer = nullptr;

	ActionState m_actionState = ActionState::Unknown;
	bool m_compact = false;
	bool m_gridCell = false;
	int m_gridIndex = 0;
	bool m_unassigned = false;
	bool m_isHovered = false;
	bool m_isPressed = false;
	bool m_holdActive = false;
	InteractionMotion motion{[this] {
		update(QRect(0, m_labelHeight, width(), m_controlHeight));
	}};

	QColor m_borderColor;
	QColor m_labelTextColor;
	QColor m_labelBgColor;
};
