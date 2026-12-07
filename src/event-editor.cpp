#include "event-editor.h"
#include "shared-controls/curve_canvas.hpp"
#include "data-condition.h"
#include "source-action.h"
#include "aitum-action.h"
#include <QSpinBox>
#include "theme-helpers.h"
#include "plugin-integrations.h"
#include "scene-item-target.h"
#include "media-target.h"
#include "filter-target.h"
#include "macro-parameter-widget.h"
#include <QtMath>

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>

#include <obs-frontend-api.h>
#include <obs-module.h>

// Keep historic numeric action IDs intact; only the picker groups paired actions.
static TimelineEventType actionCategory(TimelineEventType type)
{
	switch (type) {
	case TimelineEventType::SourceHide:
		return TimelineEventType::SourceShow;
	case TimelineEventType::MediaStop:
	case TimelineEventType::MediaPause:
	case TimelineEventType::MediaResume:
	case TimelineEventType::MediaSeekTo:
		return TimelineEventType::MediaStart;
	case TimelineEventType::FilterDisable:
		return TimelineEventType::FilterEnable;
	default:
		return type;
	}
}

EventEditor::EventEditor(const TimelineEvent &evt, QWidget *parent, bool allowFreeze)
	: QDialog(parent),
	  selectedColor(evt.color),
	  eventTimeMs(evt.timeMs),
	  isNewMode(false),
	  allowFreeze(allowFreeze)
{
	buildUi();
	preSelectFromEvent(evt);
}

EventEditor::EventEditor(double timeMs, QWidget *parent, bool allowFreeze)
	: QDialog(parent),
	  selectedColor(ThemeIcons::getDefaultColor(TimelineEventType::SceneSwitch)),
	  eventTimeMs(timeMs),
	  isNewMode(true),
	  allowFreeze(allowFreeze)
{
	buildUi();
	populateTargets(TimelineEventType::SceneSwitch);
}

