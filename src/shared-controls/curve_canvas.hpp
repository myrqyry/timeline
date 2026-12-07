#pragma once
// Normalized polyline editor. Callers own the model, constraints and commits.
#include <QWidget>
#include <QPainter>
#include <QMouseEvent>
#include <QHideEvent>
#include <QLineF>
#include <QPainterPath>
#include <QPalette>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <functional>
namespace hyperdsp::ui {
class CurveCanvas final : public QWidget {
	QVector<QPointF> points_;
	QVector<int> handles_;
	std::function<void(int, QPointF)> edit_;
	int dragged_ = -1;
	QRectF plot() const { return QRectF(rect()).adjusted(14, 12, -14, -16); }

public:
	explicit CurveCanvas(QWidget *parent = nullptr) : QWidget(parent)
	{
		setMinimumSize(180, 110);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
		setAccessibleName("Curve editor");
		setToolTip("Drag handles to edit the draft; exact values are available in the adjacent controls.");
	}
	QSize sizeHint() const override { return {360, 135}; }
	void setPoints(QVector<QPointF> points, QVector<int> handles = {})
	{
		if (points.size() > 1024)
			return;
		for (auto &p : points) {
			if (!std::isfinite(p.x()) || !std::isfinite(p.y()))
				return;
			p.setX(std::clamp(p.x(), 0., 1.));
			p.setY(std::clamp(p.y(), 0., 1.));
		}
		points_ = std::move(points);
		handles_ = std::move(handles);
		update();
	}
	const QVector<QPointF> &points() const { return points_; }
	void setEdit(std::function<void(int, QPointF)> edit)
	{
		edit_ = std::move(edit);
		dragged_ = -1;
	}
	QPointF mapPoint(QPointF p) const
	{
		auto r = plot();
		return {r.left() + p.x() * r.width(), r.bottom() - p.y() * r.height()};
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		auto r = plot();
		auto pal = palette();
		p.setPen(Qt::NoPen);
		p.setBrush(pal.base());
		p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 5, 5);
		p.setPen(QPen(pal.mid().color(), 1));
		p.setBrush(Qt::NoBrush);
		for (int i = 0; i <= 4; ++i) {
			double x = r.left() + r.width() * i / 4;
			p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
		}
		for (int i = 0; i <= 2; ++i) {
			double y = r.top() + r.height() * i / 2;
			p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
		}
		if (points_.isEmpty())
			return;
		QPainterPath path;
		path.moveTo(mapPoint(points_.front()));
		for (int i = 1; i < points_.size(); ++i)
			path.lineTo(mapPoint(points_[i]));
		p.setPen(QPen(pal.highlight().color(), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(path);
		for (int i : handles_)
			if (i >= 0 && i < points_.size()) {
				p.setBrush(pal.button());
				p.setPen(QPen(pal.highlight().color(), i == dragged_ ? 2.5 : 1.5));
				p.drawEllipse(mapPoint(points_[i]), 4.5, 4.5);
			}
	}
	void mousePressEvent(QMouseEvent *e) override
	{
		if (e->button() != Qt::LeftButton || !edit_)
			return;
		double best = 13;
		for (int i : handles_)
			if (i >= 0 && i < points_.size()) {
				double d = QLineF(e->position(), mapPoint(points_[i])).length();
				if (d < best) {
					best = d;
					dragged_ = i;
				}
			}
		if (dragged_ >= 0) {
			e->accept();
			update();
		}
	}
	void mouseMoveEvent(QMouseEvent *e) override
	{
		if (dragged_ < 0 || !(e->buttons() & Qt::LeftButton) || !edit_)
			return;
		auto r = plot();
		edit_(dragged_, {std::clamp((e->position().x() - r.left()) / r.width(), 0., 1.),
				 std::clamp((r.bottom() - e->position().y()) / r.height(), 0., 1.)});
	}
	void mouseReleaseEvent(QMouseEvent *e) override
	{
		if (e->button() == Qt::LeftButton) {
			dragged_ = -1;
			update();
		}
	}
	void hideEvent(QHideEvent *e) override
	{
		dragged_ = -1;
		QWidget::hideEvent(e);
	}
};
} // namespace hyperdsp::ui
