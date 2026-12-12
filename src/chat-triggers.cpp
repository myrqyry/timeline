#include "chat-triggers.h"
#include "automation-rule.h"
#include "macro-parameter-widget.h"
#include "filter-target.h"
#include <QListView>
#include <QStandardItemModel>
#include "headless-timeline.h"
#include <QFileDialog>
#include <QFileInfo>
#include "macro-parameter.h"
#include "scene-item-target.h"
#include "scene-target.h"
#include "media-action-target.h"
#include "morph-action-spec.h"
#include "production-morph.h"
#include <QDoubleSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QScrollArea>
#include <QScrollBar>
#include <algorithm>
#include <QScreen>
#include <QResizeEvent>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QRegularExpression>
#include <QThread>
#include <QUuid>
#include <util/bmem.h>
#include <cstring>
#include <limits>
#include <utility>

namespace {
// Explicit row containers avoid QFormLayout's wrapped-row visibility and
// size-hint inconsistencies when switching among trigger/action types.
class WorkflowNodeForm final : public QVBoxLayout {
public:
	explicit WorkflowNodeForm(QWidget *parent) : QVBoxLayout(parent)
	{
		setContentsMargins(12, 12, 12, 12);
		setSpacing(7);
		setAlignment(Qt::AlignTop);
	}
	void addRow(QWidget *field)
	{
		addWidget(field);
		rows.insert(field, field);
	}
	void addRow(const QString &title, QWidget *field)
	{
		auto *row = makeRow(title);
		qobject_cast<QLabel *>(row->itemAt(0)->widget())->setBuddy(field);
		row->addWidget(field);
		rows.insert(field, row->parentWidget());
	}
	void addRow(const QString &title, QLayout *field)
	{
		auto *row = makeRow(title);
		row->addLayout(field);
		rows.insert(field, row->parentWidget());
	}
	void setRowVisible(const void *field, bool visible)
	{
		if (auto *row = rows.value(field))
			row->setVisible(visible);
	}

private:
	QVBoxLayout *makeRow(const QString &title)
	{
		auto *widget = new QWidget;
		auto *layout = new QVBoxLayout(widget);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(3);
		auto *label = new QLabel(title);
		label->setWordWrap(true);
		layout->addWidget(label);
		addWidget(widget);
		return layout;
	}
	QHash<const void *, QWidget *> rows;
};
constexpr int maxFollowups = 3;
// Action pickers share the exact target catalog but expose only the selected
// domain. Never coerce a scene, filter or scene item into another domain.
void updateActionTarget(QComboBox *target, QComboBox *value, const QString &kind)
{
	const bool filter = kind == "filter";
	const bool scene = kind == "scene";
	const bool media = kind == "media";
	const bool morph = kind == "morph";
	auto allowed = [filter, scene, media, morph](const QString &id) {
		return id.isEmpty() || (morph    ? MorphActionSpec::validTarget(id)
					: media  ? MediaActionSpec::validTarget(id)
					: scene  ? SceneTarget::valid(id)
					: filter ? FilterTarget::isExplicit(id)
						 : SceneItemTarget::isExplicit(id));
	};
	auto *model = qobject_cast<QStandardItemModel *>(target->model());
	auto *view = qobject_cast<QListView *>(target->view());
	for (int i = 0; i < target->count(); ++i) {
		const bool ok = allowed(target->itemData(i).toString());
		if (model && model->item(i))
			model->item(i)->setEnabled(ok);
		if (view)
			view->setRowHidden(i, !ok);
	}
	if (!allowed(target->currentData().toString()))
		target->setCurrentIndex(0);
	target->setItemText(0, morph    ? "Select linked control"
			       : media  ? "Select media source"
			       : scene  ? "Select a scene"
			       : filter ? "Select a filter"
					: "Select a scene item");
	value->setItemText(0, filter ? "Disable" : "Hide");
	value->setItemText(1, filter ? "Enable" : "Show");
}
std::optional<MacroParameter::DefinedValue> decodeParameter(const QJsonObject &payload)
{
	return MacroParameter::decodeValue(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
}
bool parameterAvailable(const QJsonObject &payload)
{
	const auto cue = decodeParameter(payload);
	if (!cue)
		return false;
	const auto spec = MacroParameter::describe(cue->binding);
	if (!spec)
		return false;
	if (cue->binding.type == MacroParameterType::Text)
		return cue->value.toString().toUtf8().size() <= 512;
	const double number = cue->value.toDouble();
	return std::isfinite(number) && number >= spec->min && number <= spec->max;
}
QJsonObject parameterRequest(const QJsonObject &payload, const QString &collection)
{
	const auto cue = decodeParameter(payload);
	if (!cue)
		return {};
	const auto &b = cue->binding;
	const auto type = payload["type"].toString();
	const auto value = type == "bool" ? QJsonValue(cue->value.toDouble() != 0) : payload["value"];
	if (b.domain == "transform")
		return {{"action", "transform.set"},
			{"collection", collection},
			{"target", b.sourceUuid},
			{"key", b.key},
			{"value", value}};
	const auto target = b.filterUuid.isEmpty() ? "source:v1:" + b.sourceUuid
						   : FilterTarget::encode(b.sourceUuid, b.filterUuid);
	if (b.domain == "mixer")
		return {{"action", "mixer.set"},
			{"collection", collection},
			{"target", target},
			{"key", b.key == "timeline:mixer:mute" ? "mute" : "volume"},
			{"value", value}};
	return {{"action", "property.set"},
		{"collection", collection},
		{"target", target},
		{"key", b.key},
		{"type", type},
		{"value", value}};
}
class ParameterActionEditor final : public QWidget {
public:
	explicit ParameterActionEditor(const QByteArray &name)
	{
		auto *layout = new QVBoxLayout(this);
		layout->setContentsMargins(0, 0, 0, 0);
		auto *button = new QPushButton("Define parameter value");
		button->setObjectName(name);
		summary = new QLabel;
		summary->setTextFormat(Qt::PlainText);
		summary->setWordWrap(true);
		layout->addWidget(button);
		layout->addWidget(summary);
		connect(button, &QPushButton::clicked, this, [this] {
			MacroButton initial;
			std::optional<QVariant> value;
			if (const auto saved = decodeParameter(payload)) {
				initial.binding = saved->binding;
				value = saved->value;
			}
			QPointer<ParameterActionEditor> guard(this);
			const auto chosen = editDefinedParameter(this, initial, value);
			if (!guard || !chosen || !value)
				return;
			load(QJsonDocument::fromJson(MacroParameter::encodeValue({chosen->binding, *value}).toUtf8())
				     .object());
		});
		load({});
	}
	void load(const QJsonObject &p)
	{
		payload = p;
		const auto cue = decodeParameter(payload);
		if (!cue) {
			summary->setText("No parameter defined");
			return;
		}
		QString target = cue->binding.sourceUuid;
		for (const auto &entry : MacroParameter::targets())
			if (entry.sourceUuid == cue->binding.sourceUuid &&
			    entry.filterUuid == cue->binding.filterUuid) {
				target = entry.label;
				break;
			}
		summary->setText(target + "\n" + MacroParameter::displayValue(*cue) +
				 (parameterAvailable(payload) ? QString() : "\nUnavailable or out of range"));
	}
	QJsonObject payload;

private:
	QLabel *summary;
};

class MediaActionEditor final : public QWidget {
public:
	explicit MediaActionEditor(const QByteArray &name)
	{
		auto *layout = new QVBoxLayout(this);
		layout->setContentsMargins(0, 0, 0, 0);
		operation = new QComboBox;
		operation->setObjectName(name + "-operation");
		for (const auto &entry : QList<QPair<QString, QString>>{{"Restart playback", "restart"},
									{"Pause", "pause"},
									{"Resume", "resume"},
									{"Stop", "stop"},
									{"Seek to position", "seek"}})
			operation->addItem(entry.first, entry.second);
		position = new QDoubleSpinBox;
		position->setObjectName(name + "-position");
		position->setRange(0, MediaActionSpec::MaxPositionMs / 1000.0);
		position->setDecimals(3);
		position->setSuffix(" sec");
		layout->addWidget(operation);
		layout->addWidget(position);
		connect(operation, &QComboBox::currentIndexChanged, this, [this] { updatePosition(); });
		updatePosition();
	}
	void updatePosition() { position->setVisible(operation->currentData() == "seek"); }
	void capture(QJsonObject &action) const
	{
		action["operation"] = operation->currentData().toString();
		if (action["operation"] == "seek")
			action["positionMs"] = qRound(position->value() * 1000);
	}
	void load(const QJsonObject &action)
	{
		operation->setCurrentIndex(qMax(0, operation->findData(action["operation"].toString())));
		position->setValue(action["positionMs"].toInt() / 1000.0);
		updatePosition();
	}

private:
	QComboBox *operation;
	QDoubleSpinBox *position;
};
QJsonObject mediaAction(const AutomationRule::Action &action)
{
	QJsonObject result{{"target", action.target}, {"operation", action.operation}};
	if (action.operation == "seek")
		result["positionMs"] = action.positionMs;
	return result;
}

class MorphActionEditor final : public QWidget {
public:
	explicit MorphActionEditor(const QByteArray &name)
	{
		auto *layout = new QFormLayout(this);
		layout->setContentsMargins(0, 0, 0, 0);
		look = new QComboBox;
		look->setObjectName(name + "-look");
		look->addItem("Saved look A", "a");
		look->addItem("Saved look B", "b");
		duration = new QSpinBox;
		duration->setObjectName(name + "-duration");
		duration->setRange(250, 30000);
		duration->setSingleStep(250);
		duration->setSuffix(" ms");
		easing = new QComboBox;
		easing->setObjectName(name + "-easing");
		for (const auto &entry : QList<QPair<QString, QString>>{{"Linear", "linear"},
									{"Ease in", "ease-in"},
									{"Ease out", "ease-out"},
									{"Ease in/out", "ease-in-out"}})
			easing->addItem(entry.first, entry.second);
		layout->addRow("Destination", look);
		layout->addRow("Duration", duration);
		layout->addRow("Curve", easing);
		load({});
	}
	void capture(QJsonObject &action) const
	{
		action["look"] = look->currentData().toString();
		action["durationMs"] = duration->value();
		action["easing"] = easing->currentData().toString();
	}
	void load(const QJsonObject &action)
	{
		look->setCurrentIndex(qMax(0, look->findData(action["look"].toString())));
		duration->setValue(action["durationMs"].toInt(1500));
		easing->setCurrentIndex(qMax(0, easing->findData(action["easing"].toString("ease-in-out"))));
	}

private:
	QComboBox *look, *easing;
	QSpinBox *duration;
};
QJsonObject morphAction(const AutomationRule::Action &action, const QString &scope)
{
	return {{"action", "morph.recall"},        {"collection", scope},
		{"target", action.target},         {"look", action.look},
		{"durationMs", action.durationMs}, {"easing", action.easing}};
}
bool nativeActionAvailable(const AutomationRule::Action &action, ProductionMorph *morph, const QString &scope)
{
	if (action.kind == AutomationRule::ActionKind::Morph)
		return morph && morph->recall(morphAction(action, scope), true);
	if (action.kind == AutomationRule::ActionKind::Media)
		return MediaActionTarget::available(mediaAction(action), true);
	if (action.kind == AutomationRule::ActionKind::Parameter)
		return parameterAvailable(action.parameter);
	if (action.kind == AutomationRule::ActionKind::Scene) {
		OBSSourceAutoRelease scene(SceneTarget::resolve(action.target));
		return bool(scene);
	}
	if (action.kind == AutomationRule::ActionKind::Visibility)
		return SceneItemTarget::exists(action.target);
	if (action.kind == AutomationRule::ActionKind::Filter) {
		OBSSourceAutoRelease filter(FilterTarget::resolve(action.target));
		return bool(filter);
	}
	return false;
}
QJsonObject nativeActionRequest(const AutomationRule::Action &action, const QString &collection)
{
	if (action.kind == AutomationRule::ActionKind::Morph)
		return morphAction(action, collection);
	if (action.kind == AutomationRule::ActionKind::Media) {
		auto request = mediaAction(action);
		request["action"] = "media.control";
		request["collection"] = collection;
		return request;
	}
	if (action.kind == AutomationRule::ActionKind::Parameter)
		return parameterRequest(action.parameter, collection);
	if (action.kind == AutomationRule::ActionKind::Scene)
		return {{"action", "scene.switch"}, {"collection", collection}, {"target", action.target}};
	return {{"action", action.kind == AutomationRule::ActionKind::Filter ? "filter.enabled.set"
									     : "scene-item.visibility.set"},
		{"collection", collection},
		{"target", action.target},
		{"value", action.visible}};
}

class FollowupEditor final : public QGroupBox {
public:
	FollowupEditor(const QByteArray &prefix, const QComboBox *targets) : QGroupBox("Then (in order)")
	{
		auto *form = new WorkflowNodeForm(this);
		count = new QSpinBox;
		count->setObjectName(prefix + "-count");
		count->setRange(0, maxFollowups);
		form->addRow("Additional actions", count);
		for (int i = 0; i < maxFollowups; ++i) {
			auto &r = rows[i];
			const auto key = prefix + "-" + QByteArray::number(i + 1) + "-";
			r.box = new QGroupBox(QString("Action %1").arg(i + 2));
			auto *row = new WorkflowNodeForm(r.box);
			r.kind = new QComboBox;
			r.kind->setObjectName(key + "kind");
			r.kind->addItem("Scene item visibility", "visibility");
			r.kind->addItem("Update integer variable", "counter");
			r.kind->addItem("Filter enabled", "filter");
			r.kind->addItem("Set parameter value", "parameter");
			r.kind->addItem("Switch scene", "scene");
			r.kind->addItem("Control media", "media");
			r.kind->addItem("Recall production look", "morph");
			row->addRow("Action type", r.kind);
			r.target = new QComboBox;
			r.target->setObjectName(key + "target");
			r.target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
			r.target->setMinimumContentsLength(18);
			for (int j = 0; j < targets->count(); ++j)
				r.target->addItem(targets->itemText(j), targets->itemData(j));
			row->addRow("Target", r.target);
			r.visible = new QComboBox;
			r.visible->setObjectName(key + "visible");
			r.visible->addItem("Hide", false);
			r.visible->addItem("Show", true);
			row->addRow("Action", r.visible);
			r.media = new MediaActionEditor(key + "media");
			row->addRow(r.media);
			r.morph = new MorphActionEditor(key + "morph");
			row->addRow(r.morph);
			r.parameter = new ParameterActionEditor(key + "parameter");
			row->addRow(r.parameter);
			r.name = new QLineEdit;
			r.name->setObjectName(key + "name");
			r.name->setMaxLength(64);
			row->addRow("Variable name", r.name);
			r.op = new QComboBox;
			r.op->setObjectName(key + "op");
			r.op->addItem("Set", "set");
			r.op->addItem("Add", "add");
			row->addRow("Operation", r.op);
			r.value = new QSpinBox;
			r.value->setObjectName(key + "value");
			r.value->setRange(-AutomationVariables::limit, AutomationVariables::limit);
			row->addRow("Value", r.value);
			auto update = [row, &r] {
				const bool counter = r.kind->currentData() == "counter";
				updateActionTarget(r.target, r.visible, r.kind->currentData().toString());
				const bool parameter = r.kind->currentData() == "parameter";
				row->setRowVisible(r.target, !counter && !parameter);
				row->setRowVisible(r.visible, !counter && !parameter &&
								      r.kind->currentData() != "scene" &&
								      r.kind->currentData() != "media" &&
								      r.kind->currentData() != "morph");
				row->setRowVisible(r.media, r.kind->currentData() == "media");
				row->setRowVisible(r.morph, r.kind->currentData() == "morph");
				row->setRowVisible(r.parameter, parameter);
				row->setRowVisible(r.name, counter);
				row->setRowVisible(r.op, counter);
				row->setRowVisible(r.value, counter);
			};
			connect(r.kind, &QComboBox::currentIndexChanged, this, [update](int) { update(); });
			update();
			form->addRow(r.box);
		}
		auto update = [this] {
			for (int i = 0; i < maxFollowups; ++i)
				rows[i].box->setVisible(i < count->value());
		};
		connect(count, &QSpinBox::valueChanged, this, [update](int) { update(); });
		update();
	}
	QJsonArray actions() const
	{
		QJsonArray result;
		for (int i = 0; i < count->value(); ++i) {
			const auto &r = rows[i];
			if (r.kind->currentData() == "counter")
				result.append(QJsonObject{{"kind", "counter"},
							  {"name", r.name->text().trimmed()},
							  {"operation", r.op->currentData().toString()},
							  {"amount", r.value->value()}});
			else if (r.kind->currentData() == "morph") {
				QJsonObject action{{"kind", "morph"}, {"target", r.target->currentData().toString()}};
				r.morph->capture(action);
				result.append(action);
			} else if (r.kind->currentData() == "media") {
				QJsonObject action{{"kind", "media"}, {"target", r.target->currentData().toString()}};
				r.media->capture(action);
				result.append(action);
			} else if (r.kind->currentData() == "scene")
				result.append(
					QJsonObject{{"kind", "scene"}, {"target", r.target->currentData().toString()}});
			else if (r.kind->currentData() == "parameter")
				result.append(QJsonObject{{"kind", "parameter"}, {"parameter", r.parameter->payload}});
			else
				result.append(QJsonObject{{"kind", r.kind->currentData().toString()},
							  {"target", r.target->currentData().toString()},
							  {"visible", r.visible->currentData().toBool()}});
		}
		return result;
	}
	void load(const QJsonArray &actions)
	{
		count->setValue(qMin(int(actions.size()), maxFollowups));
		for (int i = 0; i < maxFollowups; ++i) {
			auto &r = rows[i];
			const auto a = i < actions.size() ? actions.at(i).toObject() : QJsonObject{};
			r.kind->setCurrentIndex(qMax(0, r.kind->findData(a["kind"].toString())));
			const auto target = a["target"].toString();
			if (!target.isEmpty() && r.target->findData(target) < 0)
				r.target->addItem("Unavailable saved target", target);
			r.target->setCurrentIndex(qMax(0, r.target->findData(target)));
			updateActionTarget(r.target, r.visible, r.kind->currentData().toString());
			r.visible->setCurrentIndex(a["visible"].toBool() ? 1 : 0);
			r.name->setText(a["name"].toString());
			r.op->setCurrentIndex(a["operation"] == "add" ? 1 : 0);
			r.value->setValue(a["amount"].toInt());
			r.parameter->load(a["parameter"].toObject());
			r.media->load(a);
			r.morph->load(a);
		}
	}
	QSpinBox *count;

private:
	struct Row {
		QGroupBox *box;
		QComboBox *kind, *target, *visible, *op;
		QLineEdit *name;
		QSpinBox *value;
		ParameterActionEditor *parameter;
		MediaActionEditor *media;
		MorphActionEditor *morph;
	};
	std::array<Row, maxFollowups> rows{};
};
// A native widget canvas rather than a second graph/execution model.
class WorkflowCanvas final : public QScrollArea {
public:
	explicit WorkflowCanvas(QWidget *parent) : QScrollArea(parent)
	{
		setObjectName("automation-workflow-canvas");
		setWidgetResizable(true);
		setFrameShape(QFrame::NoFrame);
		auto *content = new QWidget;
		nodes = new QBoxLayout(QBoxLayout::TopToBottom, content);
		nodes->setContentsMargins(2, 2, 2, 2);
		nodes->setSpacing(8);
		nodes->setAlignment(Qt::AlignTop);
		setWidget(content);
	}
	WorkflowNodeForm *addNode(const QString &title, const char *name)
	{
		if (nodes->count()) {
			auto *arrow = new QLabel("↓");
			arrow->setAlignment(Qt::AlignCenter);
			auto font = arrow->font();
			font.setPointSizeF(font.pointSizeF() + 3);
			arrow->setFont(font);
			arrow->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
			arrows.append(arrow);
			nodes->addWidget(arrow);
		}
		auto *node = new QGroupBox(title);
		node->setObjectName(name);
		auto *form = new WorkflowNodeForm(node);
		nodes->addWidget(node, 1, Qt::AlignTop);
		return form;
	}

protected:
	void resizeEvent(QResizeEvent *event) override
	{
		QScrollArea::resizeEvent(event);
		const bool wide = viewport()->width() >= 820;
		nodes->setDirection(wide ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
		for (int i = 0; i < nodes->count(); ++i)
			nodes->setStretch(i, wide && qobject_cast<QGroupBox *>(nodes->itemAt(i)->widget()) ? 1 : 0);
		for (auto *arrow : arrows) {
			arrow->setText(wide ? "→" : "↓");
			arrow->setAlignment(wide ? Qt::AlignHCenter | Qt::AlignTop : Qt::AlignCenter);
			arrow->setContentsMargins(0, wide ? 40 : 0, 0, 0);
			nodes->setAlignment(arrow, wide ? Qt::AlignTop : Qt::AlignHCenter);
		}
	}

private:
	QBoxLayout *nodes = nullptr;
	QList<QLabel *> arrows;
};
constexpr auto variablesKey = "timeline_automation_variables_v1";
constexpr auto viewerCountersKey = "timeline_viewer_counters_v1";
constexpr auto storageKey = "timeline_chat_trigger_v1";
constexpr int maxRules = AutomationRule::RuleCollection::capacity;
constexpr auto eventName = "chatterino7_chat_event_v1";
struct LifecycleEvent {
	obs_frontend_event event;
	const char *id;
	const char *label;
};
constexpr LifecycleEvent lifecycleEvents[] = {
	{OBS_FRONTEND_EVENT_STREAMING_STARTED, "streaming-started", "Streaming started"},
	{OBS_FRONTEND_EVENT_STREAMING_STOPPED, "streaming-stopped", "Streaming stopped"},
	{OBS_FRONTEND_EVENT_RECORDING_STARTED, "recording-started", "Recording started"},
	{OBS_FRONTEND_EVENT_RECORDING_STOPPED, "recording-stopped", "Recording stopped"},
	{OBS_FRONTEND_EVENT_REPLAY_BUFFER_STARTED, "replay-buffer-started", "Replay buffer started"},
	{OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPED, "replay-buffer-stopped", "Replay buffer stopped"},
};
bool validMediaUuid(const QString &id)
{
	const QUuid uuid(id);
	return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}
const char *mediaSignalName(const QString &id)
{
	if (id == "media-started")
		return "media_started";
	if (id == "media-ended")
		return "media_ended";
	return nullptr;
}
bool controllableMedia(obs_source_t *source)
{
	return source && !obs_source_removed(source) &&
	       (obs_source_get_output_flags(source) & OBS_SOURCE_CONTROLLABLE_MEDIA);
}
bool mediaAvailable(const QJsonObject &rule)
{
	if (rule["trigger"] != "media")
		return true;
	const auto uuid = rule["mediaSource"].toString();
	if (!validMediaUuid(uuid))
		return false;
	OBSSourceAutoRelease source(obs_get_source_by_uuid(qPrintable(uuid)));
	return controllableMedia(source);
}
bool actionAvailable(const QJsonObject &action, ProductionMorph *morph, const QString &scope)
{
	if (action["kind"] == "counter" || action["kind"] == "viewer-counter")
		return true;
	if (action["kind"] == "timeline") {
		QJsonDocument doc;
		return HeadlessTimeline::readAutomationFile(action["path"].toString(), doc);
	}
	if (action["kind"] == "morph") {
		auto request = action;
		request["collection"] = scope;
		return morph && morph->recall(request, true);
	}
	if (action["kind"] == "media")
		return MediaActionTarget::available(action, false);
	if (action["kind"] == "parameter")
		return parameterAvailable(action["parameter"].toObject());
	if (action["kind"] == "scene") {
		OBSSourceAutoRelease scene(SceneTarget::resolve(action["target"].toString()));
		return bool(scene);
	}
	if (action["kind"] == "filter") {
		OBSSourceAutoRelease filter(FilterTarget::resolve(action["target"].toString()));
		return bool(filter);
	}
	return SceneItemTarget::exists(action["target"].toString());
}
bool followupsAvailable(const QJsonObject &rule, const char *key, ProductionMorph *morph, const QString &scope)
{
	if (!rule.contains(key))
		return true;
	if (!AutomationRule::validFollowups(rule[key]))
		return false;
	for (const QJsonValue step : rule[key].toArray())
		if (!actionAvailable(step.toObject(), morph, scope))
			return false;
	return true;
}
QString collection()
{
	char *raw = obs_frontend_get_current_scene_collection();
	const QString result = raw ? QString::fromUtf8(raw) : QString();
	bfree(raw);
	return result;
}
bool guiThread()
{
	return QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread();
}
} // namespace
ChatTriggers::ChatTriggers(Run run, std::function<ProductionMorph *()> morph)
	: run_(std::move(run)),
	  morph_(std::move(morph)),
	  streamerbot_([this](const QJsonObject &event) { receiveEvent(event, true); }),
	  sequences_([this](const QString &scope) {
		  return ready_ && !dialog_ && !obs_frontend_preview_program_mode_active() && scope == collection();
	  })
{
	clock_.start();
	static_assert(maxMediaRules == maxRules);
	for (size_t i = 0; i < mediaSlots_.size(); ++i) {
		mediaSlots_[i].owner = this;
		mediaSlots_[i].index = int(i);
	}
	intervalTimer_.setSingleShot(true);
	intervalTimer_.setTimerType(Qt::PreciseTimer);
	connect(&intervalTimer_, &QTimer::timeout, this, &ChatTriggers::timerTick);
	for (size_t i = 0; i < hotkeys_.size(); ++i) {
		auto &slot = hotkeys_[i];
		slot.owner = this;
		slot.slot = int(i) + 1;
		const auto name = QString("Timeline.Automation.%1").arg(slot.slot).toUtf8();
		const auto label = QString("Timeline Automation: Slot %1").arg(slot.slot).toUtf8();
		slot.id = obs_hotkey_register_frontend(name.constData(), label.constData(), hotkey, &slot);
	}

	menu_ = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("Timeline Automation Triggers"));
	if (menu_) {
		menu_->setObjectName("timeline-chat-triggers");
		connect(menu_, &QAction::triggered, this, [this] { open(); });
	}
	inspectorMenu_ = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("Timeline Automation Inspector"));
	if (inspectorMenu_) {
		inspectorMenu_->setObjectName("timeline-automation-inspector");
		connect(inspectorMenu_, &QAction::triggered, this, [this] { openInspector(); });
	}
	obs_frontend_add_save_callback(save, this);
	obs_frontend_add_event_callback(frontend, this);
	signal_handler_connect_global(obs_get_signal_handler(), signal, this);
}
ChatTriggers::~ChatTriggers()
{
	suspendInputs();
	for (auto &slot : hotkeys_)
		if (slot.id != OBS_INVALID_HOTKEY_ID)
			obs_hotkey_unregister(slot.id);
	sequences_.cancel();
	signal_handler_disconnect_global(obs_get_signal_handler(), signal, this);
	if (!frontendExited_) {
		obs_frontend_remove_event_callback(frontend, this);
		obs_frontend_remove_save_callback(save, this);
	}
	if (dialog_)
		dialog_->reject();
	if (menu_)
		delete menu_.data();
	if (inspector_)
		delete inspector_.data();
	if (inspectorMenu_)
		delete inspectorMenu_.data();
}
void ChatTriggers::suspendInputs()
{
	streamerbot_.stop();
	hotkeyEpoch_.store((hotkeyEpoch_.load() + 1) | quint64(1));
	disconnectMedia();
	intervalTimer_.stop();
	timerDue_.clear();
	trace("Viewer updates cancelled", quint64(viewerPending_.size()));
	viewerPending_.clear();
}
void ChatTriggers::resumeInputs()
{
	if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active())
		return;
	// A repeated resume must retire subscriptions before publishing a new epoch.
	hotkeyEpoch_.store((hotkeyEpoch_.load() + 1) | quint64(1));
	disconnectMedia();
	hotkeyEpoch_.store((hotkeyEpoch_.load() + 1) & ~quint64(1));
	bindMedia();
	intervalTimer_.stop();
	timerDue_.clear();
	const auto now = clock_.elapsed();
	for (int i = 0; i < rules_.rules().size(); ++i) {
		const auto rule = rules_.rules().at(i);
		if (rule.enabled && rule.trigger.kind == AutomationRule::TriggerKind::Timer)
			timerDue_.insert(i, now + qint64(rule.trigger.seconds) * 1000);
	}
	armTimer();
	for (const auto &rule : rules_.rules()) {
		if (rule.enabled && streamerbot_.matches(rule.trigger.platform, rule.trigger.channel)) {
			streamerbot_.start();
			break;
		}
	}
}
void ChatTriggers::disconnectMedia()
{
	for (auto &slot : mediaSlots_) {
		if (slot.handler)
			signal_handler_disconnect(slot.handler, slot.signalName, mediaSignal, &slot);
		slot.handler = nullptr;
		slot.signalName = nullptr;
		if (slot.source)
			obs_weak_source_release(slot.source);
		slot.source = nullptr;
		slot.pendingEpoch.store(0);
	}
}