void EventEditor::buildUi()
{
	auto *layout = new QFormLayout(this);
	layout->setSpacing(8);
	setMinimumWidth(400);

	typeCombo = new QComboBox(this);
	typeCombo->setObjectName("eventTypeCombo");
	typeCombo->addItem(obs_module_text("EventType.SceneSwitch"), static_cast<int>(TimelineEventType::SceneSwitch));
	typeCombo->addItem(obs_module_text("EventType.SourceVisibility"),
			   static_cast<int>(TimelineEventType::SourceShow));
	typeCombo->addItem(obs_module_text("EventType.MediaPlayback"), static_cast<int>(TimelineEventType::MediaStart));
	typeCombo->addItem(obs_module_text("EventType.FilterVisibility"),
			   static_cast<int>(TimelineEventType::FilterEnable));
	typeCombo->addItem(obs_module_text("EventType.HotkeyTrigger"),
			   static_cast<int>(TimelineEventType::HotkeyTrigger));
	typeCombo->addItem(obs_module_text("EventType.TriggerTimeline"),
			   static_cast<int>(TimelineEventType::TriggerTimeline));
	if (PluginIntegrations::instance().actionAvailable(TimelineEventType::DownstreamKeyerScene))
		typeCombo->addItem(obs_module_text("EventType.DownstreamKeyerScene"),
				   static_cast<int>(TimelineEventType::DownstreamKeyerScene));
	typeCombo->addItem(obs_module_text("EventType.SetParameterValue"),
			   static_cast<int>(TimelineEventType::SetParameterValue));
	if (allowFreeze)
		typeCombo->addItem(obs_module_text("EventType.FreezeTime"),
				   static_cast<int>(TimelineEventType::FreezeTime));
	if (allowFreeze)
		typeCombo->addItem(obs_module_text("EventType.DataConditionalScene"),
				   static_cast<int>(TimelineEventType::DataConditionalScene));
	typeCombo->addItem(obs_module_text("EventType.SourceAction"),
			   static_cast<int>(TimelineEventType::SourceAction));
	if (PluginIntegrations::instance().actionAvailable(TimelineEventType::AitumAction))
		typeCombo->addItem(obs_module_text("EventType.AitumAction"),
				   static_cast<int>(TimelineEventType::AitumAction));
	layout->addRow(obs_module_text("EventEditor.EventType"), typeCombo);

	actionLabel = new QLabel(obs_module_text("EventEditor.Action"), this);
	actionCombo = new QComboBox(this);
	actionCombo->setObjectName("eventActionCombo");
	layout->addRow(actionLabel, actionCombo);
	populateActionChoices(TimelineEventType::SceneSwitch, TimelineEventType::SceneSwitch);

	targetLabel = new QLabel(obs_module_text("EventEditor.TargetScene"), this);
	QWidget *targetContainer = new QWidget(this);
	QVBoxLayout *targetLayout = new QVBoxLayout(targetContainer);
	targetLayout->setContentsMargins(0, 0, 0, 0);
	targetLayout->setSpacing(4);
	hotkeySearchEdit = new QLineEdit(targetContainer);
	hotkeySearchEdit->setObjectName("hotkeySearchEdit");
	hotkeySearchEdit->setPlaceholderText(obs_module_text("EventEditor.SearchHotkeys"));
	hotkeySearchEdit->setClearButtonEnabled(true);
	hotkeySearchEdit->hide();
	targetCombo = new QComboBox(targetContainer);
	targetCombo->setObjectName("hotkeyTargetCombo");
	targetLayout->addWidget(hotkeySearchEdit);
	targetLayout->addWidget(targetCombo);
	layout->addRow(targetLabel, targetContainer);
	connect(hotkeySearchEdit, &QLineEdit::textChanged, this, &EventEditor::filterHotkeys);
	connect(targetCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
		if (static_cast<TimelineEventType>(typeCombo->currentData().toInt()) ==
		    TimelineEventType::HotkeyTrigger)
			preferredHotkeyId = targetCombo->itemData(index, Qt::UserRole + 1).toString();
	});

	// Timeline file selector (for TriggerTimeline)
	fileWidget = new QWidget(this);
	auto *fileLayout = new QHBoxLayout(fileWidget);
	fileLayout->setContentsMargins(0, 0, 0, 0);
	fileEdit = new QLineEdit(this);
	auto *browseFileBtn = new QPushButton(obs_module_text("EventEditor.Browse"), this);
	fileLayout->addWidget(fileEdit);
	fileLayout->addWidget(browseFileBtn);
	layout->addRow(obs_module_text("EventEditor.TimelineFile"), fileWidget);
	fileWidget->hide();

	connect(browseFileBtn, &QPushButton::clicked, this, [this]() {
		QString path = QFileDialog::getOpenFileName(this, obs_module_text("EventEditor.SelectTimeline"), "",
							    "JSON Files (*.json)");
		if (!path.isEmpty())
			fileEdit->setText(path);
	});

	// Transition selector (for SceneSwitch)
	transitionWidget = new QWidget(this);
	auto *transitionLayout = new QHBoxLayout(transitionWidget);
	transitionLayout->setContentsMargins(0, 0, 0, 0);
	auto *transitionLabel = new QLabel(obs_module_text("EventEditor.Transition"), this);
	transitionCombo = new QComboBox(this);
	transitionLayout->addWidget(transitionLabel);
	transitionLayout->addWidget(transitionCombo);
	layout->addRow(transitionWidget);
	transitionWidget->hide();

	// Separate downstream-keyer channel/scene controls; do not reuse main-scene switching.
	dskWidget = new QWidget(this);
	auto *dskLayout = new QFormLayout(dskWidget);
	dskLayout->setContentsMargins(0, 0, 0, 0);
	dskNameEdit = new QLineEdit(dskWidget);
	dskNameEdit->setObjectName("dskNameEdit");
	dskSceneEdit = new QLineEdit(dskWidget);
	dskSceneEdit->setObjectName("dskSceneEdit");
	dskViewEdit = new QLineEdit(dskWidget);
	dskViewEdit->setObjectName("dskViewEdit");
	dskLayout->addRow(obs_module_text("EventEditor.DskName"), dskNameEdit);
	dskLayout->addRow(obs_module_text("EventEditor.DskScene"), dskSceneEdit);
	dskLayout->addRow(obs_module_text("EventEditor.DskView"), dskViewEdit);
	layout->addRow(dskWidget);
	dskWidget->hide();

	mediaSeekWidget = new QWidget(this);
	auto *mediaSeekLayout = new QHBoxLayout(mediaSeekWidget);
	mediaSeekLayout->setContentsMargins(0, 0, 0, 0);
	mediaSeekLayout->addWidget(new QLabel(obs_module_text("EventEditor.MediaSeekPosition"), mediaSeekWidget));
	mediaSeekSpin = new QDoubleSpinBox(mediaSeekWidget);
	mediaSeekSpin->setObjectName("mediaSeekPosition");
	mediaSeekSpin->setRange(0.0, 86400.0);
	mediaSeekSpin->setDecimals(3);
	mediaSeekSpin->setSuffix(" sec");
	mediaSeekLayout->addWidget(mediaSeekSpin);
	layout->addRow(mediaSeekWidget);
	mediaSeekWidget->hide();

	parameterWidget = new QWidget(this);
	auto *parameterLayout = new QVBoxLayout(parameterWidget);
	parameterLayout->setContentsMargins(0, 0, 0, 0);
	parameterButton = new QPushButton(obs_module_text("EventEditor.DefineParameter"), parameterWidget);
	parameterButton->setObjectName("eventDefineParameter");
	parameterSummary = new QLabel(parameterWidget);
	parameterSummary->setWordWrap(true);
	parameterSummary->setTextFormat(Qt::PlainText);
	parameterLayout->addWidget(parameterButton);
	parameterLayout->addWidget(parameterSummary);
	layout->addRow(parameterWidget);
	parameterWidget->hide();
	connect(parameterButton, &QPushButton::clicked, this, &EventEditor::chooseDefinedParameter);
	updateDefinedParameterLabel();

	// Color picker + custom icon
	colorButton = new QPushButton(this);
	colorButton->setFixedSize(60, 24);
	colorButton->setStyleSheet(
		QString("background-color: %1; border: 1px solid palette(mid);").arg(selectedColor.name()));
	colorButton->setToolTip(obs_module_text("EventEditor.ClickColor"));
	connect(colorButton, &QPushButton::clicked, this, &EventEditor::pickColor);

	iconPathEdit = new QLineEdit(this);
	auto *browseIconBtn = new QPushButton(obs_module_text("EventEditor.Browse"), this);
	connect(browseIconBtn, &QPushButton::clicked, this, [this]() {
		QString path = QFileDialog::getOpenFileName(this, obs_module_text("EventEditor.SelectIcon"), "",
							    "SVG Files (*.svg)");
		if (!path.isEmpty())
			iconPathEdit->setText(path);
	});

	auto *colorIconLayout = new QHBoxLayout();
	colorIconLayout->addWidget(new QLabel(obs_module_text("EventEditor.Color"), this));
	colorIconLayout->addWidget(colorButton);
	colorIconLayout->addSpacing(20);
	colorIconLayout->addWidget(new QLabel(obs_module_text("EventEditor.CustomIcon"), this));
	colorIconLayout->addWidget(iconPathEdit);
	colorIconLayout->addWidget(browseIconBtn);
	colorIconLayout->addStretch();
	layout->addRow(colorIconLayout);

	freezeWidget = new QWidget(this);
	auto *freezeRow = new QHBoxLayout(freezeWidget);
	freezeRow->setContentsMargins(0, 0, 0, 0);
	freezeRow->addWidget(new QLabel(obs_module_text("EventEditor.FreezeDuration"), freezeWidget));
	freezeDurationSpin = new QDoubleSpinBox(freezeWidget);
	freezeDurationSpin->setObjectName("freezeDurationSpin");
	freezeDurationSpin->setDecimals(3);
	freezeDurationSpin->setRange(0.0, kMaxFreezeMs / 1000.0);
	freezeDurationSpin->setSuffix(" s");
	freezeDurationSpin->setValue(5.0);
	freezeRow->addWidget(freezeDurationSpin);
	freezeWidget->setToolTip(obs_module_text("EventEditor.FreezeTooltip"));
	layout->addRow(freezeWidget);
	freezeWidget->hide();

	conditionWidget = new QWidget(this);
	auto *conditionForm = new QFormLayout(conditionWidget);
	conditionForm->setContentsMargins(0, 0, 0, 0);
	conditionSource = new QComboBox(conditionWidget);
	conditionSource->setObjectName("dataConditionSource");
	conditionSource->addItem(obs_module_text("EventEditor.DataSourceSelect"), QString());
	obs_enum_sources(
		[](void *data, obs_source_t *source) {
			auto *combo = static_cast<QComboBox *>(data);
			if (!obs_source_removed(source) && !strcmp(obs_source_get_id(source), "url_source"))
				combo->addItem(QString::fromUtf8(obs_source_get_name(source)),
					       QString::fromUtf8(obs_source_get_uuid(source)));
			return true;
		},
		conditionSource);
	conditionOp = new QComboBox(conditionWidget);
	conditionOp->setObjectName("dataConditionOp");
	for (auto op : {">=", ">", "<=", "<", "true", "false"})
		conditionOp->addItem(op, op);
	conditionThreshold = new QDoubleSpinBox(conditionWidget);
	conditionThreshold->setObjectName("dataConditionThreshold");
	conditionThreshold->setDecimals(6);
	conditionThreshold->setRange(-1e12, 1e12);
	conditionThreshold->setValue(.5);
	conditionAge = new QSpinBox(conditionWidget);
	conditionAge->setObjectName("dataConditionAge");
	conditionAge->setRange(100, 60000);
	conditionAge->setValue(5000);
	conditionAge->setSuffix(" ms");
	conditionForm->addRow(obs_module_text("EventEditor.DataSource"), conditionSource);
	conditionForm->addRow(obs_module_text("EventEditor.DataCompare"), conditionOp);
	conditionForm->addRow(obs_module_text("EventEditor.DataThreshold"), conditionThreshold);
	conditionForm->addRow(obs_module_text("EventEditor.DataMaxAge"), conditionAge);
	auto *hint = new QLabel(obs_module_text("EventEditor.DataConditionHint"), conditionWidget);
	hint->setWordWrap(true);
	conditionForm->addRow(hint);
	connect(conditionOp, &QComboBox::currentIndexChanged, conditionWidget,
		[this](int i) { conditionThreshold->setEnabled(i < 4); });
	layout->addRow(conditionWidget);
	conditionWidget->hide();

	// Duration controls
	durationCheck = new QCheckBox(obs_module_text("EventEditor.HasDuration"), this);
	durationSpin = new QDoubleSpinBox(this);
	durationSpin->setRange(0.0, 3600.0);
	durationSpin->setSuffix(" sec");
	durationSpin->setDecimals(2);
	durationSpin->setSingleStep(0.5);
	durationSpin->setValue(5.0);
	durationSpin->setEnabled(false);
	connect(durationCheck, &QCheckBox::toggled, durationSpin, &QDoubleSpinBox::setEnabled);

	auto *durationLayout = new QHBoxLayout();
	durationLayout->addWidget(durationCheck);
	durationLayout->addWidget(durationSpin);
	layout->addRow(durationLayout);
	endingWidget = new QWidget(this);
	auto *endingLayout = new QHBoxLayout(endingWidget);
	endingLayout->setContentsMargins(0, 0, 0, 0);
	endingLayout->addWidget(new QLabel(obs_module_text("EventEditor.EndingState"), endingWidget));
	endingCombo = new QComboBox(endingWidget);
	endingCombo->setObjectName("eventEndActionCombo");
	endingLayout->addWidget(endingCombo);
	endingScene = new QLineEdit(endingWidget);
	endingScene->setObjectName("eventEndScene");
	endingScene->setPlaceholderText(obs_module_text("EventEditor.EndScene"));
	endingLayout->addWidget(endingScene);
	layout->addRow(endingWidget);
	endingWidget->hide();
	rampWidget = new QWidget(this);
	auto *rampLayout = new QFormLayout(rampWidget);
	rampLayout->setContentsMargins(0, 0, 0, 0);
	rampEnd = new QDoubleSpinBox(rampWidget);
	rampEnd->setObjectName("parameterRampEnd");
	rampEasing = new QComboBox(rampWidget);
	rampEasing->setObjectName("parameterRampEasing");
	rampEasing->addItem(obs_module_text("EventEditor.EaseLinear"), "linear");
	rampEasing->addItem(obs_module_text("EventEditor.EaseIn"), "ease-in");
	rampEasing->addItem(obs_module_text("EventEditor.EaseOut"), "ease-out");
	rampEasing->addItem(obs_module_text("EventEditor.EaseInOut"), "ease-in-out");
	rampEasing->setCurrentIndex(3);
	rampLayout->addRow(obs_module_text("EventEditor.RampEnd"), rampEnd);
	rampLayout->addRow(obs_module_text("EventEditor.RampEasing"), rampEasing);
	rampPreview = new hyperdsp::ui::CurveCanvas(rampWidget);
	rampPreview->setObjectName("parameterRampPreview");
	rampPreview->setAccessibleName(obs_module_text("EventEditor.RampEasing"));
	rampPreview->setToolTip(obs_module_text("EventEditor.RampEasing"));
	rampLayout->addRow(rampPreview);
	connect(rampEnd, &QDoubleSpinBox::valueChanged, this, &EventEditor::updateRampPreview);
	connect(rampEasing, &QComboBox::currentIndexChanged, this, &EventEditor::updateRampPreview);

	layout->addRow(rampWidget);
	rampWidget->hide();
	connect(durationCheck, &QCheckBox::toggled, this, [this] { updateRampControls(); });

	connect(durationCheck, &QCheckBox::toggled, this, &EventEditor::updateEndingStateVisibility);
	connect(endingCombo, &QComboBox::currentIndexChanged, this, &EventEditor::updateEndingStateVisibility);

	// Fine-tune exact time (seconds with millisecond precision)
	timeSpin = new QDoubleSpinBox(this);
	timeSpin->setObjectName("eventTimeSpin");
	timeSpin->setRange(0.0, 36000.0); // Up to 10 hours
	timeSpin->setDecimals(3);
	timeSpin->setSuffix(" sec");
	timeSpin->setSingleStep(0.1);
	timeSpin->setValue(eventTimeMs / 1000.0);
	initialDisplayedTimeSeconds = timeSpin->value();
	layout->addRow(obs_module_text("EventEditor.ExactTime"), timeSpin);

	// Time info label (updates as user changes timeSpin)
	int minutes = static_cast<int>(eventTimeMs / 1000.0) / 60;
	int seconds = static_cast<int>(eventTimeMs / 1000.0) % 60;
	int ms = static_cast<int>(eventTimeMs) % 1000;
	QString timeStr = QString("Event %1 at: %2:%3.%4")
				  .arg(isNewMode ? "will be placed" : "time")
				  .arg(minutes, 2, 10, QChar('0'))
				  .arg(seconds, 2, 10, QChar('0'))
				  .arg(ms / 10, 2, 10, QChar('0'));
	timeInfoLabel = new QLabel(timeStr, this);
	timeInfoLabel->setStyleSheet("font-style: italic;");
	layout->addRow(timeInfoLabel);

	// Connect live updates
	connect(timeSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double val) {
		int totalMs = static_cast<int>(val * 1000);
		int minutes = totalMs / 60000;
		int seconds = (totalMs / 1000) % 60;
		int ms = totalMs % 1000;
		timeInfoLabel->setText(QString("Event time: %1:%2.%3")
					       .arg(minutes, 2, 10, QChar('0'))
					       .arg(seconds, 2, 10, QChar('0'))
					       .arg(ms / 10, 2, 10, QChar('0')));
	});

	// Time controls are display-only when creating a new event (position determined by context)
	if (isNewMode) {
		timeSpin->setEnabled(false);
	}

	// Optional display label
	showLabelCheck = new QCheckBox(obs_module_text("EventEditor.ShowLabel"), this);
	labelEdit = new QLineEdit(this);
	labelEdit->setPlaceholderText("Optional display label (max 12 chars)");
	labelEdit->setMaxLength(12);
	labelEdit->setEnabled(false);
	connect(showLabelCheck, &QCheckBox::toggled, labelEdit, &QLineEdit::setEnabled);
	auto *labelRow = new QHBoxLayout();
	labelRow->addWidget(showLabelCheck);
	labelRow->addWidget(labelEdit);
	layout->addRow(obs_module_text("EventEditor.TimelineLabel"), labelRow);

	// Buttons
	auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttonBox, &QDialogButtonBox::accepted, this, &EventEditor::validateAndAccept);
	connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addRow(buttonBox);

	connect(typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &EventEditor::onTypeChanged);
	connect(actionCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &EventEditor::onActionChanged);
}

