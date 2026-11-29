#include "macro-button-widget.h"
#include "theme-helpers.h"

#include <QPainter>
#include <QFontMetrics>
#include <QFont>
#include <QPalette>
#include <QApplication>
#include <QMouseEvent>
#include <QFile>
#include <algorithm>
#include <cmath>

static QString fallbackLabel(const MacroButton &b)
{
	if (!b.label.isEmpty())
		return b.label;
	return b.sourceName.isEmpty() ? ThemeIcons::typeDisplayName(b.type) : b.sourceName;
}

MacroButtonWidget::MacroButtonWidget(const MacroButton &button, QWidget *parent) : QWidget(parent), m_button(button)
{
	setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	setMouseTracking(true);
	setAttribute(Qt::WA_Hover, true);
	setCursor(Qt::PointingHandCursor);
	setToolTip(fallbackLabel(m_button) +
		   (m_button.bottomLabel.isEmpty() ? QString() : "\n" + m_button.bottomLabel));
	rebuildRenderer();
	m_bottomHeight = m_button.hasBottomCaption() ? kBottomHeight : 0;
}

void MacroButtonWidget::setButton(const MacroButton &button)
{
	m_button = button;
	setToolTip(fallbackLabel(m_button) +
		   (m_button.bottomLabel.isEmpty() ? QString() : "\n" + m_button.bottomLabel));
	rebuildRenderer();
	updateGeometry();
	update();
}

void MacroButtonWidget::rebuildRenderer()
{
	if (m_renderer) {
		m_renderer->deleteLater();
		m_renderer = nullptr;
	}
	const auto color = effectiveColor();
	const int brightness = (color.red() * 299 + color.green() * 587 + color.blue() * 114) / 1000;
	const QString iconColor = (brightness > 128) ? QStringLiteral("black") : QStringLiteral("white");
	if (!m_button.data.isEmpty() && QFile::exists(m_button.data)) {
		m_renderer = new QSvgRenderer(m_button.data, this);
	} else {
		m_renderer = new QSvgRenderer(ThemeIcons::getIconSvg(m_button.type, iconColor), this);
	}
}

void MacroButtonWidget::setPressedAppearance(bool pressed)
{
	m_isPressed = pressed;
	refreshInteractionMotion();
}

QColor MacroButtonWidget::gridDefaultColor(const QPalette &palette, int index)
{
	const auto accent = palette.color(QPalette::Highlight).toHsl();
	const auto surface = palette.color(QPalette::Window);
	const double hue = accent.hslHueF() < 0 ? 0.58 : accent.hslHueF();
	const double saturation = std::clamp(double(accent.hslSaturationF()), 0.42, 0.72);
	const double lightness = surface.lightnessF() < 0.5 ? 0.65 : 0.40;
	// Four related but readily distinguishable accents from the live theme.
	return QColor::fromHslF(std::fmod(hue + (std::clamp(index, 0, 3) * 0.25), 1.0), saturation, lightness);
}

QColor MacroButtonWidget::effectiveColor() const
{
	return m_gridCell && (m_unassigned || m_button.themeGridColor) ? gridDefaultColor(palette(), m_gridIndex)
								       : m_button.color;
}

void MacroButtonWidget::changeEvent(QEvent *event)
{
	QWidget::changeEvent(event);
	if (m_gridCell && (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)) {
		rebuildRenderer();
		update();
	}
}

void MacroButtonWidget::setGridCell(bool unassigned, int index)
{
	m_gridCell = true;
	m_unassigned = unassigned;
	m_gridIndex = index;
	setAccessibleName(unassigned ? tr("Assign action") : fallbackLabel(m_button));
	setToolTip(accessibleName());
	const int extent = m_compact ? kCompactGridCellSize : kGridCellSize;
	setFixedSize(extent, extent);
	setRowHeights(0, extent, 0);
	rebuildRenderer();
}

void MacroButtonWidget::setCompactMode(bool compact)
{
	if (m_compact == compact)
		return;
	m_compact = compact;
	if (m_gridCell) {
		const int extent = compact ? kCompactGridCellSize : kGridCellSize;
		setFixedSize(extent, extent);
		setRowHeights(0, extent, 0);
	}
	updateGeometry();
	update();
}

QSize MacroButtonWidget::sizeHint() const
{
	if (m_gridCell)
		return QSize(m_compact ? kCompactGridCellSize : kGridCellSize,
			     m_compact ? kCompactGridCellSize : kGridCellSize);
	QFont labelFont = font();
	labelFont.setPointSize(8);
	labelFont.setBold(true);
	int labelWidth = qCeil(QFontMetricsF(labelFont, this).horizontalAdvance(fallbackLabel(m_button))) + 10;
	labelFont.setBold(false);
	labelWidth = std::max(labelWidth,
			      qCeil(QFontMetricsF(labelFont, this).horizontalAdvance(m_button.bottomLabel)) + 10);
	// Keep labels readable without making a long macro name dominate the strip.
	return QSize(qBound(m_compact ? 30 : static_cast<int>(kBubbleSize) + 12, labelWidth, m_compact ? 120 : 160),
		     m_labelHeight + m_controlHeight + m_bottomHeight);
}

void MacroButtonWidget::setRowHeights(int labelHeight, int controlHeight, int bottomHeight)
{
	m_labelHeight = labelHeight;
	m_controlHeight = controlHeight;
	m_bottomHeight = bottomHeight;
	setFixedHeight(labelHeight + controlHeight + bottomHeight);
	updateGeometry();
	update();
}

QSize MacroButtonWidget::minimumSizeHint() const
{
	return sizeHint();
}