void ChatTriggers::bindMedia()
{
	for (int i = 0; i < rules_.rules().size() && i < int(mediaSlots_.size()); ++i) {
		const auto rule = rules_.rules().at(i);
		if (!rule.enabled || rule.trigger.kind != AutomationRule::TriggerKind::Media)
			continue;
		auto &slot = mediaSlots_[i];
		OBSSourceAutoRelease source(obs_get_source_by_uuid(qPrintable(rule.trigger.mediaSource)));
		if (!controllableMedia(source))
			continue;
		const auto *name = mediaSignalName(rule.trigger.event);
		auto *handler = obs_source_get_signal_handler(source);
		if (!handler || !name)
			continue;
		slot.source = obs_source_get_weak_source(source);
		if (!slot.source)
			continue;
		slot.signalName = name;
		slot.handler = handler;
		signal_handler_connect_ref(handler, name, mediaSignal, &slot);
	}
}

bool ChatTriggers::mediaStateMatches(int index, const AutomationRule::Rule &rule) const
{
	if (index < 0 || index >= int(mediaSlots_.size()))
		return false;
	const auto &slot = mediaSlots_[index];
	if (!slot.source)
		return false;
	OBSSourceAutoRelease source(obs_weak_source_get_source(slot.source));
	if (!controllableMedia(source) || QString::fromUtf8(obs_source_get_uuid(source)) != rule.trigger.mediaSource)
		return false;
	const auto state = obs_source_media_get_state(source);
	// A stop, error, or replacement must not be interpreted as completion.
	return rule.trigger.event == "media-ended" ? state == OBS_MEDIA_STATE_ENDED
					     : state == OBS_MEDIA_STATE_PLAYING;
}