void EventEditor::populateActionChoices(TimelineEventType category, TimelineEventType selected)
{
	const QSignalBlocker blocker(actionCombo);
	actionCombo->clear();
	auto add = [this](const char *key, TimelineEventType type) {
		actionCombo->addItem(obs_module_text(key), static_cast<int>(type));
	};

	switch (category) {
	case TimelineEventType::SourceShow:
		add("EventEditor.ActionShow", TimelineEventType::SourceShow);
		add("EventEditor.ActionHide", TimelineEventType::SourceHide);
		break;
	case TimelineEventType::MediaStart:
		add("EventEditor.ActionRestart", TimelineEventType::MediaStart);
		add("EventEditor.ActionStop", TimelineEventType::MediaStop);
		add("EventEditor.ActionPause", TimelineEventType::MediaPause);
		add("EventEditor.ActionResume", TimelineEventType::MediaResume);
		add("EventEditor.ActionSeek", TimelineEventType::MediaSeekTo);
		break;
	case TimelineEventType::FilterEnable:
		add("EventEditor.ActionEnable", TimelineEventType::FilterEnable);
		add("EventEditor.ActionDisable", TimelineEventType::FilterDisable);
		break;
	default:
		break;
	}
	const bool hasOptions = actionCombo->count() > 0;
	actionLabel->setVisible(hasOptions);
	actionCombo->setVisible(hasOptions);
	if (hasOptions) {
		const int idx = actionCombo->findData(static_cast<int>(selected));
		actionCombo->setCurrentIndex(idx >= 0 ? idx : 0);
	}
}

TimelineEventType EventEditor::selectedActionType() const
{
	if (actionCombo->count() > 0)
		return static_cast<TimelineEventType>(actionCombo->currentData().toInt());
	return static_cast<TimelineEventType>(typeCombo->currentData().toInt());
}

