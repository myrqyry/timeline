#include "macro-strip-dock.h"

#include "macro-button-widget.h"
#include "macro-caption.h"
#include "macro-parameter-widget.h"
#include "macro-serialization.h"
#include "obs-executor.h"
#include "event-editor.h"
#include "theme-helpers.h"
#include "scene-item-target.h"
#include "filter-target.h"
#include "linked-control-targets.h"
#include <QSpinBox>

#include <obs-module.h>

#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QComboBox>
#include <QLineEdit>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QTabBar>
#include <QLabel>
#include <QInputDialog>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QScopedValueRollback>
#include <QDockWidget>
#include <QCryptographicHash>
#include <QVariantAnimation>
#include <QStyle>
#include <QApplication>
#include <QScrollArea>
#include <QScrollBar>
#include <QMenu>
#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QUuid>
#include <QCursor>
#include <memory>
#include <algorithm>
#include <functional>

namespace {
QSet<QString> heldTargets;

std::optional<bool> exactActionValue(const MacroButton &button)
{
	if (!button.supportsActionMode())
		return {};
	if (SceneItemTarget::isExplicit(button.data)) {
		std::optional<bool> value;
		SceneItemTarget::withExact(button.data, [&](obs_sceneitem_t *item) { value = obs_sceneitem_visible(item); });
		return value;
	}
	OBSSourceAutoRelease filter(FilterTarget::resolve(button.data));
	return filter ? std::optional<bool>(obs_source_enabled(filter)) : std::nullopt;
}

bool setExactActionValue(const MacroButton &button, bool value)
{
	if (!button.supportsActionMode())
		return false;
	if (SceneItemTarget::isExplicit(button.data))
		return SceneItemTarget::setVisible(button.data, value);
	OBSSourceAutoRelease filter(FilterTarget::resolve(button.data));
	if (!filter)
		return false;
	obs_source_set_enabled(filter, value);
	return true;
}

QAction *addActionModeMenu(QMenu &menu, const MacroButton &button)
{
	if (!button.supportsActionMode())
		return nullptr;
	auto *mode = menu.addMenu(QObject::tr("Action behavior"));
	for (const auto &entry : QList<QPair<QString, MacroActionMode>>{
		     {QObject::tr("Click"), MacroActionMode::Click},
		     {QObject::tr("Momentary (hold)"), MacroActionMode::Hold},
		     {QObject::tr("Latching (toggle)"), MacroActionMode::Latch}}) {
		auto *action = mode->addAction(entry.first);
		action->setCheckable(true);
		action->setChecked(button.actionMode == entry.second);
		action->setProperty("macro-action-mode", int(entry.second));
	}
	return mode->menuAction();
}

// Keep the existing flat layout-item order (grip, control, ..., stretch).
// Wrapped mode positions each pair as a unit without reparenting live widgets.
class MacroFlowLayout final : public QBoxLayout {
public:
	explicit MacroFlowLayout(QWidget *parent) : QBoxLayout(LeftToRight, parent) {}
	void setWrap(bool value)
	{
		if (wrap == value)
			return;
		wrap = value;
		invalidate();
	}
	bool hasHeightForWidth() const override { return wrap || QBoxLayout::hasHeightForWidth(); }
	int heightForWidth(int width) const override
	{
		return wrap ? arrange(QRect(0, 0, width, 0), false) : QBoxLayout::heightForWidth(width);
	}
	QSize minimumSize() const override
	{
		if (!wrap)
			return QBoxLayout::minimumSize();
		QSize result;
		for (int i = 0; i + 1 < count(); i += 2) {
			const auto grip = itemAt(i)->sizeHint();
			const auto control = itemAt(i + 1)->sizeHint();
			result.setWidth(qMax(result.width(), grip.width() + control.width()));
			result.setHeight(qMax(result.height(), control.height()));
		}
		return result.expandedTo(QSize(0, 0));
	}
	QSize sizeHint() const override { return wrap ? minimumSize() : QBoxLayout::sizeHint(); }
	QSize maximumSize() const override
	{
		return wrap ? QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX) : QBoxLayout::maximumSize();
	}
	void setGeometry(const QRect &rect) override
	{
		if (!wrap) {
			QBoxLayout::setGeometry(rect);
			return;
		}
		QLayout::setGeometry(rect);
		arrange(rect, true);
	}

private:
	int arrange(const QRect &rect, bool apply) const
	{
		int x = 0, y = 0, rowHeight = 0;
		for (int i = 0; i + 1 < count(); i += 2) {
			auto *grip = itemAt(i);
			auto *control = itemAt(i + 1);
			const int gap = grip->sizeHint().width();
			const auto size = control->sizeHint();
			const int width = gap + size.width();
			if (x > 0 && x + width > rect.width()) {
				y += rowHeight + 4;
				x = 0;
				rowHeight = 0;
			}
			if (apply) {
				grip->setGeometry(QRect(rect.x() + x, rect.y() + y, gap, size.height()));
				control->setGeometry(QRect(rect.x() + x + gap, rect.y() + y, size.width(),
							   size.height()));
			}
			x += width;
			rowHeight = qMax(rowHeight, size.height());
		}
		return y + rowHeight;
	}
	bool wrap = false;
};

// A handle represents spacing owned by a control, not a user-created spacer.
// Only the handle receives layout gestures; the live widget is disabled.
class StripLayoutGrip final : public QWidget {
public:
	StripLayoutGrip(QWidget *parent, bool vertical, int base, int gap)
		: QWidget(parent),
		  vertical(vertical),
		  base(base),
		  gap(qBound(0, gap, MacroButton::MaxGap))
	{
		setFocusPolicy(Qt::NoFocus);
		setAttribute(Qt::WA_TransparentForMouseEvents, true);
		setAccessibleName(tr("Move control or adjust spacing"));
		setToolTip(tr("Drag to move or space. Shift-drag preserves order. Escape cancels."));
		setCursor(vertical ? Qt::SizeVerCursor : Qt::SizeHorCursor);
		applySize();
	}

	std::function<void()> started;
	std::function<void(QPoint, int, bool)> committed;

	void setWrap(bool value) { wrapped = value; }

	void setEditing(bool value)
	{
		if (editing == value)
			return;
		cancel();
		editing = value;
		setAttribute(Qt::WA_TransparentForMouseEvents, !editing);
		setFocusPolicy(editing ? Qt::StrongFocus : Qt::NoFocus);
		applySize();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		if (!editing)
			return;
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		auto ink = palette().color(QPalette::Text);
		ink.setAlpha(dragging ? 235 : 130);
		p.setPen(Qt::NoPen);
		p.setBrush(ink);
		const QPointF center = vertical ? QPointF(width() / 2.0, height() - 7.0)
						: QPointF(width() - 7.0, height() / 2.0);
		for (int i = -1; i <= 1; ++i)
			for (int j = 0; j < 2; ++j)
				p.drawEllipse(center + (vertical ? QPointF(i * 4, j * 4 - 2)
								 : QPointF(j * 4 - 2, i * 4)),
					      1.4, 1.4);
	}

	void mousePressEvent(QMouseEvent *event) override
	{
		if (!editing || event->button() != Qt::LeftButton) {
			event->ignore();
			return;
		}
		setFocus(Qt::MouseFocusReason);
		dragging = true;
		spacingOnly = event->modifiers().testFlag(Qt::ShiftModifier);
		origin = event->globalPosition();
		originalGap = gap;
		delta = 0;
		movement = {};
		if (started)
			started();
		update();
		event->accept();
	}

	void mouseMoveEvent(QMouseEvent *event) override
	{
		if (!dragging || !(event->buttons() & Qt::LeftButton)) {
			event->ignore();
			return;
		}
		preview(event->globalPosition());
		event->accept();
	}

	void mouseReleaseEvent(QMouseEvent *event) override
	{
		if (!dragging || event->button() != Qt::LeftButton) {
			event->ignore();
			return;
		}
		preview(event->globalPosition());
		dragging = false;
		update();
		event->accept();
		if (committed && !movement.isNull())
			committed(movement, gap, spacingOnly);
	}

	void keyPressEvent(QKeyEvent *event) override
	{
		if (dragging && event->key() == Qt::Key_Escape) {
			cancel();
			event->accept();
			return;
		}
		QWidget::keyPressEvent(event);
	}

	bool event(QEvent *event) override
	{
		if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide)
			cancel();
		return QWidget::event(event);
	}

private:
	double axis(QPointF p) const { return vertical ? p.y() : p.x(); }
	void preview(QPointF p)
	{
		movement = (p - origin).toPoint();
		delta = qRound(axis(p) - axis(origin));
		gap = wrapped && !spacingOnly ? originalGap : qBound(0, originalGap + delta, MacroButton::MaxGap);
		applySize();
	}
	void cancel()
	{
		if (!dragging)
			return;
		dragging = false;
		gap = originalGap;
		applySize();
	}
	void applySize()
	{
		const int extent = base + gap + (editing ? 14 : 0);
		if (vertical) {
			setFixedHeight(extent);
			setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		} else {
			setFixedWidth(extent);
			setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
		}
		update();
	}
	bool vertical;
	int base, gap;
	bool editing = false;
	bool dragging = false;
	bool spacingOnly = false;
	bool wrapped = false;
	QPointF origin;
	QPoint movement;
	int originalGap = 0;
	int delta = 0;
};
// A single paint-only overlay animates only affected visible controls.
// The actual layout already holds its final geometry; no input or property
// writes are driven by these frames.
class StripReorderOverlay final : public QWidget {
public:
	struct Sprite {
		QPointer<QWidget> widget;
		QPixmap image;
		QPoint from, to;
		QSizePolicy previousPolicy;
	};
	explicit StripReorderOverlay(QWidget *parent) : QWidget(parent)
	{
		setObjectName("macro-layout-motion");
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setAttribute(Qt::WA_NoSystemBackground);
		animation.setEasingCurve(QEasingCurve::OutCubic);
		connect(&animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
			progress = value.toReal();
			update();
		});
		connect(&animation, &QVariantAnimation::finished, this, [this] { finish(); });
	}
	~StripReorderOverlay() override { restore(); }
	void add(QWidget *widget, const QPoint &from)
	{
		Sprite sprite{widget, widget->grab(), from, widget->pos(), widget->sizePolicy()};
		if (sprite.image.isNull())
			return;
		auto policy = sprite.previousPolicy;
		policy.setRetainSizeWhenHidden(true);
		widget->setSizePolicy(policy);
		widget->hide();
		sprites.append(std::move(sprite));
	}
	bool empty() const { return sprites.isEmpty(); }
	void start(int duration)
	{
		setGeometry(parentWidget()->rect());
		raise();
		show();
		animation.setDuration(duration);
		animation.setStartValue(0.0);
		animation.setEndValue(1.0);
		animation.start();
	}
	void finish()
	{
		animation.stop();
		hide();
		restore();
		deleteLater();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		for (const auto &sprite : std::as_const(sprites))
			painter.drawPixmap(QPointF(sprite.from) + QPointF(sprite.to - sprite.from) * progress,
					   sprite.image);
	}