void ChatTriggers::mediaSignal(void *ptr, calldata_t *)
{
	auto &slot = *static_cast<MediaSlot *>(ptr);
	auto *self = slot.owner;
	const auto epoch = self->hotkeyEpoch_.load();
	quint64 empty = 0;
	if ((epoch & 1) || !slot.pendingEpoch.compare_exchange_strong(empty, epoch))
		return;
	// Native media callbacks may execute on decoder or video threads. Do
	// not touch rules, source state, scene items, or frontend APIs here.
	QMetaObject::invokeMethod(
		self,
		[self, &slot, epoch] {
			auto expected = epoch;
			if (!slot.pendingEpoch.compare_exchange_strong(expected, 0) ||
			    self->hotkeyEpoch_.load() != epoch || !self->ready_ || self->dialog_ ||
			    slot.index >= self->rules_.rules().size())
				return;
			const auto rule = self->rules_.rules().at(slot.index);
			if (rule.enabled && rule.trigger.kind == AutomationRule::TriggerKind::Media &&
			    self->mediaStateMatches(slot.index, rule))
				self->dispatch(slot.index, rule);
		},
		Qt::QueuedConnection);
}

void ChatTriggers::armTimer()
{
	if (timerDue_.isEmpty())
		return;
	qint64 earliest = std::numeric_limits<qint64>::max();
	for (auto due : timerDue_)
		earliest = qMin(earliest, due);
	intervalTimer_.start(int(qMax(qint64(1), earliest - clock_.elapsed())));
}
void ChatTriggers::timerTick()
{
	if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active()) {
		intervalTimer_.stop();
		timerDue_.clear();
		return;
	}
	const auto now = clock_.elapsed();
	// At most one delivery per due rule. Never replay missed intervals.
	for (int i = 0; i < rules_.rules().size(); ++i) {
		auto due = timerDue_.find(i);
		if (due == timerDue_.end() || due.value() > now)
			continue;
		const auto rule = rules_.rules().at(i);
		due.value() = now + qint64(rule.trigger.seconds) * 1000;
		dispatch(i, rule);
	}
	armTimer();
}
void ChatTriggers::hotkey(void *ptr, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed)
		return;
	auto &slot = *static_cast<HotkeySlot *>(ptr);
	auto *self = slot.owner;
	const auto epoch = self->hotkeyEpoch_.load();
	if ((epoch & 1) || slot.pending.exchange(true))
		return;
	// The OBS callback can be on its hotkey thread; only atomics above.
	QMetaObject::invokeMethod(
		self,
		[self, &slot, epoch] {
			slot.pending.store(false);
			if (self->hotkeyEpoch_.load() != epoch || !self->ready_ || self->dialog_)
				return;
			for (int i = 0; i < self->rules_.rules().size(); ++i) {
				const auto rule = self->rules_.rules().at(i);
				if (rule.enabled && rule.trigger.kind == AutomationRule::TriggerKind::Hotkey &&
				    rule.trigger.slot == slot.slot) {
					self->dispatch(i, rule);
					break;
				}
			}
		},
		Qt::QueuedConnection);
}
void ChatTriggers::invalidate()
{
	suspendInputs();
	sequences_.cancel();
	++generation_;
	seen_.clear();
	seenOrder_.clear();
	lastDispatch_.clear();
	trace("Rule cancelled", quint64(pending_.size()));
	pending_.clear();
}
void ChatTriggers::trace(const QString &stage, quint64 count)
{
	if (!count)
		return;
	auto &total = traceCounts_[stage];
	total += qMin(count, std::numeric_limits<quint64>::max() - total);
	// Do not let routine unrelated messages crowd out action evidence.
	if (stage == "Social events received" || stage == "No matching rule")
		return;
	if (traceRecent_.size() >= 100)
		traceRecent_.dequeue();
	traceRecent_.enqueue(QString("%1  %2%3").arg(clock_.elapsed()).arg(stage,
		count > 1 ? QString(" (%1)").arg(count) : QString()));
}

QString ChatTriggers::traceSnapshot() const
{
	QStringList rows;
	rows << QString("Automation: %1").arg(!ready_ ? "not ready" : dialog_ ? "editing (paused)" :
		obs_frontend_preview_program_mode_active() ? "Studio Mode (paused)" : "ready");
	rows << QString("Enabled rules: %1 / %2").arg(std::count_if(rules_.rules().constBegin(), rules_.rules().constEnd(),
		[](const AutomationRule::Rule &value) { return value.enabled; })).arg(rules_.rules().size());
	static const char *labels[] = {"Social events received", "Input paused", "No rules configured",
		"Malformed event", "Non-live event", "Unsupported or stale event", "No matching rule", "Duplicate event",
		"Viewer updates queued", "Viewer updates applied", "Viewer updates refused", "Viewer updates cancelled",
		"Rule cooldown", "Rule queued", "Rule cancelled", "Condition unavailable or changed",
		"Action applied", "Action refused", "Chain applied", "Chain refused or incomplete",
		"Sequence admitted", "Sequence queued", "Sequence refused", "Sequence completed", "Sequence incomplete"};
	for (const auto *label : labels)
		rows << QString("%1: %2").arg(label).arg(traceCounts_.value(QString::fromLatin1(label)));
	rows << "" << "Recent outcomes (milliseconds since plugin load; newest first)";
	for (auto it = traceRecent_.crbegin(); it != traceRecent_.crend(); ++it)
		rows << *it;
	return rows.join(QLatin1Char('\n'));
}

void ChatTriggers::openInspector()
{
	if (inspector_) {
		inspector_->show();
		inspector_->raise();
		return;
	}
	auto *dialog = new QDialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
	inspector_ = dialog;
	dialog->setObjectName("timeline-automation-inspector-dialog");
	dialog->setWindowTitle("Timeline Automation Inspector");
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	auto *layout = new QVBoxLayout(dialog);
	auto *hint = new QLabel("Session-local counts and recent outcomes. No message contents or viewer identities. "
		"Sequence admission is not completion. Observing does not pause automation.");
	hint->setWordWrap(true);
	layout->addWidget(hint);
	auto *snapshot = new QPlainTextEdit(dialog);
	snapshot->setObjectName("timeline-automation-inspector-snapshot");
	snapshot->setAccessibleName("Automation diagnostics");
	snapshot->setReadOnly(true);
	snapshot->setLineWrapMode(QPlainTextEdit::NoWrap);
	layout->addWidget(snapshot, 1);
	auto *timer = new QTimer(dialog);
	connect(timer, &QTimer::timeout, dialog, [this, snapshot] {
		const auto text = traceSnapshot();
		if (snapshot->toPlainText() == text || snapshot->textCursor().hasSelection())
			return;
		const int position = snapshot->verticalScrollBar()->value();
		snapshot->setPlainText(text);
		snapshot->verticalScrollBar()->setValue(position);
	});
	snapshot->setPlainText(traceSnapshot());
	timer->start(500);
	dialog->resize(570, 680);
	dialog->show();
}