void EventEditor::populateTargets(TimelineEventType evtType)
{
	hotkeySearchEdit->setVisible(evtType == TimelineEventType::HotkeyTrigger);
	if (evtType != TimelineEventType::HotkeyTrigger) {
		hotkeySearchEdit->clear();
		hotkeyChoices.clear();
		preferredHotkeyId.clear();
	}
	targetCombo->clear();
	targetCombo->setEnabled(true);
	dskWidget->setVisible(evtType == TimelineEventType::DownstreamKeyerScene);
	parameterWidget->setVisible(evtType == TimelineEventType::SetParameterValue);
	freezeWidget->setVisible(evtType == TimelineEventType::FreezeTime);
	conditionWidget->setVisible(evtType == TimelineEventType::DataConditionalScene);
	if (evtType == TimelineEventType::SetParameterValue || evtType == TimelineEventType::FreezeTime) {
		targetLabel->hide();
		targetCombo->hide();
		fileWidget->hide();
		transitionWidget->hide();
		return;
	}

	if (evtType == TimelineEventType::DownstreamKeyerScene) {
		targetLabel->hide();
		targetCombo->hide();
		fileWidget->hide();
		transitionWidget->hide();
		return;
	}
	targetLabel->show();

	if (evtType == TimelineEventType::TriggerTimeline) {
		targetLabel->setText(obs_module_text("EventEditor.TimelineFile"));
		targetCombo->hide();
		fileWidget->show();
		transitionWidget->hide();
		return;
	} else {
		targetCombo->show();
		fileWidget->hide();
	}

	if (evtType == TimelineEventType::SceneSwitch) {
		transitionWidget->show();
		transitionCombo->clear();
		transitionCombo->addItem("Current Transition (Default)", "");

		struct obs_frontend_source_list transitions = {};
		obs_frontend_get_transitions(&transitions);
		for (size_t i = 0; i < transitions.sources.num; i++) {
			obs_source_t *source = transitions.sources.array[i];
			const char *name = obs_source_get_name(source);
			transitionCombo->addItem(QString::fromUtf8(name));
		}
		obs_frontend_source_list_free(&transitions);
	} else {
		transitionWidget->hide();
	}

	if (evtType == TimelineEventType::SceneSwitch || evtType == TimelineEventType::DataConditionalScene) {
		targetLabel->setText(obs_module_text("EventEditor.TargetScene"));
		struct obs_frontend_source_list scenes = {};
		obs_frontend_get_scenes(&scenes);
		for (size_t i = 0; i < scenes.sources.num; i++) {
			obs_source_t *source = scenes.sources.array[i];
			const char *name = obs_source_get_name(source);
			targetCombo->addItem(QString::fromUtf8(name));
		}
		obs_frontend_source_list_free(&scenes);

		if (targetCombo->count() == 0) {
			targetCombo->addItem("(No scenes available)");
			targetCombo->setEnabled(false);
		}
	} else if (evtType == TimelineEventType::AitumAction) {
		targetLabel->setText(obs_module_text("EventType.AitumAction"));
		for (const auto &choice : AitumAction::choices())
			targetCombo->addItem(choice.label,
					     QVariantList{choice.label, AitumAction::encode(choice.binding)});
		if (!targetCombo->count()) {
			targetCombo->addItem("(No Aitum actions available)");
			targetCombo->setEnabled(false);
		}
	} else if (evtType == TimelineEventType::SourceAction) {
		targetLabel->setText(obs_module_text("EventEditor.TargetSourceAction"));
		for (const auto &choice : NativeSourceAction::choices())
			targetCombo->addItem(choice.name + " — " + choice.binding.label,
					     QVariantList{choice.name, NativeSourceAction::encode(choice.binding)});
		if (targetCombo->count() == 0) {
			targetCombo->addItem(obs_module_text("EventEditor.NoSourceActions"));
			targetCombo->setEnabled(false);
		}
	} else if (evtType == TimelineEventType::SourceShow || evtType == TimelineEventType::SourceHide) {
		targetLabel->setText(obs_module_text("EventEditor.TargetSource"));
		obs_source_t *currentScene = obs_frontend_get_current_scene();
		if (currentScene) {
			obs_scene_t *scene = obs_scene_from_source(currentScene);
			if (scene) {
				SceneItemTarget::visit(
					scene, QString::fromUtf8(obs_source_get_name(currentScene)),
					[this](obs_scene_t *owner, obs_sceneitem_t *item, const QString &name,
					       const QString &path) {
						const auto key = SceneItemTarget::key(owner, item);
						targetCombo->addItem(
							path + QStringLiteral(" [%1]").arg(obs_sceneitem_get_id(item)),
							QVariantList{name, key});
					});
			}
			obs_source_release(currentScene);
		}
		if (targetCombo->count() == 0) {
			targetCombo->addItem("(No sources in current scene)");
			targetCombo->setEnabled(false);
		}
	} else if (isMediaAction(evtType)) {
		targetLabel->setText(obs_module_text("EventEditor.TargetMedia"));
		QSet<QString> seen;
		auto add = [&](obs_source_t *source, const QString &path) {
			if (!source || obs_source_removed(source) ||
			    !(obs_source_get_output_flags(source) & OBS_SOURCE_CONTROLLABLE_MEDIA))
				return;
			const QString uuid = QString::fromUtf8(obs_source_get_uuid(source));
			if (uuid.isEmpty() || seen.contains(uuid))
				return;
			seen.insert(uuid);
			targetCombo->addItem(path, QVariantList{QString::fromUtf8(obs_source_get_name(source)), uuid});
		};
		auto visit = [&](obs_source_t *root) {
			SceneItemTarget::visit(obs_scene_from_source(root),
					       QString::fromUtf8(obs_source_get_name(root)),
					       [&](obs_scene_t *, obs_sceneitem_t *item, const QString &,
						   const QString &path) { add(obs_sceneitem_get_source(item), path); });
		};
		if (auto *current = obs_frontend_get_current_scene()) {
			visit(current);
			obs_source_release(current);
		}
		// Also allow cueing media in another scene before switching to it.
		obs_frontend_source_list scenes = {};
		obs_frontend_get_scenes(&scenes);
		for (size_t i = 0; i < scenes.sources.num; ++i)
			visit(scenes.sources.array[i]);
		obs_frontend_source_list_free(&scenes);
		if (targetCombo->count() == 0) {
			targetCombo->addItem(obs_module_text("EventEditor.NoMediaSources"));
			targetCombo->setEnabled(false);
		}
	} else if (evtType == TimelineEventType::FilterEnable || evtType == TimelineEventType::FilterDisable) {
		targetLabel->setText(obs_module_text("EventEditor.TargetFilter"));
		// Share the collection-wide target catalog with Macro Strip.
		for (const auto &target : MacroParameter::targets()) {
			if (target.filterUuid.isEmpty())
				continue;
			auto *owner = obs_get_source_by_uuid(target.sourceUuid.toUtf8().constData());
			auto *filter = FilterTarget::resolveOwned(owner, target.filterUuid);
			if (owner && filter) {
				const QString sourceName = QString::fromUtf8(obs_source_get_name(owner));
				const QString filterName = QString::fromUtf8(obs_source_get_name(filter));
				targetCombo->addItem(
					target.label,
					QVariantList{sourceName, filterName,
						     FilterTarget::encode(target.sourceUuid, target.filterUuid)});
			}
			if (filter)
				obs_source_release(filter);
			if (owner)
				obs_source_release(owner);
		}
		if (targetCombo->count() == 0) {
			targetCombo->addItem(obs_module_text("EventEditor.NoFilters"));
			targetCombo->setEnabled(false);
		}
	} else if (evtType == TimelineEventType::HotkeyTrigger) {
		targetLabel->setText(obs_module_text("EventEditor.TargetHotkey"));
		hotkeyChoices = HotkeyCatalog::collect();
		preferredHotkeyId.clear();
		hotkeySearchEdit->clear();
		populateHotkeyPicker();
	}
}

void EventEditor::filterHotkeys(const QString &)
{
	if (static_cast<TimelineEventType>(typeCombo->currentData().toInt()) == TimelineEventType::HotkeyTrigger)
		populateHotkeyPicker();
}