void MacroButtonWidget::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		setPressedAppearance(true);
		setCursor(Qt::ClosedHandCursor);
	}
	QWidget::mousePressEvent(event);
}

void MacroButtonWidget::mouseReleaseEvent(QMouseEvent *event)
{
	const bool wasPressed = m_isPressed;
	setPressedAppearance(false);
	setCursor(Qt::PointingHandCursor);
	if (wasPressed && event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) {
		emit fireRequested(m_button);
	}
	QWidget::mouseReleaseEvent(event);
}

void MacroButtonWidget::enterEvent(QEnterEvent *event)
{
	m_isHovered = true;
	setCursor(Qt::PointingHandCursor);
	refreshInteractionMotion();
	QWidget::enterEvent(event);
}

void MacroButtonWidget::leaveEvent(QEvent *event)
{
	m_isHovered = false;
	refreshInteractionMotion();
	QWidget::leaveEvent(event);
}

void MacroButtonWidget::refreshInteractionMotion()
{
	motion.to(m_isPressed ? QPointF(-1, 0) : (m_isHovered ? QPointF(3, 1) : QPointF()), isVisible());
}

void MacroButtonWidget::hideEvent(QHideEvent *event)
{
	m_isPressed = false;
	m_isHovered = false;
	motion.to({}, false);
	QWidget::hideEvent(event);
}

void MacroButtonWidget::paintEvent(QPaintEvent *event)
{
	Q_UNUSED(event);
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setRenderHint(QPainter::TextAntialiasing);

	const double bubble = m_gridCell ? (m_compact ? 12.0 : 14.0) : (m_compact ? 22.0 : kBubbleSize);
	const QColor fill = effectiveColor();
	const double bubbleGrowth = m_gridCell ? motion.value().x() / 3.0 : motion.value().x();
	const double radius = (bubble + bubbleGrowth) / 2.0;
	const QPointF center(width() / 2.0, m_labelHeight + m_controlHeight / 2.0); // shared control row center

	// Hover glow
	if (motion.value().y() > 0) {
		QColor glow = fill.lighter(150);
		glow.setAlpha(qRound(80 * motion.value().y()));
		painter.setPen(Qt::NoPen);
		painter.setBrush(QBrush(glow));
		const double halo = m_gridCell ? 0.5 : (m_compact ? 1.0 : 3.0);
		painter.drawEllipse(center, radius + halo, radius + halo);
	}

	// Bubble fill + border
	painter.setBrush(QBrush(fill));
	painter.setPen(QPen(m_borderColor.isValid() ? m_borderColor : palette().color(QPalette::Text),
			    m_gridCell ? 1.0 : 1.5));
	painter.drawEllipse(center, radius, radius);

	// Keep glyphs legible at miniature grid sizes without changing standalone buttons.
	if (m_unassigned) {
		const int brightness = (fill.red() * 299 + fill.green() * 587 + fill.blue() * 114) / 1000;
		const double arm = m_gridCell ? (m_compact ? 2.0 : 2.5) : 4.0;
		painter.setPen(QPen(brightness > 128 ? Qt::black : Qt::white, m_gridCell ? 1.2 : 1.5, Qt::SolidLine,
				    Qt::RoundCap));
		painter.drawLine(center + QPointF(-arm, 0), center + QPointF(arm, 0));
		painter.drawLine(center + QPointF(0, -arm), center + QPointF(0, arm));
	} else if (m_renderer && m_renderer->isValid()) {
		const double pad = m_gridCell ? (m_compact ? 1.5 : 2.0) : (m_compact ? 4.0 : 6.0);
		const QRectF iconRect(center.x() - radius + pad, center.y() - radius + pad, (radius - pad) * 2.0,
				      (radius - pad) * 2.0);
		m_renderer->render(&painter, iconRect);
	}

	// Label pill uses the same caption row and font as live controls.
	const QString label = fallbackLabel(m_button);
	if (!m_gridCell && !label.isEmpty()) {
		const int padX = 4;
		QFont font = this->font();
		font.setPointSize(8);
		font.setBold(true);
		painter.setFont(font);
		const auto fm = painter.fontMetrics();
		const int textW = qCeil(QFontMetricsF(font, this).horizontalAdvance(label));
		const int boxW = qMin(textW + padX * 2 + 2, width());
		const int boxH = m_labelHeight;
		const int boxX = (width() - boxW) / 2;
		const int boxY = 0;

		QColor textColor = m_labelTextColor.isValid() ? m_labelTextColor : palette().color(QPalette::Text);
		QColor bgColor = m_labelBgColor.isValid() ? m_labelBgColor : palette().color(QPalette::Base);

		QRectF box(boxX, boxY, boxW, boxH);
		QColor pillBg = bgColor;
		pillBg.setAlpha(200);
		painter.setPen(Qt::NoPen);
		painter.setBrush(QBrush(pillBg));
		painter.drawRoundedRect(box, 3.0, 3.0);

		painter.setPen(textColor);
		const int budget = boxW - padX * 2;
		painter.drawText(box, Qt::AlignCenter,
				 textW <= budget ? label : fm.elidedText(label, Qt::ElideRight, budget));
	}
	if (m_bottomHeight > 0 && !m_button.bottomLabel.isEmpty()) {
		QFont font = painter.font();
		font.setPointSize(8);
		font.setBold(false);
		painter.setFont(font);
		QColor ink = palette().color(QPalette::Text);
		ink.setAlpha(190);
		painter.setPen(ink);
		painter.drawText(QRect(2, m_labelHeight + m_controlHeight, width() - 4, m_bottomHeight),
				 Qt::AlignCenter | Qt::TextSingleLine,
				 QFontMetrics(font).elidedText(m_button.bottomLabel, Qt::ElideRight, width() - 4));
	}
}