void ChatTriggers::open()
{
	if (!ready_)
		return;
	if (dialog_) {
		dialog_->raise();
		return;
	}
	// An event already queued before editing must not run after the dialog closes.
	suspendInputs();
	++generation_;
	sequences_.cancel();
	trace("Rule cancelled", quint64(pending_.size()));
	pending_.clear();
	const auto generation = generation_;
	QDialog dialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
	dialog_ = &dialog;
	dialog.setWindowTitle("Timeline Automation Triggers");
	auto *outer = new QVBoxLayout(&dialog);
	auto *header = new QFormLayout;
	outer->addLayout(header);
	auto *canvas = new WorkflowCanvas(&dialog);
	auto *triggerForm = canvas->addNode("1  Trigger", "automation-trigger-node");
	auto *conditionForm = canvas->addNode("2  Condition", "automation-condition-node");
	auto *actionForm = canvas->addNode("3  Action", "automation-action-node");
	outer->addWidget(canvas, 1);
	QJsonArray drafts = rules_.records();
	QList<QString> draftIds;
	for (const auto &rule : rules_.rules())
		draftIds.append(rule.id);
	auto appendDraft = [&] {
		drafts.append(QJsonObject{});
		draftIds.append(QUuid::createUuid().toString(QUuid::WithoutBraces));
	};
	if (drafts.isEmpty())
		appendDraft();
	int current = 0;
	auto *selector = new QComboBox;
	selector->setObjectName("chat-trigger-rules");
	auto *add = new QPushButton("Add");
	add->setObjectName("chat-trigger-add");
	auto *remove = new QPushButton("Remove");
	remove->setObjectName("chat-trigger-remove");
	auto *ruleRow = new QHBoxLayout;
	ruleRow->addWidget(selector, 1);
	ruleRow->addWidget(add);
	ruleRow->addWidget(remove);
	header->addRow("Rule", ruleRow);

	auto *enabled = new QCheckBox("Enable this trigger");
	enabled->setObjectName("chat-trigger-enabled");

	triggerForm->addRow(enabled);
	auto *hint = new QLabel(
		"Edit a rule from trigger to condition to action. Automation is paused while editing or in Studio Mode.");
	hint->setWordWrap(true);
	header->addRow(hint);
	auto *trigger = new QComboBox;
	trigger->setObjectName("chat-trigger-source");
	trigger->addItem("Chat command", "chat");
	trigger->addItem("OBS hotkey", "hotkey");
	trigger->addItem("Interval timer", "timer");
	trigger->addItem("Channel reward redemption", "reward");
	trigger->addItem("OBS lifecycle event", "lifecycle");
	trigger->addItem("Media playback event", "media");
	triggerForm->addRow("Trigger", trigger);
	auto *lifecycle = new QComboBox;
	lifecycle->setObjectName("chat-trigger-lifecycle-event");
	for (const auto &entry : lifecycleEvents)
		lifecycle->addItem(entry.label, entry.id);
	triggerForm->addRow("OBS event", lifecycle);
	auto *mediaSource = new QComboBox;
	mediaSource->setObjectName("automation-media-source");
	mediaSource->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	mediaSource->setMinimumContentsLength(18);
	mediaSource->addItem("Select media source", QString());
	obs_enum_sources(
		[](void *data, obs_source_t *source) {
			if (controllableMedia(source))
				static_cast<QComboBox *>(data)->addItem(QString::fromUtf8(obs_source_get_name(source)),
									QString::fromUtf8(obs_source_get_uuid(source)));
			return true;
		},
		mediaSource);
	triggerForm->addRow("Media source", mediaSource);
	auto *mediaEvent = new QComboBox;
	mediaEvent->setObjectName("automation-media-event");
	mediaEvent->addItem("Playback started", "media-started");
	mediaEvent->addItem("Playback ended", "media-ended");
	triggerForm->addRow("Media event", mediaEvent);
	auto *hotkeySlot = new QComboBox;
	hotkeySlot->setObjectName("chat-trigger-hotkey-slot");
	for (int i = 1; i <= int(hotkeys_.size()); ++i)
		hotkeySlot->addItem(QString("Automation slot %1").arg(i), i);
	triggerForm->addRow("Hotkey slot", hotkeySlot);

	auto *platform = new QComboBox;
	platform->setObjectName("chat-trigger-platform");
	platform->addItem("Twitch", "twitch");
	platform->addItem("Kick", "kick");

	triggerForm->addRow("Platform", platform);
	auto line = [&](const char *name, int max) {
		auto *edit = new QLineEdit;
		edit->setObjectName(name);
		edit->setMaxLength(max);
		return edit;
	};
	auto *channel = line("chat-trigger-channel", 100);
	auto *user = line("chat-trigger-user", 128);
	auto *command = line("chat-trigger-command", 64);
	triggerForm->addRow("Channel", channel);
	triggerForm->addRow("Authorized provider user ID", user);
	triggerForm->addRow("Exact command", command);
	auto *rewardId = line("chat-trigger-reward-id", 128);
	triggerForm->addRow("Exact reward ID (any viewer)", rewardId);
	auto *timerName = line("chat-trigger-timer-name", 64);
	auto *seconds = new QSpinBox;
	seconds->setObjectName("chat-trigger-timer-seconds");
	seconds->setRange(2, 86400);
	seconds->setValue(60);
	seconds->setSuffix(" s");
	triggerForm->addRow("Timer name", timerName);
	triggerForm->addRow("Interval", seconds);
	auto *triggerHint = new QLabel;
	triggerHint->setWordWrap(true);
	triggerForm->addRow(triggerHint);
	// Viewer counter rules may accept any actor, but never arbitrary OBS actions.
	bool viewerAction = false;
	auto updateTrigger = [&] {
		const bool hotkey = trigger->currentData() == "hotkey";
		const bool timer = trigger->currentData() == "timer";
		const bool reward = trigger->currentData() == "reward";
		const bool native = trigger->currentData() == "lifecycle";
		const bool media = trigger->currentData() == "media";
		lifecycle->setEnabled(native);
		mediaSource->setEnabled(media);
		mediaEvent->setEnabled(media);
		hotkeySlot->setEnabled(hotkey);
		timerName->setEnabled(timer);
		seconds->setEnabled(timer);
		platform->setEnabled(!hotkey && !timer && !native && !media);
		channel->setEnabled(!hotkey && !timer && !native && !media);
		user->setEnabled(!hotkey && !timer && !reward && !native && !media && !viewerAction);
		command->setEnabled(!hotkey && !timer && !reward && !native && !media);
		rewardId->setEnabled(reward);
		triggerForm->setRowVisible(lifecycle, native);
		triggerForm->setRowVisible(mediaSource, media);
		triggerForm->setRowVisible(mediaEvent, media);
		triggerForm->setRowVisible(hotkeySlot, hotkey);
		triggerForm->setRowVisible(timerName, timer);
		triggerForm->setRowVisible(seconds, timer);
		triggerForm->setRowVisible(platform, !hotkey && !timer && !native && !media);
		triggerForm->setRowVisible(channel, !hotkey && !timer && !native && !media);
		triggerForm->setRowVisible(user, !hotkey && !timer && !reward && !native && !media && !viewerAction);
		triggerForm->setRowVisible(command, !hotkey && !timer && !reward && !native && !media);
		triggerForm->setRowVisible(rewardId, reward);
		triggerHint->setText(
			hotkey  ? "Assign this slot in OBS Settings → Hotkeys."
			: timer ? "First run occurs after one full interval."
			: reward
				? "Any viewer redeeming this exact reward can trigger the action. Enable native event sharing in Chatterino12."
			: native ? "Completed OBS output event, not a start or stop request."
			: media ? "Native playback signal for this source. Manual stop and errors are not completion."
			: viewerAction ? "Any viewer using this exact command updates only their own counter."
				       : "Enable native event sharing for this channel in Chatterino12.");
	};
	connect(trigger, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateTrigger(); });

	auto *kind = new QComboBox;
	kind->setObjectName("chat-trigger-kind");
	kind->addItem("Scene item visibility", "visibility");
	kind->addItem("Run saved timeline", "timeline");
	kind->addItem("Update integer variable", "counter");
	kind->addItem("Update viewer counter", "viewer-counter");
	kind->addItem("Filter enabled", "filter");
	kind->addItem("Set parameter value", "parameter");
	kind->addItem("Switch scene", "scene");
	kind->addItem("Control media", "media");
	kind->addItem("Recall production look", "morph");
	actionForm->addRow("Action type", kind);
	auto *path = new QLineEdit;
	path->setObjectName("chat-trigger-sequence");
	path->setMaxLength(1024);
	auto *browse = new QPushButton("Browse…");
	auto *fileRow = new QHBoxLayout;
	fileRow->addWidget(path, 1);
	fileRow->addWidget(browse);
	actionForm->addRow("Sequence file", fileRow);
	auto *queue = new QComboBox;
	queue->setObjectName("chat-trigger-queue");
	queue->addItem("Refuse if busy", "drop");
	queue->addItem("Wait in shared queue", "fifo");
	actionForm->addRow("When sequence busy", queue);

	connect(browse, &QPushButton::clicked, &dialog, [&] {
		const auto selected = QFileDialog::getOpenFileName(&dialog, "Choose saved timeline", path->text(),
								   "Timeline JSON (*.json)");
		if (!selected.isEmpty())
			path->setText(selected);
	});

	auto *target = new QComboBox;
	target->setObjectName("chat-trigger-target");
	target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	target->setMinimumContentsLength(18);
	target->addItem("Select a scene item", QString());
	const auto targets = MacroParameter::targets();
	for (const auto &entry : targets)
		if (SceneItemTarget::isExplicit(entry.sourceUuid))
			target->addItem(entry.label, entry.sourceUuid);
	for (const auto &entry : targets)
		if (!entry.filterUuid.isEmpty())
			target->addItem(entry.label, FilterTarget::encode(entry.sourceUuid, entry.filterUuid));
	obs_frontend_source_list sceneList{};
	obs_frontend_get_scenes(&sceneList);
	for (size_t i = 0; i < sceneList.sources.num; ++i) {
		auto *scene = sceneList.sources.array[i];
		target->addItem(QString::fromUtf8(obs_source_get_name(scene)), SceneTarget::encode(scene));
	}
	obs_frontend_source_list_free(&sceneList);
	for (int i = 1; i < mediaSource->count(); ++i)
		target->addItem(mediaSource->itemText(i), "media:v1:" + mediaSource->itemData(i).toString());
	if (auto *morph = morph_ ? morph_() : nullptr)
		for (const auto &entry : morph->recallChoices())
			target->addItem(entry.label, "morph:v1:" + entry.id);
	actionForm->addRow("Target", target);
	auto *visible = new QComboBox;
	visible->addItem("Hide", false);
	visible->addItem("Show", true);

	actionForm->addRow("Action", visible);
	auto *mediaActionEditor = new MediaActionEditor("automation-media-action");
	actionForm->addRow(mediaActionEditor);
	auto *morphEditor = new MorphActionEditor("automation-morph");
	actionForm->addRow(morphEditor);
	auto *parameter = new ParameterActionEditor("automation-parameter");
	actionForm->addRow(parameter);
	auto *varName = line("chat-trigger-variable", 64);
	auto *varOp = new QComboBox;
	varOp->setObjectName("chat-trigger-variable-op");
	varOp->addItem("Set", "set");
	varOp->addItem("Add", "add");
	auto spin = [](const char *name) {
		auto *box = new QSpinBox;
		box->setObjectName(name);
		box->setRange(-AutomationVariables::limit, AutomationVariables::limit);
		return box;
	};
	auto *amount = spin("chat-trigger-variable-value");
	actionForm->addRow("Variable name", varName);
	actionForm->addRow("Operation", varOp);
	actionForm->addRow("Value", amount);
	auto *thenEditor = new FollowupEditor("automation-then", target);
	actionForm->addRow(thenEditor);
	auto *failureEditor = new FollowupEditor("automation-failure", target);
	failureEditor->setTitle("If playback is incomplete");
	actionForm->addRow(failureEditor);
	// Optional false branch uses the same action vocabulary and exact targets.
	auto *alternate = new QGroupBox("If false");
	alternate->setObjectName("automation-else-node");
	auto *elseForm = new WorkflowNodeForm(alternate);
	auto *elseKind = new QComboBox;
	elseKind->setObjectName("automation-else-kind");
	elseKind->addItem("Skip", "");
	for (int i = 0; i < kind->count(); ++i)
		if (kind->itemData(i) != "viewer-counter")
			elseKind->addItem(kind->itemText(i), kind->itemData(i));
	elseForm->addRow("Action type", elseKind);
	auto *elseTarget = new QComboBox;
	elseTarget->setObjectName("automation-else-target");
	elseTarget->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	elseTarget->setMinimumContentsLength(18);
	for (int i = 0; i < target->count(); ++i)
		elseTarget->addItem(target->itemText(i), target->itemData(i));
	elseForm->addRow("Target", elseTarget);
	auto *elseVisible = new QComboBox;
	elseVisible->setObjectName("automation-else-visible");
	elseVisible->addItem("Hide", false);
	elseVisible->addItem("Show", true);
	elseForm->addRow("Action", elseVisible);
	auto *elseMediaAction = new MediaActionEditor("automation-else-media-action");
	elseForm->addRow(elseMediaAction);
	auto *elseMorph = new MorphActionEditor("automation-else-morph");
	elseForm->addRow(elseMorph);
	auto *elseParameter = new ParameterActionEditor("automation-else-parameter");
	elseForm->addRow(elseParameter);
	auto *elsePath = line("automation-else-path", 1024);
	auto *elseBrowse = new QPushButton("Browse…");
	auto *elseFileRow = new QHBoxLayout;
	elseFileRow->addWidget(elsePath, 1);
	elseFileRow->addWidget(elseBrowse);
	elseForm->addRow("Sequence file", elseFileRow);
	connect(elseBrowse, &QPushButton::clicked, &dialog, [&] {
		const auto selected = QFileDialog::getOpenFileName(&dialog, "Choose saved timeline", elsePath->text(),
								   "Timeline JSON (*.json)");
		if (!selected.isEmpty())
			elsePath->setText(selected);
	});
	auto *elseQueue = new QComboBox;
	elseQueue->setObjectName("automation-else-queue");
	for (int i = 0; i < queue->count(); ++i)
		elseQueue->addItem(queue->itemText(i), queue->itemData(i));
	elseForm->addRow("When sequence busy", elseQueue);
	auto *elseName = line("automation-else-variable", 64);
	auto *elseOp = new QComboBox;
	elseOp->setObjectName("automation-else-operation");
	elseOp->addItem("Set", "set");
	elseOp->addItem("Add", "add");
	auto *elseAmount = spin("automation-else-amount");
	elseForm->addRow("Variable name", elseName);
	elseForm->addRow("Operation", elseOp);
	elseForm->addRow("Value", elseAmount);
	auto *elseThenEditor = new FollowupEditor("automation-else-then", target);
	elseForm->addRow(elseThenEditor);
	auto *elseFailureEditor = new FollowupEditor("automation-else-failure", target);
	elseFailureEditor->setTitle("If playback is incomplete");
	elseForm->addRow(elseFailureEditor);
	auto updateElse = [&] {
		const auto selected = elseKind->currentData().toString();
		const bool boolean = selected == "visibility" || selected == "filter";
		updateActionTarget(elseTarget, elseVisible, selected);
		elseForm->setRowVisible(elseTarget,
					boolean || selected == "scene" || selected == "media" || selected == "morph");
		elseForm->setRowVisible(elseMorph, selected == "morph");
		elseForm->setRowVisible(elseMediaAction, selected == "media");
		elseForm->setRowVisible(elseVisible, boolean);
		elseForm->setRowVisible(elseParameter, selected == "parameter");
		elseForm->setRowVisible(elseFileRow, selected == "timeline");
		elseForm->setRowVisible(elseQueue, selected == "timeline");
		elseForm->setRowVisible(elseName, selected == "counter");
		elseForm->setRowVisible(elseOp, selected == "counter");
		elseForm->setRowVisible(elseAmount, selected == "counter");
		elseForm->setRowVisible(elseThenEditor, !selected.isEmpty());
		elseForm->setRowVisible(elseFailureEditor, selected == "timeline");
		elseThenEditor->setTitle(selected == "timeline" ? "After playback finishes" : "Then (in order)");
	};
	connect(elseKind, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateElse(); });
	actionForm->addRow(alternate);
	auto *conditionName = line("chat-trigger-condition-name", 64);
	auto *conditionOp = new QComboBox;
	conditionOp->setObjectName("chat-trigger-condition-op");
	conditionOp->addItem("Always", "");
	for (const auto *op : {"==", "!=", ">=", "<=", ">", "<"})
		conditionOp->addItem(op, op);
	auto *threshold = spin("chat-trigger-condition-value");
	conditionForm->addRow("Comparison", conditionOp);
	conditionForm->addRow("Variable", conditionName);
	conditionForm->addRow("Compare to", threshold);
	auto *termCount = new QSpinBox;
	termCount->setObjectName("automation-condition-count");
	termCount->setRange(1, AutomationVariables::maxTerms);
	conditionForm->addRow("Comparisons", termCount);
	auto *mode = new QComboBox;
	mode->setObjectName("automation-condition-mode");
	mode->addItem("All (AND)", "all");
	mode->addItem("Any (OR)", "any");
	conditionForm->addRow("Match", mode);
	struct ExtraTerm {
		QGroupBox *box;
		QLineEdit *name;
		QComboBox *op;
		QSpinBox *value;
	};
	std::array<ExtraTerm, AutomationVariables::maxTerms - 1> extra{};
	for (size_t i = 0; i < extra.size(); ++i) {
		const auto suffix = QByteArray::number(i + 2);
		auto *box = new QGroupBox(QString("Comparison %1").arg(i + 2));
		auto *form = new WorkflowNodeForm(box);
		auto *name = line(("automation-condition-name-" + suffix).constData(), 64);
		auto *op = new QComboBox;
		op->setObjectName("automation-condition-op-" + suffix);
		for (int j = 1; j < conditionOp->count(); ++j)
			op->addItem(conditionOp->itemText(j), conditionOp->itemData(j));
		auto *value = spin(("automation-condition-value-" + suffix).constData());
		form->addRow("Variable", name);
		form->addRow("Comparison", op);
		form->addRow("Compare to", value);
		conditionForm->addRow(box);
		extra[i] = {box, name, op, value};
	}

	auto *gateHint = new QLabel;
	gateHint->setWordWrap(true);
	conditionForm->addRow(gateHint);
	auto *status = new QLabel(variables_.valid() ? QString("Stored variables: %1").arg(variables_.values().size())
						     : "Stored variables are invalid; variable actions disabled.");
	status->setWordWrap(true);
	conditionForm->addRow(status);
	// Automation is suspended for the lifetime of this editor, so this is a
	// stable, collection-local snapshot, not an independently editable store.
	auto *inspect = new QPushButton("Show stored variables");
	inspect->setObjectName("automation-variable-inspect");
	inspect->setCheckable(true);
	inspect->setEnabled(variables_.valid());
	conditionForm->addRow(inspect);
	auto *snapshot = new QPlainTextEdit;
	snapshot->setObjectName("automation-variable-snapshot");
	snapshot->setAccessibleName("Stored automation variables");
	snapshot->setReadOnly(true);
	snapshot->setLineWrapMode(QPlainTextEdit::NoWrap);
	snapshot->setMaximumHeight(140);
	QStringList rows;
	const auto &values = variables_.values();
	for (auto it = values.constBegin(); it != values.constEnd(); ++it)
		rows.append(QString("%1 = %2").arg(it.key()).arg(it.value().toInt()));
	snapshot->setPlainText(rows.isEmpty() ? QStringLiteral("No stored variables.") : rows.join(QLatin1Char('\n')));
	conditionForm->addRow(snapshot);
	snapshot->hide();
	connect(inspect, &QPushButton::toggled, &dialog, [inspect, snapshot](bool shown) {
		inspect->setText(shown ? "Hide stored variables" : "Show stored variables");
		snapshot->setVisible(shown);
	});
	auto *rankingToggle = new QPushButton("Show viewer leaderboards");
	rankingToggle->setObjectName("automation-viewer-ranking-toggle");
	rankingToggle->setCheckable(true);
	rankingToggle->setEnabled(viewerCounters_.valid());
	conditionForm->addRow(rankingToggle);
	auto *rankingGroup = new QComboBox;
	rankingGroup->setObjectName("automation-viewer-ranking-group");
	rankingGroup->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	rankingGroup->setMinimumContentsLength(18);
	for (const auto &group : viewerCounters_.groups())
		rankingGroup->addItem(group, group);
	conditionForm->addRow("Platform / channel / counter", rankingGroup);
	auto *ranking = new QPlainTextEdit;
	ranking->setObjectName("automation-viewer-ranking");
	ranking->setAccessibleName("Viewer counter leaderboard");
	ranking->setReadOnly(true);
	ranking->setLineWrapMode(QPlainTextEdit::NoWrap);
	ranking->setMaximumHeight(180);
	conditionForm->addRow(ranking);
	auto refreshRanking = [this, ranking, rankingGroup] {
		const auto rows = viewerCounters_.ranking(rankingGroup->currentData().toString());
		ranking->setPlainText(rows.isEmpty() ? QStringLiteral("No viewer counters.") : rows.join(QLatin1Char('\n')));
	};
	refreshRanking();
	conditionForm->setRowVisible(rankingGroup, false);
	ranking->hide();
	connect(rankingGroup, &QComboBox::currentIndexChanged, &dialog, [refreshRanking](int) { refreshRanking(); });
	connect(rankingToggle, &QPushButton::toggled, &dialog, [=](bool shown) {
		rankingToggle->setText(shown ? "Hide viewer leaderboards" : "Show viewer leaderboards");
		conditionForm->setRowVisible(rankingGroup, shown);
		ranking->setVisible(shown);
	});
	if (!viewerCounters_.valid()) {
		auto *invalid = new QLabel("Viewer counter storage is invalid; original data preserved.");
		invalid->setWordWrap(true);
		conditionForm->addRow(invalid);
	}
	auto updateCondition = [&] {
		const bool gated = !conditionOp->currentData().toString().isEmpty();
		conditionName->setEnabled(gated);
		threshold->setEnabled(gated);
		conditionForm->setRowVisible(conditionName, gated);
		conditionForm->setRowVisible(threshold, gated);
		conditionForm->setRowVisible(termCount, gated);
		conditionForm->setRowVisible(mode, gated && termCount->value() > 1);
		for (size_t i = 0; i < extra.size(); ++i)
			conditionForm->setRowVisible(extra[i].box, gated && int(i) + 2 <= termCount->value());

		actionForm->setRowVisible(alternate, gated);
		qobject_cast<QGroupBox *>(actionForm->parentWidget())
			->setTitle(gated ? "3  If true / If false" : "3  Action");
		gateHint->setText(
			gated ? "True → primary action\nFalse → alternate action (or skip)\nMissing or invalid value → skip both"
			      : "Always run the action when the trigger is admitted.");
	};
	connect(conditionOp, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateCondition(); });
	connect(termCount, &QSpinBox::valueChanged, &dialog, [&](int) { updateCondition(); });

	auto updateKind = [&] {
		const bool timeline = kind->currentData() == "timeline";
		path->setEnabled(timeline);
		queue->setEnabled(timeline);
		browse->setEnabled(timeline);
		viewerAction = kind->currentData() == "viewer-counter";
		updateTrigger();
		const bool counter = kind->currentData() == "counter" || viewerAction;
		updateActionTarget(target, visible, kind->currentData().toString());
		const bool isParameter = kind->currentData() == "parameter";
		target->setEnabled(!timeline && !counter && !isParameter);
		visible->setEnabled(!timeline && !counter && !isParameter && kind->currentData() != "scene" &&
				    kind->currentData() != "media" && kind->currentData() != "morph");
		varName->setEnabled(counter);
		varOp->setEnabled(counter);
		amount->setEnabled(counter);
		actionForm->setRowVisible(fileRow, timeline);
		actionForm->setRowVisible(queue, timeline);
		actionForm->setRowVisible(target, !timeline && !counter && !isParameter);
		actionForm->setRowVisible(visible,
					  !timeline && !counter && !isParameter && kind->currentData() != "scene" &&
						  kind->currentData() != "media" && kind->currentData() != "morph");
		actionForm->setRowVisible(parameter, isParameter);
		actionForm->setRowVisible(mediaActionEditor, kind->currentData() == "media");
		actionForm->setRowVisible(morphEditor, kind->currentData() == "morph");
		actionForm->setRowVisible(varName, counter);
		actionForm->setRowVisible(varOp, counter);
		actionForm->setRowVisible(amount, counter);
		thenEditor->setTitle(timeline ? "After playback finishes" : "Then (in order)");
		actionForm->setRowVisible(thenEditor, true);
		actionForm->setRowVisible(failureEditor, timeline);
	};
	auto *viewerHint = new QLabel("Viewer counters are standalone chat/reward actions; select Always and remove any follow-up actions. No other OBS actions are authorized by an open viewer command.");
	viewerHint->setWordWrap(true);
	actionForm->addRow(viewerHint);
	viewerHint->hide();
	connect(kind, &QComboBox::currentIndexChanged, &dialog, [=](int) {
		viewerHint->setVisible(kind->currentData() == "viewer-counter");
	});
	connect(kind, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateKind(); });

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
	outer->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	auto capture = [&]() {
		if (kind->currentData() == "viewer-counter") {
			const bool reward = trigger->currentData() == "reward";
			QJsonObject result{{"version", 13}, {"enabled", enabled->isChecked()},
					   {"platform", platform->currentData().toString()},
					   {"channel", channel->text().trimmed().toLower()},
					   {"trigger", reward ? QStringLiteral("reward") : QStringLiteral("viewer-chat")},
					   {"kind", "viewer-counter"}, {"name", varName->text().trimmed()},
					   {"operation", varOp->currentData().toString()}, {"amount", amount->value()}};
			if (reward)
				result["rewardId"] = rewardId->text().trimmed();
			else
				result["command"] = command->text();
			if ((!reward && trigger->currentData() != "chat") ||
			    !conditionOp->currentData().toString().isEmpty() || !thenEditor->actions().isEmpty())
				result["unsupported"] = true;
			return result;
		}
		QJsonObject result{{"version", 1},
				   {"enabled", enabled->isChecked()},
				   {"platform", platform->currentData().toString()},
				   {"channel", channel->text().trimmed().toLower()},
				   {"user", user->text().trimmed()},
				   {"command", command->text()},
				   {"target", target->currentData().toString()},
				   {"visible", visible->currentData().toBool()}};
		if (kind->currentData() == "morph") {
			result["version"] = 3;
			result["kind"] = "morph";
			result.remove("visible");
			morphEditor->capture(result);
		}
		if (kind->currentData() == "media") {
			result["version"] = 3;
			result["kind"] = "media";
			result.remove("visible");
			mediaActionEditor->capture(result);
		}
		if (kind->currentData() == "scene") {
			result["version"] = 3;
			result["kind"] = "scene";
			result.remove("visible");
		}
		if (kind->currentData() == "parameter") {
			result["version"] = 3;
			result["kind"] = "parameter";
			result["parameter"] = parameter->payload;
			result.remove("target");
			result.remove("visible");
		}
		if (kind->currentData() == "filter") {
			result["version"] = 3;
			result["kind"] = "filter";
		}
		if (kind->currentData() == "timeline") {
			result["version"] = 2;
			result["kind"] = "timeline";
			result["path"] = path->text();
			result["busy"] = queue->currentData().toString();
			result.remove("target");
			result.remove("visible");
		}
		if (kind->currentData() == "counter") {
			result["version"] = 3;
			result["kind"] = "counter";
			result["name"] = varName->text().trimmed();
			result["operation"] = varOp->currentData().toString();
			result["amount"] = amount->value();
			result.remove("target");
			result.remove("visible");
		}
		if (!conditionOp->currentData().toString().isEmpty()) {
			result["version"] = 3;
			result["kind"] = kind->currentData().toString();
			result["condition"] = QJsonObject{{"name", conditionName->text().trimmed()},
							  {"op", conditionOp->currentData().toString()},
							  {"value", threshold->value()}};
		}
		if (trigger->currentData() == "hotkey") {
			result["version"] = 4;
			result["trigger"] = "hotkey";
			result["slot"] = hotkeySlot->currentData().toInt();
			result["kind"] = kind->currentData().toString();
			for (const auto *key : {"platform", "channel", "user", "command"})
				result.remove(key);
		}
		if (trigger->currentData() == "timer") {
			result["version"] = 5;
			result["trigger"] = "timer";
			result["timerName"] = timerName->text().trimmed();
			result["seconds"] = seconds->value();
			result["kind"] = kind->currentData().toString();
			for (const auto *key : {"platform", "channel", "user", "command"})
				result.remove(key);
		}
		if (trigger->currentData() == "reward") {
			result["version"] = 6;
			result["trigger"] = "reward";
			result["rewardId"] = rewardId->text().trimmed();
			result["kind"] = kind->currentData().toString();
			result.remove("user");
			result.remove("command");
		}
		if (trigger->currentData() == "lifecycle") {
			result["version"] = 7;
			result["trigger"] = "lifecycle";
			result["event"] = lifecycle->currentData().toString();
			result["kind"] = kind->currentData().toString();
			for (const auto *key : {"platform", "channel", "user", "command"})
				result.remove(key);
		}
		if (trigger->currentData() == "media") {
			result["version"] = 7;
			result["trigger"] = "media";
			result["mediaSource"] = mediaSource->currentData().toString();
			result["event"] = mediaEvent->currentData().toString();
			result["kind"] = kind->currentData().toString();
			for (const auto *key : {"platform", "channel", "user", "command"})
				result.remove(key);
		}
		if (result.contains("condition") && !elseKind->currentData().toString().isEmpty()) {
			QJsonObject other{{"kind", elseKind->currentData().toString()}};
			if (other["kind"] == "visibility" || other["kind"] == "filter") {
				other["target"] = elseTarget->currentData().toString();
				other["visible"] = elseVisible->currentData().toBool();
			} else if (other["kind"] == "morph") {
				other["target"] = elseTarget->currentData().toString();
				elseMorph->capture(other);
			} else if (other["kind"] == "media") {
				other["target"] = elseTarget->currentData().toString();
				elseMediaAction->capture(other);
			} else if (other["kind"] == "scene") {
				other["target"] = elseTarget->currentData().toString();
			} else if (other["kind"] == "parameter") {
				other["parameter"] = elseParameter->payload;
			} else if (other["kind"] == "timeline") {
				other["path"] = elsePath->text();
				other["busy"] = elseQueue->currentData().toString();
			} else if (other["kind"] == "counter") {
				other["name"] = elseName->text().trimmed();
				other["operation"] = elseOp->currentData().toString();
				other["amount"] = elseAmount->value();
			}
			result["baseVersion"] = result["version"].toInt();
			result["version"] = 8;
			result["otherwise"] = other;
		}
		if (result.contains("condition") && termCount->value() > 1) {
			QJsonArray terms{result["condition"].toObject()};
			for (int i = 0; i < termCount->value() - 1; ++i)
				terms.append(QJsonObject{{"name", extra[i].name->text().trimmed()},
							 {"op", extra[i].op->currentData().toString()},
							 {"value", extra[i].value->value()}});
			if (!result.contains("baseVersion"))
				result["baseVersion"] = result["version"].toInt();
			result["version"] = 9;
			result["condition"] = QJsonObject{{"mode", mode->currentData().toString()}, {"terms", terms}};
		}
		const auto then = thenEditor->actions();
		const auto elseThen = elseThenEditor->actions();
		if (!then.isEmpty())
			result["then"] = then;
		if (result.contains("otherwise") && !elseThen.isEmpty())
			result["otherwiseThen"] = elseThen;
		if (result.contains("then") || result.contains("otherwiseThen")) {
			result["previousVersion"] = result["version"].toInt();
			result["version"] = (result.contains("then") && result.value("kind") == "timeline") ||
							    (result.contains("otherwiseThen") &&
							     result["otherwise"].toObject()["kind"] == "timeline")
						    ? 11
						    : 10;
		}
		const auto failure = failureEditor->actions();
		const auto elseFailure = elseFailureEditor->actions();
		if (result.value("kind") == "timeline" && !failure.isEmpty())
			result["onFailure"] = failure;
		if (result.contains("otherwise") && result.value("otherwise").toObject()["kind"] == "timeline" &&
		    !elseFailure.isEmpty())
			result["otherwiseFailure"] = elseFailure;
		if (result.contains("onFailure") || result.contains("otherwiseFailure")) {
			result["outcomeVersion"] = result["version"].toInt();
			result["version"] = 12;
		}
		return result;
	};
	auto load = [&]() {
		const auto rule = drafts.at(current).toObject();
		enabled->setChecked(rule["enabled"].toBool());
		trigger->setCurrentIndex(qMax(0, trigger->findData(rule["trigger"] == "viewer-chat"
								      ? QStringLiteral("chat") : rule["trigger"].toString())));
		timerName->setText(rule["timerName"].toString());
		lifecycle->setCurrentIndex(qMax(0, lifecycle->findData(rule["event"].toString())));
		const auto savedMedia = rule["mediaSource"].toString();
		if (!savedMedia.isEmpty() && mediaSource->findData(savedMedia) < 0)
			mediaSource->addItem("Unavailable saved media source", savedMedia);
		mediaSource->setCurrentIndex(qMax(0, mediaSource->findData(savedMedia)));
		mediaEvent->setCurrentIndex(qMax(0, mediaEvent->findData(rule["event"].toString())));
		rewardId->setText(rule["rewardId"].toString());
		seconds->setValue(rule["seconds"].toInt(60));
		hotkeySlot->setCurrentIndex(qMax(0, hotkeySlot->findData(rule["slot"].toInt())));
		updateTrigger();

		platform->setCurrentIndex(qMax(0, platform->findData(rule["platform"].toString())));
		channel->setText(rule["channel"].toString());
		user->setText(rule["user"].toString());
		command->setText(rule["command"].toString());
		kind->setCurrentIndex(qMax(0, kind->findData(rule["kind"].toString())));
		const auto saved = rule["target"].toString();
		if (!saved.isEmpty() && target->findData(saved) < 0)
			target->addItem("Unavailable saved target", saved);
		target->setCurrentIndex(qMax(0, target->findData(saved)));
		updateActionTarget(target, visible, kind->currentData().toString());
		visible->setCurrentIndex(rule["visible"].toBool() ? 1 : 0);
		path->setText(rule["path"].toString());
		queue->setCurrentIndex(rule["busy"] == "fifo" ? 1 : 0);
		varName->setText(rule["name"].toString());
		varOp->setCurrentIndex(qMax(0, varOp->findData(rule["operation"].toString())));
		amount->setValue(rule["amount"].toInt());
		parameter->load(rule["parameter"].toObject());
		mediaActionEditor->load(rule);
		morphEditor->load(rule);
		const auto storedCondition = rule["condition"].toObject();
		const auto terms = storedCondition["terms"].toArray();
		const auto condition = terms.isEmpty() ? storedCondition : terms.first().toObject();
		termCount->setValue(terms.isEmpty() ? 1 : terms.size());
		mode->setCurrentIndex(storedCondition["mode"] == "any" ? 1 : 0);
		for (size_t i = 0; i < extra.size(); ++i) {
			const auto term = int(i) + 1 < terms.size() ? terms.at(int(i) + 1).toObject() : QJsonObject{};
			extra[i].name->setText(term["name"].toString());
			extra[i].op->setCurrentIndex(qMax(0, extra[i].op->findData(term["op"].toString())));
			extra[i].value->setValue(term["value"].toInt());
		}
		conditionName->setText(condition["name"].toString());
		conditionOp->setCurrentIndex(qMax(0, conditionOp->findData(condition["op"].toString())));
		threshold->setValue(condition["value"].toInt());
		const auto other = rule["otherwise"].toObject();
		elseKind->setCurrentIndex(qMax(0, elseKind->findData(other["kind"].toString())));
		const auto alternateTarget = other["target"].toString();
		if (!alternateTarget.isEmpty() && elseTarget->findData(alternateTarget) < 0)
			elseTarget->addItem("Unavailable saved target", alternateTarget);
		elseTarget->setCurrentIndex(qMax(0, elseTarget->findData(alternateTarget)));
		updateActionTarget(elseTarget, elseVisible, elseKind->currentData().toString());
		elseVisible->setCurrentIndex(other["visible"].toBool() ? 1 : 0);
		elsePath->setText(other["path"].toString());
		elseQueue->setCurrentIndex(other["busy"] == "fifo" ? 1 : 0);
		elseName->setText(other["name"].toString());
		elseOp->setCurrentIndex(other["operation"] == "add" ? 1 : 0);
		elseAmount->setValue(other["amount"].toInt());
		elseParameter->load(other["parameter"].toObject());
		elseMediaAction->load(other);
		elseMorph->load(other);
		thenEditor->load(rule["then"].toArray());
		elseThenEditor->load(rule["otherwiseThen"].toArray());
		failureEditor->load(rule["onFailure"].toArray());
		elseFailureEditor->load(rule["otherwiseFailure"].toArray());
		updateElse();
		updateCondition();
		updateKind();
	};
	auto ruleLabel = [](const QJsonObject &rule, int i) {
		QString title;
		const auto type = rule["trigger"].toString();
		if (type == "hotkey")
			title = QString("Hotkey %1").arg(rule["slot"].toInt());
		else if (type == "timer")
			title = "Timer: " + rule["timerName"].toString();
		else if (type == "reward")
			title = "Reward: " + rule["rewardId"].toString();
		else if (type == "lifecycle")
			title = "OBS: " + rule["event"].toString();
		else if (type == "media") {
			OBSSourceAutoRelease source(obs_get_source_by_uuid(qPrintable(rule["mediaSource"].toString())));
			title = QString("Media: %1 · %2")
					.arg(controllableMedia(source) ? QString::fromUtf8(obs_source_get_name(source))
								       : QStringLiteral("Unavailable"))
					.arg(rule["event"] == "media-ended" ? "Ended" : "Started");
		} else
			title = rule["command"].toString();
		if (title.isEmpty())
			title = "New rule";
		else {
			if (!rule["channel"].toString().isEmpty())
				title += " · " + rule["channel"].toString();
			if (rule["kind"] == "timeline")
				title += " · Sequence";
			else if (rule["kind"] == "counter")
				title += " · Variable";
			else if (rule["kind"] == "viewer-counter")
				title += " · Viewer counter";
			else if (rule["kind"] == "morph")
				title += " · Recall look " + rule["look"].toString().toUpper();
			else if (rule["kind"] == "media")
				title += " · Media " + rule["operation"].toString();
			else if (rule["kind"] == "scene")
				title += " · Switch scene";
			else if (rule["kind"] == "parameter")
				title += " · Parameter";
			else if (rule["kind"] == "filter")
				title += rule["visible"].toBool() ? " · Enable filter" : " · Disable filter";
			else
				title += rule["visible"].toBool() ? " · Show" : " · Hide";
			if (rule["condition"].toObject().contains("terms"))
				title += rule["condition"].toObject()["mode"] == "all" ? " · AND" : " · OR";
			if (rule.contains("otherwise"))
				title += " · If/else";
			if (rule.contains("then") || rule.contains("otherwiseThen"))
				title += " · Multi-action";
			if (rule.contains("onFailure") || rule.contains("otherwiseFailure"))
				title += " · Recovery";
			if (!rule["enabled"].toBool())
				title += " (disabled)";
		}
		return QString::number(i + 1) + ". " + title;
	};
	auto refresh = [&]() {
		const QSignalBlocker blocked(selector);
		selector->clear();
		for (int i = 0; i < drafts.size(); ++i)
			selector->addItem(ruleLabel(drafts.at(i).toObject(), i));
		selector->setCurrentIndex(current);
		add->setEnabled(drafts.size() < maxRules);
	};
	auto updateLabel = [&] {
		if (selector->count() > current && current >= 0) {
			const QSignalBlocker blocked(selector);
			selector->setItemText(current, ruleLabel(capture(), current));
		}
	};
	connect(selector, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
		if (index < 0 || index >= drafts.size() || index == current)
			return;
		drafts.replace(current, capture());
		current = index;
		refresh();
		load();
	});
	connect(add, &QPushButton::clicked, &dialog, [&] {
		if (drafts.size() >= maxRules)
			return;
		drafts.replace(current, capture());
		appendDraft();
		current = drafts.size() - 1;
		refresh();
		load();
	});
	connect(remove, &QPushButton::clicked, &dialog, [&] {
		drafts.removeAt(current);
		draftIds.removeAt(current);
		if (drafts.isEmpty())
			appendDraft();
		current = qMin(current, int(drafts.size()) - 1);
		refresh();
		load();
	});
	refresh();
	load();
	for (auto *box : {trigger, lifecycle, mediaSource, mediaEvent, hotkeySlot, platform, kind, visible, conditionOp, elseKind})
		connect(box, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateLabel(); });
	for (auto *edit : {channel, command, rewardId, timerName})
		connect(edit, &QLineEdit::textChanged, &dialog, [&](const QString &) { updateLabel(); });
	connect(enabled, &QCheckBox::toggled, &dialog, [&](bool) { updateLabel(); });
	connect(termCount, &QSpinBox::valueChanged, &dialog, [&](int) { updateLabel(); });
	connect(thenEditor->count, &QSpinBox::valueChanged, &dialog, [&](int) { updateLabel(); });
	connect(elseThenEditor->count, &QSpinBox::valueChanged, &dialog, [&](int) { updateLabel(); });
	connect(failureEditor->count, &QSpinBox::valueChanged, &dialog, [&](int) { updateLabel(); });
	connect(elseFailureEditor->count, &QSpinBox::valueChanged, &dialog, [&](int) { updateLabel(); });
	connect(mode, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateLabel(); });
	connect(target, &QComboBox::currentTextChanged, target, &QWidget::setToolTip);
	target->setToolTip(target->currentText());
	connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
		drafts.replace(current, capture());
		QJsonArray next;
		QList<QString> nextIds;
		QSet<QString> keys;
		for (int i = 0; i < drafts.size(); ++i) {
			const auto rule = drafts.at(i).toObject();
			if (!rule["enabled"].toBool() && !rule.contains("trigger") &&
			    rule["channel"].toString().isEmpty() && rule["user"].toString().isEmpty() &&
			    rule["command"].toString().isEmpty() && rule["target"].toString().isEmpty() &&
			    rule["path"].toString().isEmpty() && rule["name"].toString().isEmpty() &&
			    !rule.contains("condition") && !rule.contains("then") && !rule.contains("parameter"))
				continue;
			const auto typed = AutomationRule::migrateLegacyRule(rule);
			const auto key = typed ? AutomationRule::matchKey(typed->trigger) : QString();
			auto *morph = morph_ ? morph_() : nullptr;
			const auto scope = collection();
			const bool available = !rule["enabled"].toBool() ||
					       (mediaAvailable(rule) && actionAvailable(rule, morph, scope) &&
						(!rule.contains("otherwise") ||
						 actionAvailable(rule["otherwise"].toObject(), morph, scope)) &&
						followupsAvailable(rule, "then", morph, scope) &&
						followupsAvailable(rule, "otherwiseThen", morph, scope) &&
						followupsAvailable(rule, "onFailure", morph, scope) &&
						followupsAvailable(rule, "otherwiseFailure", morph, scope));
			if (!typed || keys.contains(key) || !available) {
				current = i;
				refresh();
				load();
				QMessageBox::warning(
					&dialog, "Invalid trigger",
					"Each chat rule needs a valid channel, provider user ID and exact command; reward rules need an exact provider, channel and reward ID; lifecycle rules need a unique event; media rules need a unique source and event; hotkey rules need a unique slot; timers need a unique identifier and interval of 2–86400 seconds. Enabled targets must exist; sequence files must contain only bounded, exact visibility/filter/parameter cues with looping off. Variable names must be identifiers; conditions need a comparison and integer. Viewer counters require a chat command or reward, Always, and no follow-up actions. Duplicate commands for the same identity are not allowed.");
				return;
			}
			keys.insert(key);
			next.append(rule);
			nextIds.append(draftIds.at(i));
		}
		if (!ready_ || generation != generation_) {
			dialog.reject();
			return;
		}
		if (!invalidSaved_.isEmpty() &&
		    QMessageBox::question(&dialog, "Replace unreadable rules?",
					  "The existing rule document is from an unknown version or is damaged. "
					  "Saving will replace it. Cancel to preserve the original.",
					  QMessageBox::Save | QMessageBox::Cancel,
					  QMessageBox::Cancel) != QMessageBox::Save)
			return;
		if (!ready_ || generation != generation_) {
			dialog.reject();
			return;
		}
		if (!rules_.replace(next, nextIds)) {
			QMessageBox::warning(&dialog, "Invalid trigger",
					     "The rules could not be validated or exceed the 64 KiB saved-rule limit.");
			return;
		}
		invalidSaved_.clear();
		invalidate();
		obs_frontend_save();
		dialog.accept();
	});
	const auto available = dialog.screen()->availableGeometry();
	dialog.resize(qMin(1060, available.width() - 60), qMin(600, available.height() - 80));
	dialog.exec();
	dialog_.clear();
	resumeInputs();
}
void ChatTriggers::signal(void *ptr, const char *name, calldata_t *data)
{
	// Current Chatterino12 publishes on the GUI thread. Refuse other threads;
	// never read configuration or queue work on a foreign render/audio thread.
	if (std::strcmp(name, eventName) == 0 && guiThread())
		static_cast<ChatTriggers *>(ptr)->receive(data);
}
void ChatTriggers::receive(calldata_t *data)
{
	trace("Social events received");
	if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active()) {
		trace("Input paused");
		return;
	}
	if (rules_.rules().isEmpty()) {
		trace("No rules configured");
		return;
	}
	const char *raw = nullptr;
	if (!calldata_get_string(data, "json", &raw) || !raw) {
		trace("Malformed event");
		return;
	}
	size_t length = 0;
	while (length <= 65536 && raw[length])
		++length;
	if (!length || length > 65536) {
		trace("Malformed event");
		return;
	}
	receiveEvent(QJsonDocument::fromJson(QByteArray(raw, int(length))).object(), false);
}
void ChatTriggers::receiveEvent(const QJsonObject &event, bool external)
{
	if (external) {
		trace("Social events received");
		if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active())
			return;
	}
	const bool reserved = streamerbot_.matches(event["platform"].toString(), event["channelName"].toString());
	if (external != reserved) {
		trace("Input source not selected");
		return;
	}
	const auto type = event["type"].toString();
	const auto platform = event["platform"].toString();
	const auto channel = event["channelName"].toString();
	const auto id = event["id"].toString();
	const auto timestamp = event["timestamp"];
	const double age = double(QDateTime::currentMSecsSinceEpoch()) - timestamp.toDouble();
	if (event["origin"] != "live") {
		trace("Non-live event");
		return;
	}
	if ((platform != "twitch" && platform != "kick") || id.isEmpty() ||
	    id.size() > 256 || id.contains(QChar::Null) || !timestamp.isDouble() || age < -5000 || age > 30000) {
		trace("Unsupported or stale event");
		return;
	}
	const auto message = event["message"].toObject();
	const auto user = message["user"].toObject();
	const auto payload = event["data"].toObject();
	const auto reward = payload["reward"].toObject();
	const auto rewardId = reward["id"].toString();
	if (type == "message") {
		if (message["platform"] != platform || message["channelName"] != channel ||
		    user["platform"] != platform || event["user"].toObject()["id"] != user["id"] || message["id"] != id) {
			trace("Malformed event");
			return;
		}
	} else if (type == "reward-redemption") {
		const auto status = payload["status"].toString();
		const auto actor = event["user"].toObject();
		static const QRegularExpression identity("^[A-Za-z0-9_-]{1,128}$");
		if (!identity.match(rewardId).hasMatch() || payload["redemptionId"] != id ||
		    actor["platform"] != platform || actor["username"].toString().isEmpty() ||
		    (payload.contains("status") && status != "unfulfilled" && status != "fulfilled") ||
		    reward.contains("kind") || reward.contains("type") || payload.contains("bits")) {
			trace("Unsupported or stale event");
			return;
		}
	} else {
		trace("Unsupported or stale event");
		return;
	}
	const auto actor = type == "message" ? user : event["user"].toObject();
	const auto matched = rules_.matchSocial(platform, channel, type == "reward-redemption",
						actor["id"].toString(),
						type == "message" ? message["text"].toString() : rewardId);
	const int index = matched.action;
	const int viewerIndex = matched.viewer;
	if (index < 0 && viewerIndex < 0) {
		trace("No matching rule");
		return;
	}
	const auto identity = QString::fromUtf8(
		QJsonDocument(QJsonArray{type, platform, channel, id}).toJson(QJsonDocument::Compact));
	if (seen_.contains(identity)) {
		trace("Duplicate event");
		return;
	}
	if (seenOrder_.size() >= 512)
		seen_.remove(seenOrder_.dequeue());
	seen_.insert(identity);
	seenOrder_.enqueue(identity);
	if (viewerIndex >= 0)
		enqueueViewer(rules_.rules().at(viewerIndex), actor);
	if (index >= 0)
		dispatch(index, rules_.rules().at(index));
}