void EventEditor::populateHotkeyPicker()
{
	const QString query = hotkeySearchEdit->text().trimmed();
	const QSignalBlocker blocker(targetCombo);
	targetCombo->clear();

	QString previousGroup;
	int firstChoice = -1;
	int preferredChoice = -1;
	for (const auto &choice : hotkeyChoices) {
		if (!query.isEmpty() && !choice.id.contains(query, Qt::CaseInsensitive) &&
		    !choice.label.contains(query, Qt::CaseInsensitive) &&
		    !choice.group.contains(query, Qt::CaseInsensitive))
			continue;

		if (choice.group != previousGroup) {
			targetCombo->addItem(choice.group);
			const int groupIndex = targetCombo->count() - 1;
			if (auto *model = qobject_cast<QStandardItemModel *>(targetCombo->model()))
				model->item(groupIndex)->setEnabled(false);
			previousGroup = choice.group;
		}
		targetCombo->addItem(choice.label, choice.id);
		const int row = targetCombo->count() - 1;
		targetCombo->setItemData(row, choice.selectionKey(), Qt::UserRole + 1);
		targetCombo->setItemData(row, choice.binding, Qt::UserRole + 2);
		targetCombo->setItemData(row, choice.group + " / " + choice.id, Qt::ToolTipRole);
		if (firstChoice < 0)
			firstChoice = row;
		if (choice.selectionKey() == preferredHotkeyId)
			preferredChoice = row;
	}

	const bool found = firstChoice >= 0;
	if (!found) {
		targetCombo->addItem(obs_module_text(hotkeyChoices.isEmpty() ? "EventEditor.NoHotkeys"
									     : "EventEditor.NoHotkeyMatches"));
		if (auto *model = qobject_cast<QStandardItemModel *>(targetCombo->model()))
			model->item(0)->setEnabled(false);
		targetCombo->setEnabled(false);
		return;
	}
	targetCombo->setEnabled(true);
	// Once an owner has been chosen, search only filters the list. It
	// must never implicitly rebind a saved cue to another result.
	targetCombo->setCurrentIndex(preferredChoice >= 0 ? preferredChoice
							  : (preferredHotkeyId.isEmpty() ? firstChoice : -1));
}

void EventEditor::preSelectFromEvent(const TimelineEvent &evt)
{
	typeCombo->blockSignals(true);
	const TimelineEventType category = actionCategory(evt.type);
	int idx = typeCombo->findData(static_cast<int>(category));
	if (idx < 0 &&
	    (evt.type == TimelineEventType::DownstreamKeyerScene || evt.type == TimelineEventType::AitumAction)) {
		// Preserve editing of imported/saved plugin actions even when the plugin is absent or hidden.
		typeCombo->addItem(QString::fromUtf8(obs_module_text(evt.type == TimelineEventType::AitumAction
									     ? "EventType.AitumAction"
									     : "EventType.DownstreamKeyerScene")) +
					   QString::fromUtf8(obs_module_text("EventType.UnavailableSuffix")),
				   static_cast<int>(evt.type));
		idx = typeCombo->count() - 1;
		if (auto *items = qobject_cast<QStandardItemModel *>(typeCombo->model()))
			items->item(idx)->setEnabled(false);
		typeCombo->setItemData(idx, obs_module_text("EventType.UnavailableTooltip"), Qt::ToolTipRole);
	}
	if (idx != -1)
		typeCombo->setCurrentIndex(idx);
	typeCombo->blockSignals(false);

	populateActionChoices(category, evt.type);
	populateTargets(category);

	if (evt.type == TimelineEventType::FreezeTime) {
		freezeDurationSpin->setValue(freezeDurationMs(evt) / 1000.0);
	} else if (evt.type == TimelineEventType::SetParameterValue) {
		const auto ramp = MacroParameter::decodeRamp(evt.data.toString());
		parameterPayload = ramp ? MacroParameter::encodeValue(ramp->start) : evt.data.toString();
		parameterTarget = evt.sourceName;
		updateDefinedParameterLabel();
	} else if (evt.type == TimelineEventType::DownstreamKeyerScene) {
		dskNameEdit->setText(evt.sourceName);
		dskSceneEdit->setText(evt.filterName);
		dskViewEdit->setText(evt.data.toString());
	} else if (evt.type == TimelineEventType::TriggerTimeline) {
		fileEdit->setText(evt.data.toString());
	} else if (evt.type == TimelineEventType::AitumAction) {
		const auto payload = evt.data.toString();
		int index = -1;
		for (int i = 0; i < targetCombo->count(); ++i)
			if (targetCombo->itemData(i).toList().value(1).toString() == payload) {
				index = i;
				break;
			}
		if (index < 0) {
			targetCombo->addItem(evt.sourceName + " (unavailable)", QVariantList{evt.sourceName, payload});
			index = targetCombo->count() - 1;
			targetCombo->setEnabled(true);
		}
		targetCombo->setCurrentIndex(index);
	} else if (evt.type == TimelineEventType::SourceAction) {
		const auto payload = evt.data.toString();
		int index = -1;
		for (int i = 0; i < targetCombo->count(); ++i)
			if (targetCombo->itemData(i).toList().value(1).toString() == payload) {
				index = i;
				break;
			}
		if (index < 0) {
			const auto binding = NativeSourceAction::decode(payload);
			targetCombo->addItem(evt.sourceName + " — " + (binding ? binding->label : QString()) + " " +
						     obs_module_text("EventType.UnavailableSuffix"),
					     QVariantList{evt.sourceName, payload});
			index = targetCombo->count() - 1;
			targetCombo->setEnabled(true);
		}
		targetCombo->setCurrentIndex(index);
	} else if (evt.type == TimelineEventType::DataConditionalScene) {
		int target = targetCombo->findText(evt.sourceName);
		if (target < 0 && !evt.sourceName.isEmpty()) {
			targetCombo->addItem(evt.sourceName);
			target = targetCombo->count() - 1;
		}
		targetCombo->setCurrentIndex(target);
		if (auto c = DataCondition::decode(evt.data.toString())) {
			int index = conditionSource->findData(c->uuid);
			if (index < 0) {
				conditionSource->addItem(obs_module_text("EventEditor.DataSourceUnavailable"), c->uuid);
				index = conditionSource->count() - 1;
			}
			conditionSource->setCurrentIndex(index);
			conditionOp->setCurrentIndex(conditionOp->findData(c->op));
			conditionThreshold->setValue(c->threshold);
			conditionAge->setValue(c->maxAgeMs);
		}
	} else if (evt.type == TimelineEventType::SceneSwitch) {
		targetCombo->setCurrentText(evt.sourceName);
		if (!evt.data.isNull() && !evt.data.toString().isEmpty()) {
			int tIdx = transitionCombo->findText(evt.data.toString());
			if (tIdx != -1)
				transitionCombo->setCurrentIndex(tIdx);
		}
	} else if (evt.type == TimelineEventType::HotkeyTrigger) {
		// Preserve historical name-only and unavailable explicit selections.
		const QString binding = evt.data.toString().startsWith("hotkey:") ? evt.data.toString() : QString();
		preferredHotkeyId = binding.isEmpty() ? evt.sourceName : binding;
		bool available = false;
		for (const auto &choice : hotkeyChoices) {
			if (choice.id == evt.sourceName && choice.binding == binding) {
				available = true;
				break;
			}
		}
		if (!available && !evt.sourceName.isEmpty()) {
			const QString group = QString::fromUtf8(obs_module_text(
				binding.isEmpty() ? "EventEditor.LegacyHotkeys" : "EventEditor.MissingHotkeys"));
			hotkeyChoices.prepend({evt.sourceName, evt.sourceName, group, binding});
		}
		populateHotkeyPicker();
	} else if (evt.type == TimelineEventType::SourceShow || evt.type == TimelineEventType::SourceHide) {
		const auto key = evt.data.toString();
		const bool explicitTarget = SceneItemTarget::isExplicit(key);
		int index = -1;
		if (explicitTarget) {
			for (int i = 0; i < targetCombo->count(); ++i) {
				if (targetCombo->itemData(i).toList().value(1).toString() == key) {
					index = i;
					break;
				}
			}
		}
		if (index < 0 && !evt.sourceName.isEmpty()) {
			// Preserve historical name-based targets and explicit targets outside this scene.
			const auto suffix = QString::fromUtf8(obs_module_text(
				explicitTarget ? "EventEditor.SavedSceneItem" : "EventEditor.LegacySourceTarget"));
			targetCombo->addItem(evt.sourceName + QStringLiteral(" — ") + suffix,
					     QVariantList{evt.sourceName, explicitTarget ? key : QString()});
			index = targetCombo->count() - 1;
			targetCombo->setEnabled(true);
		}
		if (index >= 0)
			targetCombo->setCurrentIndex(index);
	} else if (isMediaAction(evt.type)) {
		const auto selection = MediaTarget::decode(evt.data.toString());
		int index = -1;
		if (selection.valid && !selection.uuid.isEmpty()) {
			for (int i = 0; i < targetCombo->count(); ++i) {
				if (targetCombo->itemData(i).toList().value(1).toString() == selection.uuid) {
					index = i;
					break;
				}
			}
		}
		if (index < 0 && !evt.sourceName.isEmpty()) {
			targetCombo->addItem(evt.sourceName + QStringLiteral(" — ") +
						     QString::fromUtf8(obs_module_text("EventEditor.SavedMediaTarget")),
					     QVariantList{evt.sourceName, selection.uuid, evt.data.toString()});
			index = targetCombo->count() - 1;
			targetCombo->setEnabled(true);
		}
		if (index >= 0)
			targetCombo->setCurrentIndex(index);
		mediaSeekSpin->setValue(selection.positionMs / 1000.0);
	} else if (evt.type == TimelineEventType::FilterEnable || evt.type == TimelineEventType::FilterDisable) {
		bool found = false;
		const QString payload = evt.data.toString();
		for (int i = 0; i < targetCombo->count(); ++i) {
			const QVariantList data = targetCombo->itemData(i).toList();
			const bool matches = FilterTarget::isExplicit(payload)
						     ? data.value(2).toString() == payload
						     : data.size() >= 2 && data[0].toString() == evt.sourceName &&
							       data[1].toString() == evt.filterName;
			if (matches) {
				targetCombo->setCurrentIndex(i);
				found = true;
				break;
			}
		}
		if (!found && !evt.sourceName.isEmpty() && !evt.filterName.isEmpty()) {
			targetCombo->addItem(
				evt.sourceName + "::" + evt.filterName + " — " +
					QString::fromUtf8(obs_module_text("EventEditor.SavedFilterTarget")),
				QVariantList{evt.sourceName, evt.filterName, payload});
			targetCombo->setCurrentIndex(targetCombo->count() - 1);
			targetCombo->setEnabled(true);
		}
	} else {
		targetCombo->setCurrentText(evt.sourceName);
		if (!evt.sourceName.isEmpty() && targetCombo->currentText() != evt.sourceName) {
			targetCombo->addItem(evt.sourceName);
			targetCombo->setCurrentIndex(targetCombo->count() - 1);
		}
	}

	selectedColor = evt.color;
	colorButton->setStyleSheet(
		QString("background-color: %1; border: 1px solid palette(mid);").arg(selectedColor.name()));
	iconPathEdit->setText(evt.customIconPath);
	showLabelCheck->setChecked(evt.showLabel);
	labelEdit->setText(evt.label);
	labelEdit->setEnabled(evt.showLabel);
	durationCheck->setChecked(evt.hasDuration);
	durationSpin->setValue(evt.durationMs / 1000.0);
	timeSpin->setValue(evt.timeMs / 1000.0);
	onActionChanged(actionCombo->currentIndex());
	if (!evt.endAction.isEmpty() && supportsEndingState(evt.type)) {
		int index = endingCombo->findData(evt.endAction);
		if (index < 0) {
			endingCombo->addItem(obs_module_text("EventEditor.UnknownEndingState"), evt.endAction);
			index = endingCombo->count() - 1;
		}
		endingCombo->setCurrentIndex(index);
	}
	endingScene->setText(evt.endScene);
	updateEndingStateVisibility();
	if (evt.type == TimelineEventType::SetParameterValue) {
		updateRampControls(true);
		if (const auto ramp = MacroParameter::decodeRamp(evt.data.toString())) {
			// Preserve saved endpoints even when the live schema has changed.
			rampEnd->setRange(qMin(rampEnd->minimum(), ramp->end), qMax(rampEnd->maximum(), ramp->end));
			rampEnd->setValue(ramp->end);
			rampEasing->setCurrentIndex(rampEasing->findData(ramp->easing));
		}
	}
	selectedColor = evt.color;
	colorButton->setStyleSheet(
		QString("background-color: %1; border: 1px solid palette(mid);").arg(selectedColor.name()));
}

