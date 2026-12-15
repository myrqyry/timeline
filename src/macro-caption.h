#pragma once
#include <QLabel>
#include <QPainter>
#include <QFontMetricsF>
#include <algorithm>

// All macro captions use the same font and vertical text rectangle.
// Native QLabel theme padding must not move their painted baseline.
inline QFont macroCaptionFont(const QWidget *owner, bool secondary = false)
{
	auto font = owner->font();
	font.setPointSize(8);
	font.setBold(!secondary);
	return font;
}
inline void paintMacroCaption(QPainter &painter, const QWidget *owner, const QRectF &row, const QString &text,
			      bool secondary = false, QColor ink = {}, QColor bg = {})
{
	if (text.isEmpty() || row.isEmpty())
		return;
	painter.save();
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setRenderHint(QPainter::TextAntialiasing);
	painter.setFont(macroCaptionFont(owner, secondary));
	const auto fm = painter.fontMetrics();
	const int budget = std::max(0, int(row.width()) - (secondary ? 4 : 10));
	const auto visible = fm.elidedText(text, Qt::ElideRight, budget);
	const auto group = !owner->isEnabled() ? QPalette::Disabled
					       : (owner->isActiveWindow() ? QPalette::Active : QPalette::Inactive);
	if (!ink.isValid())
		ink = owner->palette().color(group, QPalette::Text);
	if (secondary)
		ink.setAlpha(190);
	else {
		if (!bg.isValid())
			bg = owner->palette().color(group, QPalette::Base);
		bg.setAlpha(200);
		const int width = std::min(int(row.width()), fm.horizontalAdvance(visible) + 10);
		painter.setPen(Qt::NoPen);
		painter.setBrush(bg);
		painter.drawRoundedRect(QRectF(row.center().x() - width / 2.0, row.y(), width, row.height()), 3, 3);
	}
	painter.setPen(ink);
	painter.drawText(row, Qt::AlignCenter | Qt::TextSingleLine, visible);
	painter.restore();
}

// Retain QLabel's accessible text and tooltips, but avoid native padding
// moving the glyphs or live values causing the column to resize.
class StableCaption final : public QLabel {
public:
	explicit StableCaption(QWidget *parent, bool secondary = false) : QLabel(parent), secondary(secondary)
	{
		setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
		setTextFormat(Qt::PlainText);
		setFont(macroCaptionFont(parent, secondary));
	}
	int requiredWidth(const QString &sample)
	{
		ensurePolished();
		const auto margins = contentsMargins();
		return qCeil(QFontMetricsF(macroCaptionFont(parentWidget(), secondary), this).horizontalAdvance(sample)) +
		       margins.left() + margins.right() + 14;
	}
	// Floor for elided painting ("…" + padding). Lays out strictly between
	// an empty caption and the full-text requiredWidth().
	int elidedHintWidth()
	{
		return qCeil(QFontMetricsF(macroCaptionFont(parentWidget(), secondary), this)
				     .horizontalAdvance(QStringLiteral("…"))) +
		       contentsMargins().left() + contentsMargins().right() + 14;
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		paintMacroCaption(painter, parentWidget(), rect(), text(), secondary);
	}

private:
	bool secondary;
};