void ChatTriggers::enqueueViewer(const AutomationRule::Rule &rule, const QJsonObject &actor)
{
	if (viewerPending_.size() >= ViewerCounters::pendingCapacity) {
		trace("Viewer updates refused");
		blog(LOG_WARNING, "[Timeline] Viewer counter queue full; event refused");
		return;
	}
	const bool schedule = viewerPending_.isEmpty();
	viewerPending_.append({rule.trigger.platform, rule.trigger.channel, rule.primary.name,
			       actor["id"].toString(), actor["username"].toString(), rule.primary.operation,
			       rule.primary.amount});
	trace("Viewer updates queued");
	if (!schedule)
		return;
	const auto generation = generation_;
	const auto scope = collection();
	QMetaObject::invokeMethod(this, [this, generation, scope] {
		if (generation != generation_)
			return;
		const auto batch = std::exchange(viewerPending_, QList<ViewerUpdate>{});
		if (!ready_ || dialog_ || scope.isEmpty() || scope != collection() ||
		    obs_frontend_preview_program_mode_active()) {
			trace("Viewer updates cancelled", quint64(batch.size()));
			return;
		}
		int applied = 0;
		for (const auto &u : batch)
			applied += viewerCounters_.update(u.platform, u.channel, u.name, u.id, u.username, u.op, u.amount);
		trace("Viewer updates applied", quint64(applied));
		trace("Viewer updates refused", quint64(batch.size() - applied));
		if (applied)
			obs_frontend_save();
		if (applied != batch.size())
			blog(LOG_WARNING, "[Timeline] Viewer counters: %d/%d updates applied", applied, int(batch.size()));
	}, Qt::QueuedConnection);
}