void EventEditor::validateAndAccept()
{
	TimelineEventType type = static_cast<TimelineEventType>(typeCombo->currentData().toInt());
	const QString sourceText = targetCombo->currentText().trimmed();

	auto warn = [this](const QString &message) {
		QMessageBox::warning(this, obs_module_text("EventEditor.InvalidEvent"), message);
	};

	if (type == TimelineEventType::AitumAction) {
		if (!AitumAction::decode(targetCombo->currentData().toList().value(1).toString())) {
			warn(obs_module_text("EventEditor.WarnSelectTarget"));
			return;
		}
	} else if (type == TimelineEventType::SourceAction) {
		if (!NativeSourceAction::decode(targetCombo->currentData().toList().value(1).toString())) {
			warn(obs_module_text("EventEditor.WarnSelectTarget"));
			return;
		}
	} else if (type == TimelineEventType::DataConditionalScene) {
		DataCondition::Condition c{conditionSource->currentData().toString(),
					   conditionOp->currentData().toString(), conditionThreshold->value(),
					   conditionAge->value()};
		if (!allowFreeze || !DataCondition::valid(c) || sourceText.isEmpty() || sourceText.startsWith("(")) {
			warn(obs_module_text("EventEditor.DataConditionInvalid"));
			return;
		}
	} else if (type == TimelineEventType::FreezeTime) {
		if (!allowFreeze || freezeDurationSpin->value() <= 0) {
			warn(obs_module_text("EventEditor.WarnDuration"));
			return;
		}
	} else if (type == TimelineEventType::SetParameterValue) {
		// Allow an existing missing binding to be preserved, but require a
		// well-formed explicit payload. The executor revalidates at playback.
		if (!MacroParameter::decodeValue(parameterPayload) ||
		    (durationCheck->isEnabled() && durationCheck->isChecked() && durationSpin->value() <= 0.0)) {
			warn(obs_module_text("EventEditor.WarnDefineParameter"));
			return;
		}
	} else if (type == TimelineEventType::DownstreamKeyerScene) {
		if (dskNameEdit->text().trimmed().isEmpty()) {
			warn(obs_module_text("EventEditor.WarnDskName"));
			return;
		}
	} else if (type == TimelineEventType::TriggerTimeline) {
		if (fileEdit->text().isEmpty()) {
			warn(obs_module_text("EventEditor.WarnSelectFile"));
			return;
		}
	} else if (type == TimelineEventType::SourceShow || type == TimelineEventType::SourceHide) {
		if (targetCombo->currentData().toList().value(0).toString().isEmpty()) {
			warn(obs_module_text("EventEditor.WarnSelectTarget"));
			return;
		}
	} else if (isMediaAction(type)) {
		if (targetCombo->currentData().toList().value(0).toString().isEmpty() ||
		    !MediaTarget::decode(targetCombo->currentData().toList().value(2).toString()).valid) {
			warn(obs_module_text("EventEditor.WarnSelectTarget"));
			return;
		}
	} else if (type == TimelineEventType::SceneSwitch) {
		if (sourceText.isEmpty() || sourceText.startsWith("(")) {
			warn(obs_module_text("EventEditor.WarnSelectTarget"));
			return;
		}
	} else if (type == TimelineEventType::FilterEnable || type == TimelineEventType::FilterDisable) {
		if (sourceText.isEmpty() || sourceText.startsWith("(")) {
			warn(obs_module_text("EventEditor.WarnFilterSource"));
			return;
		}
		QVariantList data = targetCombo->currentData().toList();
		if (data.size() < 2 || data[0].toString().isEmpty() || data[1].toString().isEmpty()) {
			warn(obs_module_text("EventEditor.WarnFilterNames"));
			return;
		}
	} else if (type == TimelineEventType::HotkeyTrigger) {
		if (targetCombo->currentData().toString().isEmpty()) {
			warn(obs_module_text("EventEditor.WarnHotkeyName"));
			return;
		}
	}

	if (durationCheck->isChecked() && supportsEndingState(selectedActionType()) &&
	    (!validEndingState(selectedActionType(), endingCombo->currentData().toString()) ||
	     (endingCombo->currentData().toString() == "select-overlay" && endingScene->text().trimmed().isEmpty()))) {
		warn(obs_module_text("EventEditor.WarnEndingState"));
		return;
	}
	if (durationCheck->isChecked() && durationSpin->value() < 0.0) {
		warn(obs_module_text("EventEditor.WarnDuration"));
		return;
	}

	accept();
}