private:
	void restore()
	{
		for (const auto &sprite : std::as_const(sprites))
			if (sprite.widget) {
				sprite.widget->setSizePolicy(sprite.previousPolicy);
				sprite.widget->show();
			}
		sprites.clear();
	}
	QList<Sprite> sprites;
	QVariantAnimation animation;
	qreal progress = 0.0;
};
} // namespace

MacroStripDock::MacroStripDock(QWidget *parent, const QString &storageFilePath, const QString &legacyFilePath)
	: QWidget(parent),
	  m_storageFilePath(storageFilePath),
	  m_legacyFilePath(legacyFilePath)
{
	m_saveTimer.setSingleShot(true);
	m_saveTimer.setInterval(300);
	connect(&m_saveTimer, &QTimer::timeout, this, [this]() { saveNow(); });
	connect(this, &MacroStripDock::saveRequested, this, [this]() {
		m_linkedControlRecordsDirty = true;
		if (m_autoSaveReady) {
			m_dirty = true;
			m_saveTimer.start();
		}
	});
	m_actionFeedbackTimer.setInterval(250);
	connect(&m_actionFeedbackTimer, &QTimer::timeout, this, &MacroStripDock::refreshActionFeedback);
	setupUi();
	connectModel();
	rebuildFromModel();
}

MacroStripDock::~MacroStripDock()
{
	suspendActionFeedback(true);
	stopLayoutAnimation();
	closeIndividualDocks();
}

QByteArray MacroStripDock::individualDockId(const QString &id)
{
	return QByteArray("timeline_macro_strip_") +
	       QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex();
}

void MacroStripDock::closeIndividualDocks()
{
	const auto docks = m_individualDocks;
	m_individualDocks.clear();
	for (auto it = docks.cbegin(); it != docks.cend(); ++it) {
		auto child = it.value();
		if (child) {
			child->disconnect(this);
			child->setEnabled(false);
			child->hide();
			const auto dockId = individualDockId(it.key());
			obs_frontend_remove_dock(dockId.constData());
			if (child)
				child->deleteLater();
		}
	}
}

// Synchronize a child from the owner's canonical definition without emitting
// a save request or invalidating unchanged live controls.
void MacroStripDock::updateIndividualDefinition(const MacroStripDefinition &strip)
{
	if (toJson() == MacroSerialization::encodeStrips({strip}, 0))
		return;
	const QSignalBlocker block(this);
	setEditLayout(false);
	m_layoutHistory.clear();
	m_strips = {strip};
	m_activeStrip = 0;
	m_model.setButtons(strip.buttons);
	refreshStripTabs();
	rebuildFromModel();
}

MacroStripDefinition MacroStripDock::individualDefinition() const
{
	auto definition = m_strips[m_activeStrip];
	definition.buttons = m_model.buttons();
	return definition;
}

void MacroStripDock::syncIndividualDocks()
{
	if (m_workspaceOwner)
		return;
	const auto registered = m_individualDocks.keys();
	for (const auto &id : registered) {
		if (std::none_of(m_individualStrips.cbegin(), m_individualStrips.cend(),
				 [&](const auto &strip) { return strip.id == id; })) {
			auto child = m_individualDocks.take(id);
			if (child) {
				child->disconnect(this);
				child->setEnabled(false);
				child->hide();
				const auto dockId = individualDockId(id);
				obs_frontend_remove_dock(dockId.constData());
				if (child)
					child->deleteLater();
			}
		}
	}
	for (const auto &strip : std::as_const(m_individualStrips)) {
		auto child = m_individualDocks.value(strip.id);
		if (child) {
			child->updateIndividualDefinition(strip);
			if (auto *dock = qobject_cast<QDockWidget *>(child->parentWidget()))
				dock->setWindowTitle(tr("Macro Strip: %1").arg(strip.name));
		} else {
			child = new MacroStripDock;
			child->m_workspaceOwner = this;
			child->suspendActionFeedback(m_actionFeedbackSuspended);
			child->updateIndividualDefinition(strip);
			child->setObsExecutor(m_executor);
			const auto title = QString(tr("Macro Strip: %1")).arg(strip.name).toUtf8();
			const auto dockId = individualDockId(strip.id);
			if (!obs_frontend_add_dock_by_id(dockId.constData(), title.constData(), child)) {
				blog(LOG_WARNING,
				     "[MacroStrip] Could not register individual dock %s; preserving its definition",
				     title.constData());
				delete child;
				continue;
			}
			m_individualDocks.insert(strip.id, child);
			connect(child, &MacroStripDock::parameterCommitted, this, &MacroStripDock::parameterCommitted);
			connect(child, &MacroStripDock::morphRequested, this, &MacroStripDock::morphRequested);
			connect(this, &MacroStripDock::morphStatusChanged, child, &MacroStripDock::morphStatusChanged);
			connect(child, &MacroStripDock::saveRequested, this,
				[this, child = QPointer<MacroStripDock>(child), id = strip.id] {
					if (!child || m_individualDocks.value(id) != child)
						return;
					for (auto &definition : m_individualStrips)
						if (definition.id == id) {
							m_linkedControlRecordsDirty = true;
							definition = child->individualDefinition();
							break;
						}
					if (auto *dock = qobject_cast<QDockWidget *>(child->parentWidget()))
						dock->setWindowTitle(
							tr("Macro Strip: %1").arg(child->individualDefinition().name));
					emit saveRequested();
				});
		}
	}
}

void MacroStripDock::showIndividualStrip(const QString &id)
{
	syncIndividualDocks();
	if (auto child = m_individualDocks.value(id)) {
		if (auto *dock = qobject_cast<QDockWidget *>(child->parentWidget())) {
			dock->show();
			dock->raise();
		} else {
			child->show();
			child->raise();
		}
	}
}

void MacroStripDock::addIndividualStrip(bool detach)
{
	if (m_workspaceOwner || m_individualStrips.size() >= 32 || (detach && m_strips.size() <= 1))
		return;
	MacroStripDefinition strip;
	if (detach) {
		strip = m_strips[m_activeStrip];
		strip.buttons = m_model.buttons();
	} else {
		bool ok = false;
		strip.name = QInputDialog::getText(this, tr("New individual strip"), tr("Name"), QLineEdit::Normal,
						   tr("Strip %1").arg(m_individualStrips.size() + 1), &ok)
				     .trimmed();
		if (!ok || strip.name.isEmpty())
			return;
		strip.vertical = m_strips[m_activeStrip].vertical;
		strip.compact = m_strips[m_activeStrip].compact;
		strip.wrapRows = m_strips[m_activeStrip].wrapRows;
	}
	m_linkedControlRecordsDirty = true;
	m_individualStrips.append(strip);
	syncIndividualDocks();
	if (!m_individualDocks.value(strip.id)) {
		m_linkedControlRecordsDirty = true;
		m_individualStrips.removeLast();
		QMessageBox::warning(this, tr("Macro Strip"), tr("OBS could not register the new dock."));
		return;
	}
	if (detach) {
		m_layoutHistory.remove(strip.id);
		m_strips.removeAt(m_activeStrip);
		m_activeStrip = std::min(m_activeStrip, int(m_strips.size()) - 1);
		m_model.setButtons(m_strips[m_activeStrip].buttons);
		refreshStripTabs();
		rebuildFromModel();
	}
	showIndividualStrip(strip.id);
	emit saveRequested();
}

void MacroStripDock::removeIndividualStrip(const QString &id, bool returnToTabs)
{
	for (int i = 0; i < m_individualStrips.size(); ++i) {
		if (m_individualStrips[i].id != id)
			continue;
		if (returnToTabs && m_strips.size() >= 32)
			return;
		m_layoutHistory.remove(id);
		if (returnToTabs)
			m_strips.append(m_individualStrips[i]);
		m_linkedControlRecordsDirty = true;
		m_individualStrips.removeAt(i);
		syncIndividualDocks();
		refreshStripTabs();
		updateStripHeight();
		emit saveRequested();
		return;
	}
}

void MacroStripDock::setupUi()
{
	setObjectName("timeline-macro-strip-dock");
	// The labeled event bubbles are taller than the regular timeline toolbar.
	// Leave room for them even when a horizontal scrollbar is necessary.
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(6, 2, 6, 2);
	root->setSpacing(2);
	m_tabs = new QTabBar(this);
	m_tabs->setObjectName("macro-strip-tabs");
	m_tabs->setExpanding(false);
	m_tabs->setUsesScrollButtons(true);
	connect(m_tabs, &QTabBar::currentChanged, this, &MacroStripDock::selectStrip);
	root->addWidget(m_tabs);
	auto *strip = new QWidget(this);
	m_stripLayout = new QHBoxLayout(strip);
	m_stripLayout->setContentsMargins(0, 0, 0, 0);
	m_stripLayout->setSpacing(6);
	root->addWidget(strip, 1);

	m_addButton = new QPushButton(this);
	m_addButton->setText("+");
	m_addButton->setFixedSize(32, 32);
	connect(m_addButton, &QPushButton::clicked, this, &MacroStripDock::addButtonAtEnd);
	m_addButton->setObjectName("macro-strip-add");
	m_stripLayout->addWidget(m_addButton, 0, Qt::AlignCenter);

	m_scrollArea = new QScrollArea(this);
	m_scrollArea->setWidgetResizable(true);
	m_scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	m_scrollArea->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

	m_buttonContainer = new QWidget(m_scrollArea);
	m_buttonLayout = new MacroFlowLayout(m_buttonContainer);
	m_buttonLayout->setContentsMargins(0, 0, 0, 0);
	m_buttonLayout->setSpacing(0);
	m_buttonLayout->addStretch();

	m_scrollArea->setWidget(m_buttonContainer);
	m_scrollArea->viewport()->installEventFilter(this);
	m_buttonContainer->installEventFilter(this);
	strip->installEventFilter(this);
	m_stripLayout->addWidget(m_scrollArea, 1);
	refreshStripTabs();
}