bool ChatTriggers::preflightChain(const QList<AutomationRule::Action> &chain) const
{
	auto simulated = variables_;
	bool morphSeen = false;
	for (const auto &step : chain) {
		if (step.kind == AutomationRule::ActionKind::Morph && std::exchange(morphSeen, true))
			return false;
		if (step.kind == AutomationRule::ActionKind::Counter
			    ? !simulated.update(step.name, step.operation, step.amount)
			    : !nativeActionAvailable(step, morph_ ? morph_() : nullptr, collection())) {
			blog(LOG_WARNING, "[Timeline] Automation action chain refused in preflight");
			return false;
		}
	}
	return true;
}

void ChatTriggers::applyChain(const QList<AutomationRule::Action> &chain, const QString &scope, quint64 generation)
{
	auto sameScope = [&] {
		return generation == generation_ && ready_ && !dialog_ && !obs_frontend_preview_program_mode_active() &&
		       scope == collection();
	};
	if (!sameScope() || !preflightChain(chain)) {
		trace("Chain refused or incomplete");
		return;
	}
	bool changed = false;
	int completed = 0;
	bool submittedAsync = false;
	for (const auto &step : chain) {
		if (!sameScope())
			break;
		bool ok = false;
		if (step.kind == AutomationRule::ActionKind::Counter) {
			ok = variables_.update(step.name, step.operation, step.amount);
			changed |= ok;
		} else if (step.kind == AutomationRule::ActionKind::Visibility ||
			   step.kind == AutomationRule::ActionKind::Filter ||
			   step.kind == AutomationRule::ActionKind::Parameter ||
			   step.kind == AutomationRule::ActionKind::Scene ||
			   step.kind == AutomationRule::ActionKind::Media ||
			   step.kind == AutomationRule::ActionKind::Morph) {
			ok = run_(nativeActionRequest(step, scope));
		}
		if (!ok)
			break;
		submittedAsync |= step.kind == AutomationRule::ActionKind::Media ||
				  step.kind == AutomationRule::ActionKind::Morph;
		++completed;
	}
	if (changed && sameScope())
		obs_frontend_save();
	trace(completed == chain.size() ? (submittedAsync ? "Chain commands submitted" : "Chain applied")
					: "Chain refused or incomplete");
	blog(completed == chain.size() ? LOG_INFO : LOG_WARNING, "[Timeline] Automation action chain: %d/%d steps %s",
	     completed, int(chain.size()), submittedAsync ? "submitted/applied" : "applied");
}