void EventEditor::onTypeChanged(int index)
{
	Q_UNUSED(index);
	TimelineEventType category = static_cast<TimelineEventType>(typeCombo->currentData().toInt());
	populateActionChoices(category, category);
	populateTargets(category);
	onActionChanged(actionCombo->currentIndex());
}

void EventEditor::onActionChanged(int index)
{
	Q_UNUSED(index);
	const bool seek = selectedActionType() == TimelineEventType::MediaSeekTo;
	const bool freeze = selectedActionType() == TimelineEventType::FreezeTime;
	const bool conditional = selectedActionType() == TimelineEventType::DataConditionalScene ||
				 selectedActionType() == TimelineEventType::SourceAction ||
				 selectedActionType() == TimelineEventType::AitumAction;
	const bool instantaneous = seek || freeze || conditional ||
				   (selectedActionType() == TimelineEventType::SetParameterValue && !canRamp());
	durationCheck->setVisible(!freeze && !conditional);
	durationSpin->setVisible(!freeze && !conditional);
	mediaSeekWidget->setVisible(seek);
	durationCheck->setText(obs_module_text("EventEditor.TimedDuration"));
	durationCheck->setEnabled(!instantaneous);
	durationSpin->setEnabled(!instantaneous && durationCheck->isChecked());
	updateEndingStateChoices();
	updateRampControls();
	if (!gridColorMode)
		selectedColor = ThemeIcons::getDefaultColor(selectedActionType());
	colorButton->setStyleSheet(
		QString("background-color: %1; border: 1px solid palette(mid);").arg(selectedColor.name()));
}

void EventEditor::updateEndingStateChoices()
{
	const auto previous = endingCombo->currentData().toString();
	const QSignalBlocker blocker(endingCombo);
	endingCombo->clear();
	const auto type = selectedActionType();
	if (supportsEndingState(type)) {
		auto add = [this](const char *label, const QString &action) {
			endingCombo->addItem(obs_module_text(label), action);
		};
		add(type == TimelineEventType::DownstreamKeyerScene ? "EventEditor.EndDefaultOverlay"
								    : "EventEditor.EndReverse",
		    QString());
		add("EventEditor.EndKeep", "keep");
		if (type == TimelineEventType::SourceShow || type == TimelineEventType::SourceHide) {
			add("EventEditor.ActionShow", "show");
			add("EventEditor.ActionHide", "hide");
		} else if (type == TimelineEventType::FilterEnable || type == TimelineEventType::FilterDisable) {
			add("EventEditor.ActionEnable", "enable");
			add("EventEditor.ActionDisable", "disable");
		} else if (isMediaAction(type)) {
			add("EventEditor.ActionRestart", "restart");
			add("EventEditor.ActionStop", "stop");
			add("EventEditor.ActionPause", "pause");
			add("EventEditor.ActionResume", "resume");
		} else {
			add("EventEditor.ActionHide", "hide");
			add("EventEditor.EndSelectOverlay", "select-overlay");
		}
		const int index = endingCombo->findData(previous);
		endingCombo->setCurrentIndex(index >= 0 ? index : 0);
	}
	updateEndingStateVisibility();
}

void EventEditor::updateEndingStateVisibility()
{
	const bool show = allowFreeze && durationCheck->isChecked() && supportsEndingState(selectedActionType());
	endingWidget->setVisible(show);
	endingScene->setVisible(show && endingCombo->currentData().toString() == "select-overlay");
}

bool EventEditor::canRamp() const
{
	if (!allowFreeze)
		return false;
	const auto cue = MacroParameter::decodeValue(parameterPayload);
	return cue &&
	       (cue->binding.type == MacroParameterType::Float || cue->binding.type == MacroParameterType::Integer);
}

void EventEditor::updateRampPreview()
{
	if (!rampPreview)
		return;
	const auto start = MacroParameter::decodeValue(parameterPayload);
	if (!start || !canRamp()) {
		rampPreview->setPoints({});
		return;
	}
	const MacroParameter::Ramp ramp{*start, rampEnd->value(), rampEasing->currentData().toString()};
	const double a = start->value.toDouble(), b = ramp.end;
	const double low = std::min(a, b), high = std::max(a, b);
	QVector<QPointF> points;
	for (int i = 0; i <= 64; ++i) {
		const double x = i / 64.0;
		const double y = high > low ? (MacroParameter::rampValue(ramp, x) - low) / (high - low) : 0.5;
		points.append(QPointF(x, y));
	}
	rampPreview->setPoints(std::move(points));
}

void EventEditor::updateRampControls(bool resetEnd)
{
	if (!rampWidget)
		return;
	const bool parameter = selectedActionType() == TimelineEventType::SetParameterValue;
	const bool numeric = parameter && canRamp();
	rampWidget->setVisible(numeric && durationCheck->isChecked());
	if (parameter) {
		durationCheck->setEnabled(numeric);
		durationSpin->setEnabled(numeric && durationCheck->isChecked());
	}
	if (numeric && resetEnd) {
		const auto cue = MacroParameter::decodeValue(parameterPayload);
		const auto spec = MacroParameter::describe(cue->binding);
		rampEnd->setDecimals(cue->binding.type == MacroParameterType::Integer ? 0 : 12);
		const double start = cue->value.toDouble();
		rampEnd->setRange(spec ? qMin(spec->min, start) : -1e100, spec ? qMax(spec->max, start) : 1e100);
		rampEnd->setSingleStep(spec ? spec->step : 0.1);
		rampEnd->setSuffix(spec ? spec->suffix : QString());
		rampEnd->setValue(start);
	}
	updateRampPreview();
}