void MacroStripDock::connectModel()
{
	connect(&m_model, &MacroButtonModel::modelChanged, this, [this] {
		auto &strip = m_strips[m_activeStrip];
		if (!m_restoringHistory) {
			auto &history = m_layoutHistory[strip.id];
			history.undo.append(strip.buttons);
			if (history.undo.size() > 32)
				history.undo.removeFirst();
			history.redo.clear();
		}
		strip.buttons = m_model.buttons();
		if (m_spacingEdit)
			emit saveRequested();
		else
			rebuildFromModel();
	});
}

void MacroStripDock::setObsExecutor(ObsExecutor *executor)
{
	m_executor = executor;
	for (auto child : std::as_const(m_individualDocks))
		if (child)
			child->setObsExecutor(executor);
}

void MacroStripDock::rebuildFromModel()
{
	stopLayoutAnimation();
	QLayoutItem *child;
	while ((child = m_buttonLayout->takeAt(0)) != nullptr) {
		if (child->widget()) {
			child->widget()->hide();
			child->widget()->deleteLater();
		}
		delete child;
	}

	const bool vertical = m_strips[m_activeStrip].vertical;
	m_stripLayout->setDirection(vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
	m_buttonLayout->setDirection(vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
	m_scrollArea->setVerticalScrollBarPolicy(vertical ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
	m_scrollArea->setAlignment(vertical ? Qt::AlignHCenter | Qt::AlignTop : Qt::AlignLeft | Qt::AlignVCenter);
	const auto buttons = m_model.buttons();
	for (int index = 0; index < buttons.size(); ++index) {
		const auto &b = buttons[index];
		QWidget *w;
		if (b.kind == MacroControlKind::Action) {
			auto *action = new MacroButtonWidget(b, m_buttonContainer);
			connect(action, &MacroButtonWidget::fireRequested, this, &MacroStripDock::onButtonFired);
			connectHeldAction(action);
			w = action;
		} else if (b.kind == MacroControlKind::ButtonGrid) {
			w = createGrid(b);
		} else if (b.kind == MacroControlKind::Morph) {
			w = createMorphWidget(b);
		} else {
			auto effective = b;
			if (effective.orientation == MacroOrientation::FollowStrip)
				effective.orientation = vertical ? MacroOrientation::Vertical
								 : MacroOrientation::Horizontal;
			w = createMacroParameterWidget(effective, m_buttonContainer,
						       [this](const MacroParameterBinding &binding, double value) {
							       emit parameterCommitted(binding, value);
						       });
		}
		w->setProperty("macro-control-id", b.id);
		w->setProperty("macro-bottom-caption", b.hasBottomCaption());
		w->setEnabled(!m_editLayout);
		w->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(w, &QWidget::customContextMenuRequested, this, [this, w, id = b.id](const QPoint &pos) {
			QPointer<MacroStripDock> safeThis(this);
			QMenu menu;
			QAction *edit = menu.addAction(QObject::tr("Edit"));
			QAction *display = menu.addAction(QObject::tr("Labels and appearance…"));
			QAction *links = nullptr;
			const auto current = m_model.findById(id);
			if (current)
				addActionModeMenu(menu, *current);
			if (current &&
			    (current->kind == MacroControlKind::Slider || current->kind == MacroControlKind::Knob))
				links = menu.addAction(QObject::tr("Linked parameters…"));
			QAction *left =
				menu.addAction(m_strips[m_activeStrip].vertical ? tr("Move Up") : tr("Move Left"));
			QAction *right =
				menu.addAction(m_strips[m_activeStrip].vertical ? tr("Move Down") : tr("Move Right"));
			menu.addSeparator();
			QAction *duplicate = menu.addAction(QObject::tr("Duplicate control"));
			duplicate->setObjectName("macro-duplicate-control");
			QAction *del = menu.addAction(QObject::tr("Delete"));
			QAction *picked = menu.exec(w->mapToGlobal(pos));
			if (!safeThis || !picked)
				return;
			if (picked->property("macro-action-mode").isValid()) {
				auto button = safeThis->m_model.findById(id);
				if (button && button->supportsActionMode()) {
					button->actionMode = MacroActionMode(picked->property("macro-action-mode").toInt());
					safeThis->m_model.replaceButtonById(id, *button);
				}
			} else if (picked == edit)
				safeThis->editButton(id);
			else if (picked == display)
				safeThis->editDisplay(id);
			else if (picked == links) {
				if (const auto current = safeThis->m_model.findById(id))
					if (const auto edited = editLinkedMacro(safeThis, *current))
						if (safeThis)
							safeThis->m_model.replaceButtonById(id, *edited);
			} else if (picked == left)
				safeThis->moveLeft(id);
			else if (picked == right)
				safeThis->moveRight(id);
			else if (picked == duplicate)
				safeThis->duplicateButton(id);
			else if (picked == del)
				safeThis->removeButton(id);
		});
		auto *grip = new StripLayoutGrip(m_buttonContainer, vertical, index == 0 ? 0 : 4, b.gapBefore);
		grip->setObjectName("macro-layout-grip-" + b.id);
		grip->setEditing(m_editLayout);
		// Capture the original control centers once, before the preview
		// changes layout. Crossing another center reorders the control.
		auto centers = std::make_shared<QList<QPoint>>();
		grip->started = [this, centers] {
			stopLayoutAnimation();
			centers->clear();
			for (int i = 0; i < m_buttonLayout->count(); ++i) {
				auto *control = m_buttonLayout->itemAt(i)->widget();
				if (control && control->property("macro-control-id").isValid()) {
					const auto point = control->mapToGlobal(control->rect().center());
					centers->append(point);
				}
			}
		};
		grip->committed = [this, centers, id = b.id, index, vertical](QPoint delta, int gap, bool spacingOnly) {
			if (!m_editLayout || index >= centers->size())
				return;
			const QPoint point = centers->at(index) + delta;
			int destination = index;
			if (!spacingOnly) {
				if (!vertical && m_strips[m_activeStrip].wrapRows) {
					// Pick the nearest row, then its nearest control center.
					auto distance = [&](int i) {
						const auto p = centers->at(i);
						return std::make_pair(qAbs(p.y() - point.y()), qAbs(p.x() - point.x()));
					};
					for (int i = 0; i < centers->size(); ++i)
						if (distance(i) < distance(destination))
							destination = i;
				} else {
					auto axis = [vertical](QPoint p) { return vertical ? p.y() : p.x(); };
					const int center = axis(point);
					while (destination > 0 && center < axis(centers->at(destination - 1)))
						--destination;
					while (destination + 1 < centers->size() &&
					       center > axis(centers->at(destination + 1)))
						++destination;
				}
			}
			commitLayoutDrag(id, destination, destination == index ? gap : 0);
		};
		m_buttonLayout->addWidget(grip);
		m_buttonLayout->addWidget(w, 0, vertical ? Qt::AlignHCenter : Qt::AlignVCenter);
	}
	m_buttonLayout->addStretch();
	updateStripHeight();
	m_actionFeedbackCursor = 0;
	emit saveRequested();
}

void MacroStripDock::updateStripHeight()
{
	const auto &strip = m_strips[m_activeStrip];
	const bool vertical = strip.vertical;
	const bool compact = strip.compact;
	const bool wrap = strip.wrapRows && !vertical;
	static_cast<MacroFlowLayout *>(m_buttonLayout)->setWrap(wrap);
	m_scrollArea->setVerticalScrollBarPolicy(vertical || wrap ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
	m_scrollArea->setAlignment(vertical ? Qt::AlignHCenter | Qt::AlignTop
					  : Qt::AlignLeft | (wrap ? Qt::AlignTop : Qt::AlignVCenter));
	for (int i = 0; i < m_buttonLayout->count(); ++i)
		if (auto *grip = dynamic_cast<StripLayoutGrip *>(m_buttonLayout->itemAt(i)->widget()))
			grip->setWrap(wrap);
	const int cellExtent = compact ? MacroButtonWidget::kCompactGridCellSize : MacroButtonWidget::kGridCellSize;
	const int minLabel = compact ? MacroButtonWidget::kCompactLabelHeight : MacroButtonWidget::kLabelHeight;
	const int minControl = compact ? MacroButtonWidget::kCompactControlHeight : MacroButtonWidget::kControlHeight;
	m_addButton->setFixedSize(compact ? 28 : 32, compact ? 28 : 32);
	m_stripLayout->setSpacing(compact ? 4 : 6);
	m_buttonContainer->setMinimumHeight(0);
	m_buttonContainer->setMaximumHeight(QWIDGETSIZE_MAX);
	m_scrollArea->setMinimumHeight(0);
	m_scrollArea->setMaximumHeight(QWIDGETSIZE_MAX);
	const int tabHeight = m_strips.size() > 1 ? m_tabs->sizeHint().height() + layout()->spacing() : 0;
	const auto margins = layout()->contentsMargins();
	QFont captionFont = font();
	captionFont.setPointSize(8);
	captionFont.setBold(true);
	const int baseLabel = std::max(minLabel, QFontMetrics(captionFont).height() + 2);
	captionFont.setBold(false);
	const int baseBottom = std::max(MacroButtonWidget::kBottomHeight, QFontMetrics(captionFont).height() + 2);
	int labelHeight = baseLabel, controlHeight = minControl, bottomHeight = 0;

	struct Rows {
		QWidget *widget;
		int label, control, bottom;
	};
	QList<Rows> controls;
	for (int i = 0; i < m_buttonLayout->count(); ++i) {
		auto *widget = m_buttonLayout->itemAt(i)->widget();
		if (!widget || !widget->property("macro-control-id").isValid())
			continue;
		int label = baseLabel, control = minControl;
		if (auto *action = qobject_cast<MacroButtonWidget *>(widget))
			action->setCompactMode(compact);
		else if (widget->objectName() == "macro-button-grid") {
			for (auto *cell : widget->findChildren<MacroButtonWidget *>())
				cell->setCompactMode(compact);
			auto *caption = static_cast<StableCaption *>(widget->findChild<QLabel *>("macro-grid-caption"));
			auto *bottomCaption =
				static_cast<StableCaption *>(widget->findChild<QLabel *>("macro-grid-bottom-caption"));
			label = std::max(label, QFontMetrics(macroCaptionFont(widget)).height() + 2);
			widget->setFixedWidth(std::max(
				{2 * cellExtent,
				 caption->text().isEmpty() ? 0 : std::min(220, caption->requiredWidth(caption->text())),
				 bottomCaption->text().isEmpty()
					 ? 0
					 : std::min(220, bottomCaption->requiredWidth(bottomCaption->text()))}));
			control = std::max(control, 2 * cellExtent);
		} else if (widget->objectName() == "macro-morph-widget") {
			const int extent = compact ? 26 : 32;
			for (auto *button : widget->findChildren<QPushButton *>())
				button->setFixedSize(extent, extent);
			auto *caption = static_cast<StableCaption *>(widget->findChild<QLabel *>("macro-grid-caption"));
			auto *bottomCaption = static_cast<StableCaption *>(widget->findChild<QLabel *>("macro-grid-bottom-caption"));
			widget->setFixedWidth(std::max({2 * extent + 2,
				std::min(220, caption->requiredWidth(caption->text())),
				std::min(220, bottomCaption->requiredWidth(bottomCaption->text()))}));
			control = std::max(control, extent);
		} else {
			setMacroParameterCompact(widget, compact);
			const auto required = macroParameterRequiredRows(widget);
			label = std::max(label, required.width());
			control = std::max(control, required.height());
		}
		const int bottom = widget->property("macro-bottom-caption").toBool() ? baseBottom : 0;
		controls.append({widget, label, control, bottom});
		labelHeight = std::max(labelHeight, label);
		controlHeight = std::max(controlHeight, control);
		bottomHeight = std::max(bottomHeight, bottom);
	}
	for (const auto &rows : controls) {
		auto *widget = rows.widget;
		const int label = vertical ? rows.label : labelHeight;
		const int control = vertical ? rows.control : controlHeight;
		const int bottom = vertical ? rows.bottom : bottomHeight;
		if (auto *action = qobject_cast<MacroButtonWidget *>(widget))
			action->setRowHeights(label, control, bottom);
		else if (widget->objectName() == "macro-button-grid" || widget->objectName() == "macro-morph-widget") {
			widget->findChild<QLabel *>("macro-grid-caption")->setFixedHeight(label);
			widget->findChild<QWidget *>("macro-grid-control-row")->setFixedHeight(control);
			auto *caption = widget->findChild<QLabel *>("macro-grid-bottom-caption");
			caption->setFixedHeight(bottom);
			caption->setVisible(bottom > 0);
			widget->setFixedHeight(label + control + bottom);
		} else
			setMacroParameterRows(widget, label, control, bottom);
	}
	if (vertical) {
		auto policy = m_buttonContainer->sizePolicy();
		policy.setHeightForWidth(false);
		m_buttonContainer->setSizePolicy(policy);
		setMinimumHeight(tabHeight + m_addButton->height() + 48 + margins.top() + margins.bottom());
		return;
	}
	const int contentHeight = labelHeight + controlHeight + bottomHeight;
	if (wrap) {
		// The scroll area requests height-for-width; allow scrolling instead
		// of forcing the dock taller than the available OBS workspace.
		m_buttonContainer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
		auto policy = m_buttonContainer->sizePolicy();
		policy.setHeightForWidth(true);
		m_buttonContainer->setSizePolicy(policy);
		setMinimumHeight(tabHeight + qMax(contentHeight, m_addButton->height()) +
				 margins.top() + margins.bottom() + 2 * m_scrollArea->frameWidth());
		m_buttonLayout->invalidate();
		m_buttonContainer->updateGeometry();
		return;
	}
	auto policy = m_buttonContainer->sizePolicy();
	policy.setHeightForWidth(false);
	m_buttonContainer->setSizePolicy(policy);
	m_buttonContainer->setFixedHeight(contentHeight);
	// Reserve the native scrollbar without clipping its controls at narrow widths.
	const int scrollHeight = contentHeight + m_scrollArea->horizontalScrollBar()->sizeHint().height() +
				 2 * m_scrollArea->frameWidth();
	m_scrollArea->setFixedHeight(scrollHeight);
	setMinimumHeight(tabHeight + std::max(scrollHeight, m_addButton->height()) + margins.top() + margins.bottom());
}

void MacroStripDock::setEditLayout(bool editing)
{
	if (m_editLayout == editing)
		return;
	stopLayoutAnimation();
	m_editLayout = editing;
	for (int i = 0; i < m_buttonLayout->count(); ++i) {
		auto *widget = m_buttonLayout->itemAt(i)->widget();
		if (auto *grip = dynamic_cast<StripLayoutGrip *>(widget))
			grip->setEditing(editing);
		else if (widget)
			widget->setEnabled(!editing);
	}
	m_addButton->setText(editing ? tr("✓") : QStringLiteral("+"));
	m_addButton->setToolTip(editing ? tr("Layout edit mode — open menu to finish")
					: tr("Add controls and manage strips"));
}

MacroStripDock::LayoutSnapshot MacroStripDock::captureLayout() const
{
	LayoutSnapshot snapshot;
	for (const auto &button : m_model.buttons())
		snapshot.append({button.id, button.gapBefore});
	return snapshot;
}

void MacroStripDock::restoreLayout(bool redo)
{
	auto &history = m_layoutHistory[m_strips[m_activeStrip].id];
	auto &source = redo ? history.redo : history.undo;
	auto &destination = redo ? history.undo : history.redo;
	if (source.isEmpty())
		return;
	stopLayoutAnimation();
	const auto before = controlPositions();
	const auto current = m_model.buttons();
	const auto snapshot = source.takeLast();
	destination.append(current);
	const QScopedValueRollback<bool> guard(m_restoringHistory, true);
	m_model.setButtons(snapshot);
	emit m_model.modelChanged();
	animateLayout(before);
}

void MacroStripDock::applyLayout(const LayoutSnapshot &snapshot)
{
	auto buttons = m_model.buttons();
	if (snapshot.size() != buttons.size())
		return;
	QList<MacroButton> ordered;
	for (const auto &entry : snapshot) {
		const auto &id = entry.first;
		const auto gap = entry.second;
		auto it = std::find_if(buttons.begin(), buttons.end(), [&](const auto &b) { return b.id == id; });
		if (it == buttons.end())
			return;
		auto button = *it;
		button.gapBefore = gap;
		ordered.append(button);
		buttons.erase(it);
	}
	stopLayoutAnimation();
	const auto before = controlPositions();
	m_model.setButtons(ordered);
	emit m_model.modelChanged();
	animateLayout(before);
}

QHash<QString, QPoint> MacroStripDock::controlPositions() const
{
	QHash<QString, QPoint> result;
	if (!m_editLayout || !isVisible())
		return result;
	m_buttonLayout->activate();
	for (int i = 0; i < m_buttonLayout->count(); ++i)
		if (auto *widget = m_buttonLayout->itemAt(i)->widget()) {
			const auto id = widget->property("macro-control-id").toString();
			if (!id.isEmpty())
				result.insert(id, widget->pos());
		}
	return result;
}

void MacroStripDock::animateLayout(const QHash<QString, QPoint> &before)
{
	if (before.isEmpty() || !m_editLayout || !isVisible())
		return;
	const int duration = style()->styleHint(QStyle::SH_Widget_Animation_Duration);
	if (duration <= 0)
		return;
	m_buttonLayout->activate();
	auto *overlay = new StripReorderOverlay(m_buttonContainer);
	const QRect visible(m_buttonContainer->mapFrom(m_scrollArea->viewport(), QPoint()),
			    m_scrollArea->viewport()->size());
	int count = 0;
	for (int i = 0; i < m_buttonLayout->count() && count < 16; ++i) {
		auto *widget = m_buttonLayout->itemAt(i)->widget();
		if (!widget)
			continue;
		const auto id = widget->property("macro-control-id").toString();
		if (!before.contains(id) || before.value(id) == widget->pos())
			continue;
		if (!visible.intersects(widget->geometry()) &&
		    !visible.intersects(QRect(before.value(id), widget->size())))
			continue;
		widget->show();
		overlay->add(widget, before.value(id));
		++count;
	}
	if (overlay->empty()) {
		delete overlay;
		return;
	}
	m_layoutOverlay = overlay;
	overlay->start(qMin(120, duration));
}

void MacroStripDock::stopLayoutAnimation()
{
	if (auto *overlay = dynamic_cast<StripReorderOverlay *>(m_layoutOverlay.data()))
		overlay->finish();
	m_layoutOverlay.clear();
}

void MacroStripDock::refreshActionFeedback()
{
	if (m_actionFeedbackSuspended || !isVisible())
		return;
	using State = MacroButtonWidget::ActionState;
	const auto widgets = m_buttonContainer->findChildren<MacroButtonWidget *>();
	if (widgets.isEmpty())
		return;
	// One bounded GUI-thread poll per visible dock; no render/audio callbacks.
	OBSSourceAutoRelease current(obs_frontend_get_current_scene());
	for (int n = 0; n < qMin(16, int(widgets.size())); ++n) {
		auto *widget = widgets[m_actionFeedbackCursor++ % widgets.size()];
		m_actionFeedbackCursor %= widgets.size();
		if (!widget->isVisible() || widget->visibleRegion().isEmpty())
			continue;
		const auto button = widget->button();
		State state = State::Unknown;
		if (!button.id.isEmpty()) {
			switch (button.type) {
			case TimelineEventType::SceneSwitch: {
				OBSSourceAutoRelease target(obs_get_source_by_name(button.sourceName.toUtf8().constData()));
				state = !target || obs_source_removed(target) || !obs_source_is_scene(target)
						? State::Unavailable
						: current == target ? State::Active : State::Inactive;
				break;
			}
			case TimelineEventType::SourceShow:
			case TimelineEventType::SourceHide:
				if (SceneItemTarget::isExplicit(button.data)) {
					state = State::Unavailable;
					SceneItemTarget::withExact(button.data, [&](obs_sceneitem_t *item) {
						state = obs_sceneitem_visible(item) ==
									(button.type == TimelineEventType::SourceShow)
								? State::Active : State::Inactive;
					});
				}
				break;
			case TimelineEventType::FilterEnable:
			case TimelineEventType::FilterDisable:
				if (FilterTarget::isExplicit(button.data)) {
					OBSSourceAutoRelease filter(FilterTarget::resolve(button.data));
					state = !filter ? State::Unavailable
						: obs_source_enabled(filter) == (button.type == TimelineEventType::FilterEnable)
							? State::Active : State::Inactive;
				}
				break;
			default:
				break;
			}
		}
		widget->setActionState(state);
	}
}

void MacroStripDock::suspendActionFeedback(bool suspended)
{
	m_actionFeedbackSuspended = suspended;
	if (suspended) {
		m_actionFeedbackTimer.stop();
		for (auto *widget : m_buttonContainer->findChildren<MacroButtonWidget *>()) {
			widget->cancelHold();
			widget->setActionState(MacroButtonWidget::ActionState::Unknown);
		}
	} else if (isVisible()) {
		refreshActionFeedback();
		m_actionFeedbackTimer.start();
	}
	for (auto child : std::as_const(m_individualDocks))
		if (child)
			child->suspendActionFeedback(suspended);
}

void MacroStripDock::showEvent(QShowEvent *event)
{
	QWidget::showEvent(event);
	if (!m_actionFeedbackSuspended) {
		refreshActionFeedback();
		m_actionFeedbackTimer.start();
	}
}

void MacroStripDock::hideEvent(QHideEvent *event)
{
	m_actionFeedbackTimer.stop();
	stopLayoutAnimation();
	QWidget::hideEvent(event);
}

bool MacroStripDock::eventFilter(QObject *object, QEvent *event)
{
	if (m_scrollArea && object == m_scrollArea->viewport() && event->type() == QEvent::Resize)
		stopLayoutAnimation();
	if (m_scrollArea && event->type() == QEvent::ContextMenu &&
	    (object == m_buttonContainer || object == m_scrollArea->viewport() ||
	     object == m_addButton->parentWidget())) {
		auto *area = static_cast<QWidget *>(object);
		auto *context = static_cast<QContextMenuEvent *>(event);
		// A propagated event from a live control must not become a strip menu.
		for (auto *child = area->childAt(context->pos()); child && child != area; child = child->parentWidget())
			if (child->property("macro-control-id").isValid() || child == m_addButton ||
			    (m_editLayout && child->objectName().startsWith("macro-layout-grip-")))
				return QWidget::eventFilter(object, event);
		context->accept();
		showStripMenu(context->globalPos(), true);
		return true;
	}
	return QWidget::eventFilter(object, event);
}

void MacroStripDock::commitLayoutDrag(const QString &id, int destination, int gap)
{
	auto buttons = m_model.buttons();
	int index = -1;
	for (int i = 0; i < buttons.size(); ++i)
		if (buttons[i].id == id)
			index = i;
	if (index < 0 || destination < 0 || destination >= buttons.size())
		return;
	gap = qBound(0, gap, MacroButton::MaxGap);
	if (index == destination) {
		if (buttons[index].gapBefore == gap)
			return;
		buttons[index].gapBefore = gap;
		// Commit the preview without rebuilding or discarding control state.
		const QScopedValueRollback<bool> guard(m_spacingEdit, true);
		m_model.replaceButtonById(id, buttons[index]);
		return;
	}
	auto snapshot = captureLayout();
	auto moved = snapshot.takeAt(index);
	moved.second = gap;
	snapshot.insert(destination, moved);
	applyLayout(snapshot);
}

void MacroStripDock::refreshStripTabs()
{
	const QSignalBlocker block(m_tabs);
	while (m_tabs->count())
		m_tabs->removeTab(0);
	for (const auto &strip : m_strips)
		m_tabs->addTab(strip.name);
	m_tabs->setCurrentIndex(m_activeStrip);
	m_tabs->setVisible(m_strips.size() > 1);
}

void MacroStripDock::selectStrip(int index)
{
	if (index < 0 || index >= m_strips.size() || index == m_activeStrip)
		return;
	m_strips[m_activeStrip].buttons = m_model.buttons();
	m_activeStrip = index;
	m_model.setButtons(m_strips[index].buttons);
	refreshStripTabs();
	rebuildFromModel();
}

void MacroStripDock::addStrip()
{
	if (m_strips.size() >= 32)
		return;
	bool ok = false;
	const auto name = QInputDialog::getText(this, tr("New macro strip"), tr("Name"), QLineEdit::Normal,
						tr("Strip %1").arg(m_strips.size() + 1), &ok)
				  .trimmed();
	if (!ok || name.isEmpty())
		return;
	MacroStripDefinition strip;
	strip.name = name;
	strip.vertical = m_strips[m_activeStrip].vertical;
	strip.compact = m_strips[m_activeStrip].compact;
	strip.wrapRows = m_strips[m_activeStrip].wrapRows;
	m_strips.append(strip);
	selectStrip(m_strips.size() - 1);
}

void MacroStripDock::renameStrip()
{
	bool ok = false;
	const auto name = QInputDialog::getText(this, tr("Rename strip"), tr("Name"), QLineEdit::Normal,
						m_strips[m_activeStrip].name, &ok)
				  .trimmed();
	if (!ok || name.isEmpty() || name == m_strips[m_activeStrip].name)
		return;
	m_strips[m_activeStrip].name = name;
	refreshStripTabs();
	updateStripHeight();
	emit saveRequested();
}

void MacroStripDock::setStripVertical(bool vertical)
{
	if (m_strips[m_activeStrip].vertical == vertical)
		return;
	m_strips[m_activeStrip].vertical = vertical;
	rebuildFromModel();
}

void MacroStripDock::setStripCompact(bool compact)
{
	if (m_strips[m_activeStrip].compact == compact)
		return;
	stopLayoutAnimation();
	m_strips[m_activeStrip].compact = compact;
	// Resize in place so unsent text and the current control state survive.
	updateStripHeight();
	emit saveRequested();
}

void MacroStripDock::removeStrip()
{
	if (m_strips.size() <= 1)
		return;
	if (QMessageBox::question(this, tr("Remove strip"), tr("Delete this strip and all its controls?")) !=
	    QMessageBox::Yes)
		return;
	m_layoutHistory.remove(m_strips[m_activeStrip].id);
	m_strips.removeAt(m_activeStrip);
	m_activeStrip = std::min(m_activeStrip, int(m_strips.size()) - 1);
	m_model.setButtons(m_strips[m_activeStrip].buttons);
	refreshStripTabs();
	rebuildFromModel();
}

QWidget *MacroStripDock::createMorphWidget(const MacroButton &button)
{
	auto *widget = new QWidget(m_buttonContainer);
	widget->setObjectName("macro-morph-widget");
	widget->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	auto *layout = new QVBoxLayout(widget);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	auto *caption = new StableCaption(widget, false);
	caption->setObjectName("macro-grid-caption");
	caption->setText(button.label.isEmpty() ? tr("A/B morph") : button.label);
	caption->setAlignment(Qt::AlignCenter);
	layout->addWidget(caption);
	auto *row = new QWidget(widget);
	row->setObjectName("macro-grid-control-row");
	auto *pair = new QHBoxLayout(row);
	pair->setContentsMargins(0, 0, 0, 0);
	pair->setSpacing(2);
	pair->addStretch();
	for (const QString &slot : {QStringLiteral("a"), QStringLiteral("b")}) {
		auto *key = new QPushButton(slot.toUpper(), row);
		key->setObjectName("macro-morph-" + slot);
		key->setToolTip(tr("Recall saved look %1").arg(slot.toUpper()));
		connect(key, &QPushButton::clicked, this, [this, button, slot] {
			if (!m_editLayout && !m_actionFeedbackSuspended)
				emit morphRequested(button.morphTarget, slot, button.morphDuration, button.morphEasing);
		});
		connect(this, &MacroStripDock::morphStatusChanged, key, [key, button, slot](const QString &target,
											 const QString &status) {
			if (target == button.morphTarget)
				key->setToolTip(tr("Recall saved look %1 — %2").arg(slot.toUpper(), status));
		});
		pair->addWidget(key, 0, Qt::AlignVCenter);
	}
	pair->addStretch();
	layout->addWidget(row);
	auto *bottom = new StableCaption(widget, true);
	bottom->setObjectName("macro-grid-bottom-caption");
	bottom->setText(button.bottomLabel);
	bottom->setAlignment(Qt::AlignCenter);
	layout->addWidget(bottom);
	return widget;
}

void MacroStripDock::editMorphWidget(const QString &id)
{
	auto current = m_model.findById(id);
	if (!id.isEmpty() && (!current || current->kind != MacroControlKind::Morph))
		return;
	const auto available = LinkedControl::choices(m_workspaceOwner ? m_workspaceOwner.data() : this);
	if (available.isEmpty()) {
		QMessageBox::information(this, tr("A/B morph"), tr("Link a slider or knob to multiple parameters first."));
		return;
	}
	MacroButton button = current.value_or(MacroButton{});
	button.kind = MacroControlKind::Morph;
	QDialog dialog(this);
	dialog.setWindowTitle(tr("A/B morph control"));
	auto *form = new QFormLayout(&dialog);
	auto *label = new QLineEdit(button.label, &dialog);
	label->setPlaceholderText(tr("A/B morph"));
	form->addRow(tr("Label"), label);
	auto *target = new QComboBox(&dialog);
	target->setObjectName("macro-morph-target");
	for (const auto &choice : available)
		target->addItem(choice.label, choice.id);
	if (!button.morphTarget.isEmpty()) {
		if (target->findData(button.morphTarget) < 0)
			target->addItem(tr("Missing linked control"), button.morphTarget);
		target->setCurrentIndex(target->findData(button.morphTarget));
	}
	form->addRow(tr("Linked control"), target);
	auto *duration = new QSpinBox(&dialog);
	duration->setRange(250, 30000);
	duration->setSingleStep(250);
	duration->setSuffix(" ms");
	duration->setValue(button.morphDuration);
	form->addRow(tr("Duration"), duration);
	auto *curve = new QComboBox(&dialog);
	for (const auto &value : {"linear", "ease-in", "ease-out", "ease-in-out"})
		curve->addItem(value);
	curve->setCurrentText(button.morphEasing);
	form->addRow(tr("Curve"), curve);
	auto *hint = new QLabel(tr("Capture looks A and B in Tools → Timeline Production Morph. "
				  "These buttons recall those saved looks without opening the dialog."), &dialog);
	hint->setWordWrap(true);
	form->addRow(hint);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	form->addRow(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	const auto bank = m_strips[m_activeStrip].id;
	if (dialog.exec() != QDialog::Accepted || bank != m_strips[m_activeStrip].id)
		return;
	button.label = label->text().trimmed();
	button.morphTarget = target->currentData().toString();
	button.morphDuration = duration->value();
	button.morphEasing = curve->currentText();
	if (!button.validMorph())
		return;
	if (id.isEmpty())
		m_model.addButton(button);
	else
		m_model.replaceButtonById(id, button);
}

QWidget *MacroStripDock::createGrid(const MacroButton &button)
{
	auto *widget = new QWidget(m_buttonContainer);
	widget->setObjectName("macro-button-grid");
	auto *outer = new QVBoxLayout(widget);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->setSpacing(0);
	auto *caption = new StableCaption(widget);
	caption->setText(button.label);
	caption->setObjectName("macro-grid-caption");
	caption->setAlignment(Qt::AlignCenter);
	caption->setTextFormat(Qt::PlainText);
	QFont font = caption->font();
	font.setPointSize(8);
	font.setBold(true);
	caption->setFont(font);
	caption->setFixedHeight(MacroButtonWidget::kLabelHeight);
	outer->addWidget(caption);
	auto *controlRow = new QWidget(widget);
	controlRow->setObjectName("macro-grid-control-row");
	auto *rowLayout = new QVBoxLayout(controlRow);
	rowLayout->setContentsMargins(0, 0, 0, 0);
	rowLayout->setSpacing(0);
	auto *grid = new QGridLayout;
	grid->setSpacing(0);
	for (int i = 0; i < 4; ++i) {
		MacroButton action;
		action.id.clear();
		if (size_t(i) < button.gridActions.size())
			action = button.gridActions[i];
		const bool empty = action.id.isEmpty();
		auto *cell = new MacroButtonWidget(action, widget);
		cell->setGridCell(empty, i);
		connectHeldAction(cell);
		cell->setObjectName(QStringLiteral("macro-grid-cell-%1").arg(i));
		grid->addWidget(cell, i / 2, i % 2);
		connect(cell, &MacroButtonWidget::fireRequested, this,
			[this, bank = m_strips[m_activeStrip].id, id = button.id, i, empty](const MacroButton &action) {
				if (m_editLayout || bank != m_strips[m_activeStrip].id)
					return;
				if (empty)
					QMetaObject::invokeMethod(
						this,
						[this, bank, id, i] {
							if (bank == m_strips[m_activeStrip].id)
								editGridCell(id, i);
						},
						Qt::QueuedConnection);
				else
					onButtonFired(action);
			});
		cell->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(cell, &QWidget::customContextMenuRequested, this,
			[this, cell, id = button.id, i, empty](QPoint pos) {
				QMenu menu;
				auto *edit = menu.addAction(tr("Assign / edit action…"));
				if (!empty)
					addActionModeMenu(menu, cell->button());
				auto *clear = menu.addAction(tr("Clear action"));
				auto *themeColor = menu.addAction(tr("Use theme color"));
				themeColor->setEnabled(!empty);
				clear->setEnabled(!empty);
				menu.addSeparator();
				auto *appearance = menu.addAction(tr("Grid labels and appearance…"));
				auto *duplicate = menu.addAction(tr("Duplicate grid"));
				duplicate->setObjectName("macro-duplicate-grid");
				auto *deleteGrid = menu.addAction(tr("Delete grid…"));
				auto *picked = menu.exec(cell->mapToGlobal(pos));
				if (picked && picked->property("macro-action-mode").isValid()) {
					auto current = m_model.findById(id);
					if (current && size_t(i) < current->gridActions.size() &&
					    current->gridActions[i].supportsActionMode()) {
						current->gridActions[i].actionMode =
							MacroActionMode(picked->property("macro-action-mode").toInt());
						m_model.replaceButtonById(id, *current);
					}
				} else if (picked == edit)
					editGridCell(id, i);
				else if (picked == themeColor) {
					auto current = m_model.findById(id);
					if (current && current->kind == MacroControlKind::ButtonGrid &&
					    size_t(i) < current->gridActions.size() &&
					    !current->gridActions[i].id.isEmpty()) {
						current->gridActions[i].themeGridColor = true;
						m_model.replaceButtonById(id, *current);
					}
				} else if (picked == appearance)
					editDisplay(id);
				else if (picked == duplicate)
					duplicateButton(id);
				else if (picked == deleteGrid) {
					if (QMessageBox::question(this, tr("Delete grid"),
								  tr("Delete all four action slots?")) ==
					    QMessageBox::Yes)
						removeButton(id);
				} else if (picked == clear) {
					auto current = m_model.findById(id);
					if (current && current->kind == MacroControlKind::ButtonGrid &&
					    size_t(i) < current->gridActions.size()) {
						current->gridActions[i] = MacroButton{};
						current->gridActions[i].id.clear();
						m_model.replaceButtonById(id, *current);
					}
				}
			});
	}
	rowLayout->addLayout(grid);
	rowLayout->setAlignment(grid, Qt::AlignCenter);
	controlRow->setFixedHeight(2 * MacroButtonWidget::kGridCellSize);
	outer->addWidget(controlRow);
	auto *bottom = new StableCaption(widget, true);
	bottom->setText(button.bottomLabel);
	bottom->setObjectName("macro-grid-bottom-caption");
	bottom->setAlignment(Qt::AlignCenter);
	bottom->setTextFormat(Qt::PlainText);
	font.setBold(false);
	bottom->setFont(font);
	bottom->setFixedHeight(button.hasBottomCaption() ? MacroButtonWidget::kBottomHeight : 0);
	bottom->setVisible(button.hasBottomCaption());
	outer->addWidget(bottom);
	widget->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	return widget;
}

void MacroStripDock::editGridCell(const QString &id, int index)
{
	auto current = m_model.findById(id);
	if (m_editLayout || !current || current->kind != MacroControlKind::ButtonGrid || index < 0 || index >= 4)
		return;
	const auto bank = m_strips[m_activeStrip].id;
	while (current->gridActions.size() < 4) {
		MacroButton empty;
		empty.id.clear();
		current->gridActions.push_back(empty);
	}
	auto action = current->gridActions[index];
	TimelineEvent event;
	event.id = action.id;
	event.type = action.type;
	event.sourceName = action.sourceName;
	event.filterName = action.filterName;
	event.data = action.data;
	event.color = action.color;
	event.label = action.label;
	std::unique_ptr<EventEditor> editor;
	if (action.id.isEmpty())
		editor = std::make_unique<EventEditor>(0.0, this, false);
	else
		editor = std::make_unique<EventEditor>(event, this, false);
	editor->configureGridColor(MacroButtonWidget::gridDefaultColor(palette(), index),
				   action.id.isEmpty() || action.themeGridColor);
	if (editor->exec() != QDialog::Accepted || bank != m_strips[m_activeStrip].id || m_editLayout)
		return;
	editor->getUpdatedEvent(event);
	auto latest = m_model.findById(id);
	if (!latest || latest->kind != MacroControlKind::ButtonGrid)
		return;
	if (action.id.isEmpty())
		action.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	action.type = event.type;
	action.sourceName = event.sourceName;
	action.filterName = event.filterName;
	action.data = event.data.toString();
	action.color = event.color;
	action.themeGridColor = editor->usesGridColor();
	action.label = event.label.isEmpty() ? event.sourceName : event.label;
	while (latest->gridActions.size() < 4) {
		MacroButton empty;
		empty.id.clear();
		latest->gridActions.push_back(empty);
	}
	if (!action.supportsActionMode())
		action.actionMode = MacroActionMode::Click;
	latest->gridActions[index] = action;
	m_model.replaceButtonById(id, *latest);
}

void MacroStripDock::editGrid(const QString &id)
{
	auto button = m_model.findById(id);
	if (!button || button->kind != MacroControlKind::ButtonGrid)
		return;
	QMenu menu(this);
	for (int i = 0; i < 4; ++i) {
		auto *action = menu.addAction(tr("Edit button %1…").arg(i + 1));
		action->setData(i);
	}
	if (auto *selected = menu.exec(QCursor::pos()))
		editGridCell(id, selected->data().toInt());
}

void MacroStripDock::connectHeldAction(MacroButtonWidget *widget)
{
	const auto button = widget->button();
	if (button.actionMode != MacroActionMode::Hold || !button.supportsActionMode())
		return;
	const bool desired = button.type == TimelineEventType::SourceShow || button.type == TimelineEventType::FilterEnable;
	auto previous = std::make_shared<std::optional<bool>>();
	connect(widget, &MacroButtonWidget::holdStarted, this, [this, button, desired, previous] {
		if (m_editLayout || !m_executor || m_actionFeedbackSuspended || heldTargets.contains(button.data))
			return;
		*previous = exactActionValue(button);
		if (!*previous)
			return;
		heldTargets.insert(button.data);
		if (**previous != desired && !setExactActionValue(button, desired)) {
			previous->reset();
			heldTargets.remove(button.data);
		}
	});
	auto release = [button, desired, previous] {
		if (!*previous)
			return;
		const bool initial = **previous;
		previous->reset();
		heldTargets.remove(button.data);
		const auto current = exactActionValue(button);
		if (initial != desired && current && *current == desired)
			setExactActionValue(button, initial);
	};
	connect(widget, &MacroButtonWidget::holdEnded, this, release);
	connect(widget, &QObject::destroyed, this, release);
}

void MacroStripDock::onButtonFired(const MacroButton &button)
{
	if (m_editLayout || !m_executor || button.kind != MacroControlKind::Action || m_actionFeedbackSuspended)
		return;
	if (button.actionMode != MacroActionMode::Click) {
		if (button.actionMode == MacroActionMode::Latch && !heldTargets.contains(button.data))
			if (const auto current = exactActionValue(button))
				setExactActionValue(button, !*current);
		return;
	}
	TimelineEvent evt;
	evt.id = button.id;
	evt.type = button.type;
	evt.sourceName = button.sourceName;
	evt.filterName = button.filterName;
	evt.data = button.data;
	evt.color = button.color;
	evt.label = button.label;
	m_executor->executeEventStart(evt);
}

void MacroStripDock::addButtonAtEnd()
{
	showStripMenu(m_addButton->mapToGlobal(QPoint(0, m_addButton->height())), false);
}

void MacroStripDock::showStripMenu(const QPoint &globalPosition, bool contextMenu)
{
	QMenu menu(this);
	auto *add = contextMenu ? menu.addMenu(tr("Add")) : &menu;
	if (contextMenu)
		add->setObjectName("macro-context-add");
	auto *action = add->addAction(tr("Action button"));
	auto *parameter = add->addAction(tr("Parameter control…"));
	auto *xy = add->addAction(tr("XY controller…"));
	auto *grid = add->addAction(tr("2 × 2 action buttons"));
	auto *morph = add->addAction(tr("A/B morph control…"));
	morph->setObjectName("macro-add-morph");
	grid->setObjectName("macro-add-grid");
	menu.addSeparator();
	auto *editLayout = menu.addAction(m_editLayout ? tr("Finish editing layout") : tr("Edit layout"));
	editLayout->setObjectName("macro-strip-edit-layout");
	editLayout->setCheckable(true);
	editLayout->setChecked(m_editLayout);
	auto *undo = menu.addAction(tr("Undo control edit"));
	undo->setObjectName("macro-layout-undo");
	auto *redo = menu.addAction(tr("Redo control edit"));
	redo->setObjectName("macro-layout-redo");
	const auto history = m_layoutHistory.value(m_strips[m_activeStrip].id);
	undo->setEnabled(!history.undo.isEmpty());
	redo->setEnabled(!history.redo.isEmpty());
	auto *newStrip = menu.addAction(tr("New strip…"));
	newStrip->setVisible(!m_workspaceOwner);
	newStrip->setEnabled(m_strips.size() < 32);
	newStrip->setObjectName("macro-add-strip");
	auto *individual = menu.addAction(tr("New individual dock…"));
	individual->setObjectName("macro-add-individual");
	individual->setVisible(!m_workspaceOwner);
	individual->setEnabled(m_individualStrips.size() < 32);
	auto *detach = menu.addAction(tr("Move current strip to individual dock"));
	detach->setObjectName("macro-detach-strip");
	detach->setVisible(!m_workspaceOwner);
	detach->setEnabled(m_strips.size() > 1 && m_individualStrips.size() < 32);
	auto *returnToTabs = menu.addAction(tr("Move strip back to tabs"));
	returnToTabs->setObjectName("macro-reattach-strip");
	returnToTabs->setVisible(bool(m_workspaceOwner));
	returnToTabs->setEnabled(m_workspaceOwner && m_workspaceOwner->m_strips.size() < 32);
	auto *show = menu.addMenu(tr("Show individual dock"));
	show->menuAction()->setVisible(!m_workspaceOwner && !m_individualStrips.isEmpty());
	for (const auto &strip : std::as_const(m_individualStrips)) {
		auto *entry = show->addAction(strip.name);
		entry->setData(strip.id);
	}
	auto *rename = menu.addAction(tr("Rename strip…"));
	auto *orientation = menu.addAction(tr("Vertical strip"));
	orientation->setCheckable(true);
	orientation->setChecked(m_strips[m_activeStrip].vertical);
	orientation->setObjectName("macro-strip-vertical");
	auto *compact = menu.addAction(tr("Compact mode"));
	compact->setObjectName("macro-strip-compact");
	compact->setCheckable(true);
	compact->setChecked(m_strips[m_activeStrip].compact);
	auto *wrap = menu.addAction(tr("Wrap controls into rows"));
	wrap->setObjectName("macro-strip-wrap");
	wrap->setCheckable(true);
	wrap->setChecked(m_strips[m_activeStrip].wrapRows);
	wrap->setEnabled(!m_strips[m_activeStrip].vertical);
	auto *remove = menu.addAction(tr("Remove strip…"));
	remove->setEnabled(m_workspaceOwner || m_strips.size() > 1);
	auto *chosen = menu.exec(globalPosition);
	if (chosen == action)
		showAddEditor();
	else if (chosen == morph)
		editMorphWidget();
	else if (chosen == grid) {
		MacroButton b;
		b.kind = MacroControlKind::ButtonGrid;
		b.gridActions.resize(4);
		for (auto &action : b.gridActions)
			action.id.clear();
		m_model.addButton(b);
	} else if (chosen == editLayout) {
		setEditLayout(editLayout->isChecked());
	} else if (chosen == undo || chosen == redo) {
		restoreLayout(chosen == redo);
	} else if (chosen == newStrip) {
		addStrip();
	} else if (chosen == individual) {
		addIndividualStrip(false);
	} else if (chosen == detach) {
		addIndividualStrip(true);
	} else if (chosen == returnToTabs && m_workspaceOwner) {
		auto owner = m_workspaceOwner;
		const auto id = m_strips.first().id;
		QMetaObject::invokeMethod(
			owner,
			[owner, id] {
				if (owner)
					owner->removeIndividualStrip(id, true);
			},
			Qt::QueuedConnection);
	} else if (chosen && show->actions().contains(chosen)) {
		showIndividualStrip(chosen->data().toString());
	} else if (chosen == rename) {
		renameStrip();
	} else if (chosen == orientation) {
		setStripVertical(orientation->isChecked());
	} else if (chosen == compact) {
		setStripCompact(compact->isChecked());
	} else if (chosen == wrap) {
		stopLayoutAnimation();
		m_strips[m_activeStrip].wrapRows = wrap->isChecked();
		updateStripHeight();
		emit saveRequested();
	} else if (chosen == remove) {
		if (m_workspaceOwner) {
			if (QMessageBox::question(this, tr("Remove individual strip"),
						  tr("Delete this strip and its controls?")) == QMessageBox::Yes) {
				auto owner = m_workspaceOwner;
				const auto id = m_strips.first().id;
				QMetaObject::invokeMethod(
					owner,
					[owner, id] {
						if (owner)
							owner->removeIndividualStrip(id, false);
					},
					Qt::QueuedConnection);
			}
		} else {
			removeStrip();
		}
	} else if (chosen == parameter || chosen == xy) {
		MacroButton initial;
		initial.kind = chosen == xy ? MacroControlKind::XY : MacroControlKind::Slider;
		if (auto edited = editMacroParameter(this, initial))
			m_model.addButton(*edited);
	}
}

void MacroStripDock::showAddEditor()
{
	EventEditor editor(0.0, this, false);
	if (editor.exec() != QDialog::Accepted)
		return;

	TimelineEvent evt;
	editor.getUpdatedEvent(evt);

	MacroButton b;
	b.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	b.type = evt.type;
	b.sourceName = evt.sourceName;
	b.filterName = evt.filterName;
	b.color = evt.color;
	b.label = evt.label;
	if (evt.data.canConvert<QString>())
		b.data = evt.data.toString();
	if (b.label.isEmpty())
		b.label = b.sourceName;
	m_model.addButton(b);
}

void MacroStripDock::editButton(const QString &id)
{
	showEditEditor(id);
}

void MacroStripDock::editDisplay(const QString &id)
{
	auto existing = m_model.findById(id);
	if (!existing)
		return;
	QDialog dialog(this);
	dialog.setWindowTitle(tr("Labels and appearance"));
	auto *form = new QFormLayout(&dialog);
	auto *top = new QLineEdit(existing->label, &dialog);
	top->setObjectName("macro-display-top");
	top->setPlaceholderText(tr("Automatic label"));
	form->addRow(tr("Top label"), top);
	auto *mode = new QComboBox(&dialog);
	mode->setObjectName("macro-display-bottom-mode");
	mode->addItem(tr("None"), 0);
	mode->addItem(tr("Custom text"), 1);
	if (existing->supportsLiveCaption())
		mode->addItem(tr("Live value"), 2);
	mode->setCurrentIndex(mode->findData(existing->showsLiveCaption()      ? 2
					     : existing->bottomLabel.isEmpty() ? 0
									       : 1));
	form->addRow(tr("Bottom row"), mode);
	auto *bottom = new QLineEdit(existing->bottomLabel, &dialog);
	bottom->setObjectName("macro-display-bottom");
	form->addRow(tr("Bottom text"), bottom);
	auto updateMode = [&] {
		bottom->setEnabled(mode->currentData().toInt() == 1);
	};
	connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int) { updateMode(); });
	updateMode();
	auto *size = new QComboBox(&dialog);
	size->setObjectName("macro-display-xy-size");
	if (existing->kind == MacroControlKind::XY) {
		size->addItem(tr("Compact (40 px)"), 40);
		size->addItem(tr("Medium (48 px)"), 48);
		size->addItem(tr("Large (64 px)"), 64);
		size->setCurrentIndex(size->findData(existing->padSize()));
		form->addRow(tr("Pad size"), size);
	} else {
		size->hide();
	}
	auto *direction = new QComboBox(&dialog);
	direction->setObjectName("macro-display-orientation");
	if (existing->kind == MacroControlKind::Slider) {
		direction->addItem(tr("Follow strip"), int(MacroOrientation::FollowStrip));
		direction->addItem(tr("Horizontal"), int(MacroOrientation::Horizontal));
		direction->addItem(tr("Vertical"), int(MacroOrientation::Vertical));
		direction->setCurrentIndex(direction->findData(int(existing->orientation)));
		form->addRow(tr("Slider orientation"), direction);
	} else {
		direction->hide();
	}
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	form->addRow(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (dialog.exec() != QDialog::Accepted)
		return;
	// Update presentation only; keep the original action or exact bindings.
	auto current = m_model.findById(id);
	if (!current || current->kind != existing->kind)
		return;
	current->label = top->text().trimmed();
	current->showValue = mode->currentData().toInt() == 2;
	current->bottomLabel = mode->currentData().toInt() == 1 ? bottom->text().trimmed() : QString();
	if (current->kind == MacroControlKind::XY)
		current->xySize = size->currentData().toInt();
	if (current->kind == MacroControlKind::Slider)
		current->orientation = MacroOrientation(direction->currentData().toInt());
	m_model.replaceButtonById(id, *current);
}

void MacroStripDock::showEditEditor(const QString &id)
{
	auto existing = m_model.findById(id);
	if (!existing)
		return;
	if (existing->kind == MacroControlKind::Morph) {
		editMorphWidget(id);
		return;
	}
	if (existing->kind == MacroControlKind::ButtonGrid) {
		editGrid(id);
		return;
	}
	if (existing->kind != MacroControlKind::Action) {
		if (auto edited = editMacroParameter(this, *existing))
			m_model.replaceButtonById(id, *edited);
		return;
	}

	TimelineEvent evt;
	evt.id = existing->id;
	evt.type = existing->type;
	evt.sourceName = existing->sourceName;
	evt.filterName = existing->filterName;
	evt.color = existing->color;
	evt.label = existing->label;
	evt.data = existing->data;
	EventEditor editor(evt, this, false);
	if (editor.exec() != QDialog::Accepted)
		return;

	editor.getUpdatedEvent(evt);

	MacroButton updated = *existing;
	updated.id = existing->id;
	updated.type = evt.type;
	updated.sourceName = evt.sourceName;
	updated.filterName = evt.filterName;
	updated.color = evt.color;
	updated.label = evt.label;
	if (evt.data.canConvert<QString>())
		updated.data = evt.data.toString();
	else
		updated.data = QString();
	if (!updated.supportsActionMode())
		updated.actionMode = MacroActionMode::Click;
	m_model.replaceButtonById(id, updated);
}

void MacroStripDock::moveLeft(const QString &id)
{
	const auto buttons = m_model.buttons();
	for (int i = 0; i < buttons.size(); ++i) {
		if (buttons[i].id == id) {
			commitLayoutDrag(id, std::max(0, i - 1), buttons[i].gapBefore);
			return;
		}
	}
}

void MacroStripDock::moveRight(const QString &id)
{
	const auto buttons = m_model.buttons();
	for (int i = 0; i < buttons.size(); ++i) {
		if (buttons[i].id == id) {
			commitLayoutDrag(id, std::min(static_cast<int>(buttons.size()) - 1, i + 1),
					 buttons[i].gapBefore);
			return;
		}
	}
}

void MacroStripDock::duplicateButton(const QString &id)
{
	auto buttons = m_model.buttons();
	for (int i = 0; i < buttons.size(); ++i) {
		if (buttons[i].id != id)
			continue;
		auto copy = buttons[i];
		copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		for (auto &cell : copy.gridActions)
			if (!cell.id.isEmpty())
				cell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		buttons.insert(i + 1, copy);
		m_model.setButtons(buttons);
		emit m_model.modelChanged();
		return;
	}
}

void MacroStripDock::removeButton(const QString &id)
{
	m_model.removeButton(id);
}

void MacroStripDock::refreshLinkedControlRecords() const
{
	if (!m_linkedControlRecordsDirty && m_linkedControlModelRevision == m_model.revision())
		return;

	m_linkedControlRecords.clear();
	auto scan = [&](const QList<MacroButton> &buttons) {
		for (const auto &button : buttons) {
			if (button.id.isEmpty() || button.links.isEmpty() ||
			    (button.kind != MacroControlKind::Knob && button.kind != MacroControlKind::Slider))
				continue;
			// Preserve the ambiguity refusal even for three or more matching IDs.
			if (m_linkedControlRecords.contains(button.id)) {
				m_linkedControlRecords.insert(button.id, {});
				continue;
			}
			MacroButtonModel single;
			single.setButtons({button});
			m_linkedControlRecords.insert(
				button.id,
				MacroSerialization::toJsonObject(single)["buttons"].toArray().first().toObject());
		}
	};
	for (qsizetype i = 0; i < m_strips.size(); ++i)
		scan(i == m_activeStrip ? m_model.buttons() : m_strips.at(i).buttons);
	for (const auto &strip : m_individualStrips)
		scan(strip.buttons);
	m_linkedControlModelRevision = m_model.revision();
	m_linkedControlRecordsDirty = false;
}

QJsonObject MacroStripDock::linkedControlRecord(const QString &id) const
{
	if (id.isEmpty())
		return {};
	if (m_workspaceOwner)
		return m_workspaceOwner->linkedControlRecord(id);
	refreshLinkedControlRecords();
	return m_linkedControlRecords.value(id);
}

QJsonObject MacroStripDock::toJson() const
{
	auto strips = m_strips;
	strips[m_activeStrip].buttons = m_model.buttons();
	return MacroSerialization::encodeStrips(strips, m_activeStrip, m_individualStrips);
}

bool MacroStripDock::fromJson(const QJsonObject &root, QString *errorMessage)
{
	QList<MacroStripDefinition> strips, individual;
	int active = 0;
	if (!MacroSerialization::decodeWorkspace(root, strips, active, individual, errorMessage) || m_workspaceOwner)
		return false;
	setEditLayout(false);
	m_layoutHistory.clear();
	m_strips = std::move(strips);
	m_activeStrip = active;
	m_model.setButtons(m_strips[active].buttons);
	refreshStripTabs();
	m_linkedControlRecordsDirty = true;
	m_individualStrips = std::move(individual);
	syncIndividualDocks();
	const QScopedValueRollback<bool> guard(m_restoringHistory, true);
	emit m_model.modelChanged();
	return true;
}

QString MacroStripDock::dataFilePath() const
{
	if (!m_storageFilePath.isEmpty())
		return m_storageFilePath;
	const QString dir = QDir::homePath() + "/.config/obs-studio/plugins/timeline/data";
	QDir().mkpath(dir);
	return dir + "/macro_buttons.json";
}

bool MacroStripDock::saveNow()
{
	if (m_workspaceOwner)
		return m_workspaceOwner->saveNow();
	const QString path = dataFilePath();
	if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
		blog(LOG_WARNING, "[MacroStrip] cannot create config directory for %s", path.toUtf8().constData());
		return false;
	}
	QString err;
	const bool ok = MacroSerialization::saveToFile(path, toJson(), &err);
	if (!ok)
		blog(LOG_WARNING, "[MacroStrip] save failed: %s", err.toUtf8().constData());
	else
		m_dirty = false; // Timer activity alone cannot tell us whether a write succeeded.
	return ok;
}

void MacroStripDock::activateAutoSave()
{
	// Delay autosaving until the OBS profile and on-disk macro state have loaded.
	m_autoSaveReady = true;
}

bool MacroStripDock::restoreFromObsJson(const QByteArray &json)
{
	QJsonParseError parseError;
	const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
	if (parseError.error != QJsonParseError::NoError) {
		blog(LOG_WARNING, "[MacroStrip] Invalid OBS profile macro JSON: %s",
		     parseError.errorString().toUtf8().constData());
		return false;
	}
	QString error;
	QList<MacroStripDefinition> backup, individual;
	int active = 0;
	if (!document.isObject() ||
	    !MacroSerialization::decodeWorkspace(document.object(), backup, active, individual, &error)) {
		blog(LOG_WARNING, "[MacroStrip] Ignoring invalid OBS profile macros: %s", error.toUtf8().constData());
		return false;
	}

	// The OBS scene-collection copy is a recovery fallback, not the canonical
	// Macro Strip state. Flush any pending edits before reading the on-disk file.
	if (m_dirty) {
		m_saveTimer.stop();
		if (!saveNow())
			return false; // Keep dirty in-memory edits; never load older backup/disk state.
	}
	if (loadNow()) {
		m_saveTimer.stop(); // Loading triggers modelChanged; no rewrite is needed.
		return true;
	}

	// No usable canonical (or migrated legacy) file: restore the validated backup.
	if (!fromJson(document.object(), &error))
		return false;
	m_saveTimer.stop();
	return saveNow(); // QSaveFile commits the fallback snapshot atomically.
}

bool MacroStripDock::loadNow()
{
	QString path = dataFilePath();
	bool migrating = false;
	if (!QFile::exists(path)) {
		if (m_legacyFilePath.isEmpty() || !QFile::exists(m_legacyFilePath))
			return false;
		path = m_legacyFilePath;
		migrating = true;
	}
	QJsonDocument doc;
	QString err;
	if (!MacroSerialization::loadFromFile(path, doc, &err)) {
		const QString broken = path + ".broken-" + QString::number(QDateTime::currentSecsSinceEpoch());
		QFile::rename(path, broken);
		blog(LOG_WARNING, "[MacroStrip] %s; renamed to %s", err.toUtf8().constData(),
		     broken.toUtf8().constData());
		return false;
	}
	if (!fromJson(doc.object(), &err)) {
		blog(LOG_WARNING, "[MacroStrip] Invalid macro document: %s", err.toUtf8().constData());
		return false;
	}
	m_saveTimer.stop();
	m_dirty = false; // Loaded state is already persisted, not a user edit.
	if (migrating) {
		// Keep the original file untouched; a verified save at the new location
		// takes precedence over this fallback on subsequent launches.
		if (!saveNow())
			return false;
		blog(LOG_INFO, "[MacroStrip] Imported legacy buttons from %s", path.toUtf8().constData());
	}
	return true;
}

void MacroStripDock::onFrontendEvent(enum obs_frontend_event event)
{
	switch (event) {
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
	case OBS_FRONTEND_EVENT_EXIT:
		suspendActionFeedback(true);
		break;
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		suspendActionFeedback(false);
		break;
	case OBS_FRONTEND_EVENT_THEME_CHANGED:
		refreshTheme();
		for (auto child : std::as_const(m_individualDocks))
			if (child)
				child->refreshTheme();
		break;
	default:
		break;
	}
}

void MacroStripDock::refreshTheme()
{
	if (!m_buttonLayout || !m_scrollArea || !m_addButton)
		return;
	stopLayoutAnimation();
	// Refresh geometry and painting in place. Rebuilding discards text
	// drafts and active gestures, and incorrectly schedules a save.
	updateStripHeight();
	for (int i = 0; i < m_buttonLayout->count(); ++i)
		if (auto *widget = m_buttonLayout->itemAt(i)->widget())
			widget->update();
	update();
}

void MacroStripDock::changeEvent(QEvent *event)
{
	QWidget::changeEvent(event);
	if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange ||
	    event->type() == QEvent::FontChange)
		QMetaObject::invokeMethod(this, [this] { refreshTheme(); }, Qt::QueuedConnection);
}