void ChatTriggers::dispatch(int index, const AutomationRule::Rule &rule)
{
	if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active())
		return;
	if (pending_.contains(index) ||
	    clock_.elapsed() - lastDispatch_.value(index, -rule.cooldownMs) < rule.cooldownMs) {
		trace("Rule cooldown");
		return;
	}
	const auto current = collection();
	if (current.isEmpty())
		return;
	const auto generation = generation_;
	if (!rule.enabled || rule.primary.kind == AutomationRule::ActionKind::ViewerCounter)
		return;

	pending_.insert(index);
	trace("Rule queued");
	QMetaObject::invokeMethod(
		this,
		[this, generation, current, index, typed = rule] {
			if (generation != generation_)
				return;
			pending_.remove(index);
			if (!ready_ || dialog_ || obs_frontend_preview_program_mode_active()) {
				trace("Rule cancelled");
				return;
			}
			if (current != collection() || (typed.trigger.kind == AutomationRule::TriggerKind::Media &&
							!mediaStateMatches(index, typed))) {
				trace("Rule cancelled");
				return;
			}
			lastDispatch_.insert(index, clock_.elapsed());
			auto action = typed.primary;
			bool expected = true;
			if (typed.alternate) {
				const auto decision = variables_.evaluate(typed.condition->toJson());
				if (!decision) {
					trace("Condition unavailable or changed");
					blog(LOG_INFO, "[Timeline] Branch refused: condition unavailable");
					return;
				}
				expected = *decision;
				if (!expected)
					action = *typed.alternate;
			}
			const auto condition = [this, typed, expected] {
				if (!typed.condition)
					return true;
				const auto decision = variables_.evaluate(typed.condition->toJson());
				return decision && *decision == expected;
			};
			const auto followups = expected ? typed.onTrueThen : typed.onFalseThen;
			if (!followups.isEmpty() && action.kind != AutomationRule::ActionKind::Timeline) {
				if (!condition()) {
					trace("Condition unavailable or changed");
					return;
				}
				QList<AutomationRule::Action> chain{action};
				for (const auto &step : followups)
					chain.append(step);
				applyChain(chain, current, generation);
				return;
			}
			if (action.kind == AutomationRule::ActionKind::Counter) {
				const bool conditionOk = condition();
				const bool ok = conditionOk &&
						variables_.update(action.name, action.operation, action.amount);
				if (ok)
					obs_frontend_save();
				trace(!conditionOk ? "Condition unavailable or changed"
				      : ok         ? "Action applied"
						   : "Action refused");
				blog(ok ? LOG_INFO : LOG_WARNING, "[Timeline] Automation variable %s",
				     ok ? "updated" : "refused");
				return;
			}
			if (action.kind == AutomationRule::ActionKind::Timeline) {
				const auto failure = expected ? typed.onTrueFailure : typed.onFalseFailure;
				const auto admitted = sequences_.submit(
					action.path, current, action.fifo,
					[this, condition, followups] {
						return condition() &&
						       (followups.isEmpty() || preflightChain(followups));
					},
					[this, followups, failure, current, generation](bool successful) {
						trace(successful ? "Sequence completed" : "Sequence incomplete");
						const auto &next = successful ? followups : failure;
						if (!next.isEmpty())
							applyChain(next, current, generation);
					});
				using Admission = AutomationSequenceQueue::Admission;
				trace(admitted == Admission::Queued    ? "Sequence queued"
				      : admitted == Admission::Started ? "Sequence admitted"
								       : "Sequence refused");
				blog(admitted == Admission::Refused ? LOG_WARNING : LOG_INFO,
				     "[Timeline] Automation sequence %s",
				     admitted == Admission::Queued    ? "queued"
				     : admitted == Admission::Started ? "admitted"
								      : "refused");
			} else if (action.kind == AutomationRule::ActionKind::Visibility ||
				   action.kind == AutomationRule::ActionKind::Filter ||
				   action.kind == AutomationRule::ActionKind::Parameter ||
				   action.kind == AutomationRule::ActionKind::Scene ||
				   action.kind == AutomationRule::ActionKind::Media ||
				   action.kind == AutomationRule::ActionKind::Morph) {
				const auto request = nativeActionRequest(action, current);
				const bool conditionOk = condition();
				const bool ok = conditionOk && run_(request);
				const bool async = action.kind == AutomationRule::ActionKind::Media ||
						   action.kind == AutomationRule::ActionKind::Morph;
				trace(!conditionOk ? "Condition unavailable or changed"
				      : ok         ? (async ? "Command submitted" : "Action applied")
						   : "Action refused");
				blog(ok ? LOG_INFO : LOG_WARNING, "[Timeline] Automation trigger %s",
				     ok ? (async ? "submitted" : "applied") : "refused");
			}
		},
		Qt::QueuedConnection);
}
void ChatTriggers::save(obs_data_t *data, bool saving, void *ptr)
{
	auto &self = *static_cast<ChatTriggers *>(ptr);
	if (saving) {
		const auto bytes = self.invalidSaved_.isEmpty() ? self.rules_.serialize() : self.invalidSaved_;
		obs_data_set_string(data, storageKey, bytes.constData());
		obs_data_set_string(data, variablesKey, self.variables_.serialize().constData());
		obs_data_set_string(data, viewerCountersKey, self.viewerCounters_.serialize().constData());
		return;
	}
	self.invalidate();
	self.rules_.replace({});
	self.variables_.load(QByteArray(obs_data_get_string(data, variablesKey)));
	self.viewerCounters_.load(QByteArray(obs_data_get_string(data, viewerCountersKey)));
	self.invalidSaved_.clear();
	const char *raw = obs_data_get_string(data, storageKey);
	if (!raw || !*raw)
		return;
	const QByteArray bytes(raw);
	if (!self.rules_.load(bytes))
		self.invalidSaved_ = bytes;
}
void ChatTriggers::frontend(enum obs_frontend_event event, void *ptr)
{
	auto &self = *static_cast<ChatTriggers *>(ptr);
	// Only completed lifecycle edges; startup/shutdown requests are not triggers.
	// The GUI-thread dispatch applies the same readiness/generation checks as
	// other producers, and never invokes the action inline.
	if (guiThread() && self.ready_ && !self.dialog_ && !obs_frontend_preview_program_mode_active()) {
		for (const auto &entry : lifecycleEvents) {
			if (entry.event != event)
				continue;
			for (int i = 0; i < self.rules_.rules().size(); ++i) {
				const auto rule = self.rules_.rules().at(i);
				if (rule.enabled && rule.trigger.kind == AutomationRule::TriggerKind::Lifecycle &&
				    rule.trigger.event == entry.id) {
					self.dispatch(i, rule);
					break;
				}
			}
			return;
		}
	}
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		self.loaded_ = self.ready_ = true;
		self.resumeInputs();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		self.ready_ = self.loaded_;
		self.resumeInputs();
		break;
	case OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED:
		self.invalidate();
		break;
	case OBS_FRONTEND_EVENT_STUDIO_MODE_DISABLED:
		self.resumeInputs();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		// OBS destroys the frontend callback registry immediately after EXIT.
		self.frontendExited_ = true;
		self.loaded_ = false;
		[[fallthrough]];
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		self.ready_ = false;
		self.invalidate();
		if (self.dialog_)
			self.dialog_->reject();
		break;
	default:
		break;
	}
}