void EventEditor::chooseDefinedParameter()
{
	MacroButton initial;
	std::optional<QVariant> value;
	if (const auto saved = MacroParameter::decodeValue(parameterPayload)) {
		initial.binding = saved->binding;
		value = saved->value;
	}
	if (const auto chosen = editDefinedParameter(this, initial, value); chosen && value) {
		const bool same = MacroParameter::bindingIdentity(initial.binding) ==
					  MacroParameter::bindingIdentity(chosen->binding) &&
				  initial.binding.type == chosen->binding.type;
		const double previousEnd = rampEnd->value();
		parameterPayload = MacroParameter::encodeValue({chosen->binding, *value});
		parameterTarget = chosen->sourceName;
		updateDefinedParameterLabel();
		updateRampControls(true);
		if (same && canRamp())
			rampEnd->setValue(previousEnd);
		if (selectedActionType() == TimelineEventType::SetParameterValue) {
			durationCheck->setEnabled(canRamp());
			durationSpin->setEnabled(canRamp() && durationCheck->isChecked());
		}
	}
}

void EventEditor::updateDefinedParameterLabel()
{
	if (const auto saved = MacroParameter::decodeValue(parameterPayload)) {
		parameterSummary->setText(parameterTarget + "\n" + MacroParameter::displayValue(*saved));
		if (!MacroParameter::describe(saved->binding))
			parameterSummary->setText(parameterSummary->text() + "\n" +
						  obs_module_text("EventEditor.ParameterUnavailable"));
	} else {
		parameterSummary->setText(obs_module_text("EventEditor.WarnDefineParameter"));
	}
}

void EventEditor::configureGridColor(const QColor &color, bool automatic)
{
	gridColorMode = true;
	gridColorAutomatic = automatic;
	gridDefault = color;
	if (automatic)
		selectedColor = color;
	colorButton->setStyleSheet(
		QString("background-color: %1; border: 1px solid palette(mid);").arg(selectedColor.name()));
}

void EventEditor::pickColor()
{
	QColor newColor = QColorDialog::getColor(selectedColor, this, "Select Event Color");
	if (newColor.isValid()) {
		selectedColor = newColor;
		gridColorAutomatic = false;
		colorButton->setStyleSheet(
			QString("background-color: %1; border: 1px solid palette(mid);").arg(selectedColor.name()));
	}
}

void EventEditor::getUpdatedEvent(TimelineEvent &evt) const
{
	if (!isNewMode) {
		// Preserve sub-millisecond BPM positions if the user did not edit
		// the millisecond-resolution time field.
		evt.timeMs = timeSpin->value() == initialDisplayedTimeSeconds ? eventTimeMs
									      : timeSpin->value() * 1000.0;
	}

	if ((evt.type == TimelineEventType::SourceShow || evt.type == TimelineEventType::SourceHide) &&
	    SceneItemTarget::isExplicit(evt.data.toString()))
		evt.data = QVariant();
	if (isMediaAction(evt.type) || evt.type == TimelineEventType::FilterEnable ||
	    evt.type == TimelineEventType::FilterDisable || evt.type == TimelineEventType::FreezeTime ||
	    evt.type == TimelineEventType::SetParameterValue || evt.type == TimelineEventType::HotkeyTrigger)
		evt.data = QVariant();
	evt.type = selectedActionType();

	if (evt.type == TimelineEventType::SourceAction || evt.type == TimelineEventType::AitumAction) {
		const auto target = targetCombo->currentData().toList();
		evt.sourceName = target.value(0).toString();
		evt.filterName.clear();
		evt.data = target.value(1);
	} else if (evt.type == TimelineEventType::DataConditionalScene) {
		evt.sourceName = targetCombo->currentText();
		evt.filterName.clear();
		evt.data = DataCondition::encode({conditionSource->currentData().toString(),
						  conditionOp->currentData().toString(), conditionThreshold->value(),
						  conditionAge->value()});
	} else if (evt.type == TimelineEventType::FreezeTime) {
		evt.sourceName.clear();
		evt.filterName.clear();
		evt.data = freezeDurationSpin->value() * 1000.0;
	} else if (evt.type == TimelineEventType::SetParameterValue) {
		evt.sourceName = parameterTarget;
		evt.filterName.clear();
		evt.data = parameterPayload;
	} else if (evt.type == TimelineEventType::DownstreamKeyerScene) {
		evt.sourceName = dskNameEdit->text().trimmed();
		evt.filterName = dskSceneEdit->text().trimmed(); // Blank hides overlay
		evt.data = dskViewEdit->text().trimmed();        // Blank targets main canvas
	} else if (evt.type == TimelineEventType::TriggerTimeline) {
		evt.data = fileEdit->text();
		evt.sourceName = QFileInfo(fileEdit->text()).fileName();
	} else if (evt.type == TimelineEventType::SceneSwitch) {
		evt.sourceName = targetCombo->currentText();
		if (transitionCombo->currentIndex() > 0) {
			evt.data = transitionCombo->currentText();
		} else {
			evt.data = QVariant();
		}
	} else if (evt.type == TimelineEventType::HotkeyTrigger) {
		evt.sourceName = targetCombo->currentData().toString();
		evt.data = targetCombo->currentData(Qt::UserRole + 2);
		evt.filterName.clear();
	} else if (evt.type == TimelineEventType::SourceShow || evt.type == TimelineEventType::SourceHide) {
		const auto target = targetCombo->currentData().toList();
		evt.sourceName = target.value(0).toString();
		evt.data = target.value(1);
	} else if (isMediaAction(evt.type)) {
		const auto target = targetCombo->currentData().toList();
		evt.sourceName = target.value(0).toString();
		evt.filterName.clear();
		const auto oldData = target.value(2).toString();
		if (!MediaTarget::decode(oldData).valid) {
			evt.data = oldData;
		} else if (!target.value(1).toString().isEmpty() || evt.type == TimelineEventType::MediaSeekTo) {
			evt.data = MediaTarget::encode(target.value(1).toString(),
						       evt.type == TimelineEventType::MediaSeekTo
							       ? qRound64(mediaSeekSpin->value() * 1000.0)
							       : 0);
		} else {
			evt.data = QVariant();
		}
	} else if (evt.type == TimelineEventType::FilterEnable || evt.type == TimelineEventType::FilterDisable) {
		QVariantList data = targetCombo->currentData().toList();
		if (data.size() >= 2) {
			evt.sourceName = data[0].toString();
			evt.filterName = data[1].toString();
			evt.data = data.value(2);
		} else {
			QStringList parts = targetCombo->currentText().split("::");
			if (parts.size() >= 2) {
				evt.sourceName = parts[0];
				evt.filterName = parts[1];
			} else {
				evt.sourceName = targetCombo->currentText();
			}
		}
	} else {
		evt.sourceName = targetCombo->currentText();
	}

	evt.color = selectedColor;
	evt.customIconPath = iconPathEdit->text();
	evt.showLabel = showLabelCheck->isChecked();
	evt.label = labelEdit->text().trimmed();
	evt.hasDuration = evt.type != TimelineEventType::MediaSeekTo &&
			  (evt.type != TimelineEventType::SetParameterValue || canRamp()) &&
			  evt.type != TimelineEventType::FreezeTime &&
			  evt.type != TimelineEventType::DataConditionalScene &&
			  evt.type != TimelineEventType::SourceAction && evt.type != TimelineEventType::AitumAction &&
			  durationCheck->isChecked();
	evt.durationMs = (evt.type == TimelineEventType::FreezeTime ||
			  evt.type == TimelineEventType::DataConditionalScene ||
			  evt.type == TimelineEventType::SourceAction || evt.type == TimelineEventType::AitumAction)
				 ? 0.0
				 : durationSpin->value() * 1000.0;
	if (evt.type == TimelineEventType::SetParameterValue && evt.hasDuration) {
		if (const auto start = MacroParameter::decodeValue(parameterPayload)) {
			const double end = rampEnd->value();
			evt.data = MacroParameter::encodeRamp({*start, end, rampEasing->currentData().toString()});
		}
	}
	evt.endAction = evt.hasDuration && supportsEndingState(evt.type) ? endingCombo->currentData().toString()
									 : QString();
	evt.endScene = evt.endAction == "select-overlay" ? endingScene->text().trimmed() : QString();
}
