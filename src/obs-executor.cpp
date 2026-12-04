#include "macro-parameter.h"
#include "obs-executor.h"
#include "data-condition.h"
#include "source-action.h"
#include "aitum-action.h"
#include "headless-timeline.h"
#include "scene-item-target.h"
#include "media-target.h"
#include "filter-target.h"
#include "hotkey-catalog.h"
#include <obs-module.h>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <obs-frontend-api.h>
#if OBS_TIMELINE_HAS_WEBSOCKET
#include <obs-websocket-api.h>
#endif

ObsExecutor::ObsExecutor(QObject *parent) : QObject(parent)
{
	restoreTimer = new QTimer(this);
	restoreTimer->setSingleShot(true);
	connect(restoreTimer, &QTimer::timeout, this, &ObsExecutor::restoreOriginalTransition);
	blog(LOG_INFO, "[Timeline] ├─ Executor created");
}

ObsExecutor::~ObsExecutor()
{
	cancelAll();
	blog(LOG_INFO, "[Timeline] Executor destroyed");
}

void ObsExecutor::cancelRestoreTimer()
{
	if (restoreTimer)
		restoreTimer->stop();
	if (currentTemporaryTransition) {
		obs_source_release(currentTemporaryTransition);
		currentTemporaryTransition = nullptr;
	}
	if (originalTransition) {
		obs_source_release(originalTransition);
		originalTransition = nullptr;
	}
}

void ObsExecutor::restoreOriginalTransition()
{
	if (originalTransition) {
		obs_frontend_set_current_transition(originalTransition);
		obs_source_release(originalTransition);
	} else {
		obs_frontend_set_current_transition(nullptr);
	}
	originalTransition = nullptr;
	if (currentTemporaryTransition) {
		obs_source_release(currentTemporaryTransition);
		currentTemporaryTransition = nullptr;
	}
}

void ObsExecutor::setObsWebSocketVendor(void *vendor)
{
	this->obsWebSocketVendor = vendor;
	for (auto *timeline : activeTimelines)
		timeline->setObsWebSocketVendor(vendor);
}

void ObsExecutor::cancelAll()
{
	// Children may have captured this executor's temporary transition as
	// their original. Stop children first, then restore this executor's
	// original transition last (innermost -> outermost).
	blog(LOG_INFO, "[Timeline] cancelAll() called - stopping %d active nested timelines",
	     static_cast<int>(activeTimelines.size()));
	for (HeadlessTimeline *t : activeTimelines) {
		t->stop();
		t->deleteLater();
	}
	activeTimelines.clear();

	// Do not change OBS's current transition when this executor has no
	// active override.
	if (restoreTimer && restoreTimer->isActive()) {
		restoreTimer->stop();
		restoreOriginalTransition();
	} else {
		cancelRestoreTimer();
	}
}

void ObsExecutor::executeEventStart(const TimelineEvent &evt)
{
	if (evt.muted)
		return;
	if (evt.type == TimelineEventType::AitumAction) {
		const auto binding = AitumAction::decode(evt.data.toString());
		if (!binding || !AitumAction::dispatch(*binding)) {
			blog(LOG_WARNING, "[Timeline] Aitum action unavailable or rejected");
			return;
		}
	} else if (evt.type == TimelineEventType::SourceAction) {
		const auto binding = NativeSourceAction::decode(evt.data.toString());
		if (!binding || !NativeSourceAction::dispatch(*binding)) {
			blog(LOG_INFO, "[Timeline] Native source action unavailable or refused");
			return;
		}
	} else if (evt.type == TimelineEventType::DataConditionalScene) {
		const auto condition = DataCondition::decode(evt.data.toString());
		if (!condition || !DataCondition::evaluate(*condition)) {
			blog(LOG_INFO, "[Timeline] Conditional scene cue skipped (condition false or unavailable)");
			return;
		}
		auto *target = obs_get_source_by_name(evt.sourceName.toUtf8().constData());
		const bool scene = target && !obs_source_removed(target) && obs_source_is_scene(target);
		if (target)
			obs_source_release(target);
		if (!scene)
			return;
		TimelineEvent action = evt;
		action.type = TimelineEventType::SceneSwitch;
		action.data = QVariant();
		action.hasDuration = false;
		performAction(action, true);
	} else
		performAction(evt, true);

	emitCueTelemetry(evt, "started");
}

void ObsExecutor::executeEventEnd(const TimelineEvent &evt)
{
	if (evt.muted)
		return;
	if (evt.type == TimelineEventType::DataConditionalScene || evt.type == TimelineEventType::SourceAction ||
	    evt.type == TimelineEventType::AitumAction)
		return;
	performAction(evt, false);
	emitCueTelemetry(evt, "ended");
}

void ObsExecutor::emitCueTelemetry(const TimelineEvent &evt, const char *phase)
{
#if OBS_TIMELINE_HAS_WEBSOCKET
	if (!obsWebSocketVendor)
		return;
	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "event", phase);
	obs_data_set_int(data, "type", static_cast<int>(evt.type));
	obs_data_set_string(data, "sourceName", evt.sourceName.toUtf8().constData());
	obs_data_set_double(data, "timeMs", evt.timeMs);
	obs_data_set_string(data, "eventId", evt.id.toUtf8().constData());
	obs_data_set_string(data, "label", evt.label.toUtf8().constData());
	obs_data_set_double(data, "durationMs", evt.hasDuration ? evt.durationMs : 0.0);
	obs_data_set_bool(data, "isNested", !timelineAncestry.isEmpty());
	obs_websocket_vendor_emit_event(obsWebSocketVendor, "TimelineEvent", data);
	obs_data_release(data);
#else
	(void)evt;
	(void)phase;
#endif
}

void ObsExecutor::executeParameterProgress(const TimelineEvent &evt, double progress)
{
	if (evt.muted || evt.type != TimelineEventType::SetParameterValue || !evt.hasDuration ||
	    !std::isfinite(progress) || !std::isfinite(evt.durationMs) || evt.durationMs <= 0)
		return;
	if (const auto ramp = MacroParameter::decodeRamp(evt.data.toString()))
		MacroParameter::write(ramp->start.binding, MacroParameter::rampValue(*ramp, progress),
				      progress > 0.0 && progress < 1.0);
}

void ObsExecutor::performAction(const TimelineEvent &evt, bool isStartAction)
{
	// Explicit ending state is a normal action on the original binding.
	// Never reinterpret a malformed explicit state as the legacy inverse.
	if (!isStartAction && !evt.endAction.isEmpty()) {
		if (!evt.hasDuration || !validEndingState(evt.type, evt.endAction) || evt.endAction == "keep")
			return;
		TimelineEvent end = evt;
		const auto &action = evt.endAction;
		end.hasDuration = false;
		end.endAction.clear();
		if (evt.type == TimelineEventType::DownstreamKeyerScene) {
			if (action == "select-overlay" && evt.endScene.trimmed().isEmpty())
				return;
			end.filterName = action == "hide" ? QString() : evt.endScene;
		} else if (action == "show")
			end.type = TimelineEventType::SourceShow;
		else if (action == "hide")
			end.type = TimelineEventType::SourceHide;
		else if (action == "enable")
			end.type = TimelineEventType::FilterEnable;
		else if (action == "disable")
			end.type = TimelineEventType::FilterDisable;
		else if (action == "restart")
			end.type = TimelineEventType::MediaStart;
		else if (action == "stop")
			end.type = TimelineEventType::MediaStop;
		else if (action == "pause")
			end.type = TimelineEventType::MediaPause;
		else if (action == "resume")
			end.type = TimelineEventType::MediaResume;
		performAction(end, true);
		return;
	}

	switch (evt.type) {
	case TimelineEventType::AitumAction:
	case TimelineEventType::SourceAction:
		// Dispatched once by executeEventStart.
		break;
	case TimelineEventType::FreezeTime:
		// Scheduler-owned clock control; no OBS source operation.
		break;
	case TimelineEventType::SetParameterValue: {
		if (isStartAction) {
			if (MacroParameter::decodeRamp(evt.data.toString())) {
				executeParameterProgress(evt, 0.0);
				break;
			}
			const auto cue = MacroParameter::decodeValue(evt.data.toString());
			if (!cue || !(cue->binding.type == MacroParameterType::Text
					      ? MacroParameter::writeText(cue->binding, cue->value.toString())
					      : MacroParameter::write(cue->binding, cue->value.toDouble())))
				blog(LOG_WARNING, "[Timeline] Set parameter value: invalid or unavailable binding");
		}
		break;
	}
	case TimelineEventType::SourceShow:
	case TimelineEventType::SourceHide: {
		bool visible = evt.type == TimelineEventType::SourceShow;
		if (evt.hasDuration && !isStartAction)
			visible = !visible;
		handleSourceVisibility(evt, visible);
		break;
	}
	case TimelineEventType::MediaStart:
	case TimelineEventType::MediaStop:
	case TimelineEventType::MediaPause:
	case TimelineEventType::MediaResume:
	case TimelineEventType::MediaSeekTo:
		if (isStartAction || (evt.hasDuration && evt.type != TimelineEventType::MediaSeekTo))
			handleMediaAction(evt, isStartAction);
		break;
	case TimelineEventType::FilterEnable:
	case TimelineEventType::FilterDisable: {
		bool enable = evt.type == TimelineEventType::FilterEnable;
		if (evt.hasDuration && !isStartAction)
			enable = !enable;
		handleFilterEnable(evt, enable);
		break;
	}
	case TimelineEventType::SceneSwitch:
		// Only switch on start action (no inverse for scene switch)
		if (isStartAction)
			handleSceneSwitch(evt);
		break;
	case TimelineEventType::DownstreamKeyerScene: {
		if (isStartAction) {
			handleDownstreamKeyerScene(evt);
		} else if (evt.hasDuration && !evt.filterName.isEmpty()) {
			// Timed overlays clear their DSK channel when the event ends.
			TimelineEvent clear = evt;
			clear.filterName.clear();
			handleDownstreamKeyerScene(clear);
		}
		break;
	}
	case TimelineEventType::HotkeyTrigger:
		// Only trigger on start action
		if (isStartAction)
			handleHotkey(evt);
		break;
	case TimelineEventType::TriggerTimeline:
		// Only trigger on start action
		if (isStartAction)
			handleTriggerTimeline(evt);
		break;
	default:
		blog(LOG_WARNING, "[Timeline] └─ Unhandled event type: %d", static_cast<int>(evt.type));
		break;
	}
}

// Helper to find transition by name
static obs_source_t *find_transition(const char *name)
{
	if (!name || !*name)
		return nullptr;

	struct obs_frontend_source_list transitions = {};
	obs_frontend_get_transitions(&transitions);
	obs_source_t *found = nullptr;

	for (size_t i = 0; i < transitions.sources.num; i++) {
		obs_source_t *source = transitions.sources.array[i];
		const char *t_name = obs_source_get_name(source);
		if (t_name && strcmp(t_name, name) == 0) {
			// obs_frontend_source_list_free() releases all sources in the list,
			// so we must addref the one we want to keep after returning.
			found = source;
			obs_source_get_ref(found);
			break;
		}
	}
	obs_frontend_source_list_free(&transitions);
	return found;
}

// Read-only validation. Unknown/external targets are deliberately not
// declared healthy or broken based on a speculative vendor request.
bool ObsExecutor::hasMissingTarget(const TimelineEvent &evt)
{
	auto available = [](obs_source_t *source) {
		const bool valid = source && !obs_source_removed(source);
		if (source)
			obs_source_release(source);
		return valid;
	};
	const QString payload = evt.data.toString();
	switch (evt.type) {
	case TimelineEventType::AitumAction:
		return !AitumAction::decode(payload) || !PluginIntegrations::instance().actionAvailable(evt.type);
	case TimelineEventType::SourceAction: {
		const auto binding = NativeSourceAction::decode(payload);
		return !binding || !NativeSourceAction::available(*binding);
	}
	case TimelineEventType::SceneSwitch:
	case TimelineEventType::DataConditionalScene: {
		auto *source = obs_get_source_by_name(evt.sourceName.toUtf8().constData());
		const bool valid = source && !obs_source_removed(source) && obs_source_is_scene(source);
		if (source)
			obs_source_release(source);
		return !valid;
	}
	case TimelineEventType::FilterEnable:
	case TimelineEventType::FilterDisable: {
		if (FilterTarget::isExplicit(payload))
			return !available(FilterTarget::resolve(payload));
		auto *source = obs_get_source_by_name(evt.sourceName.toUtf8().constData());
		auto *filter = source && !obs_source_removed(source)
				       ? obs_source_get_filter_by_name(source, evt.filterName.toUtf8().constData())
				       : nullptr;
		if (source)
			obs_source_release(source);
		return !available(filter);
	}
	case TimelineEventType::SourceShow:
	case TimelineEventType::SourceHide: {
		if (SceneItemTarget::isExplicit(payload))
			return !SceneItemTarget::exists(payload);
		if (evt.sourceName.isEmpty())
			return true;
		const auto name = evt.sourceName.toUtf8();
		auto exists = [&](obs_source_t *source) {
			auto *scene = source ? obs_scene_from_source(source) : nullptr;
			return scene && obs_scene_find_source(scene, name.constData());
		};
		auto *current = obs_frontend_get_current_scene();
		bool found = exists(current);
		if (current)
			obs_source_release(current);
		if (found)
			return false;
		obs_frontend_source_list scenes = {};
		obs_frontend_get_scenes(&scenes);
		for (size_t i = 0; i < scenes.sources.num && !found; ++i)
			found = exists(scenes.sources.array[i]);
		obs_frontend_source_list_free(&scenes);
		return !found;
	}
	case TimelineEventType::MediaStart:
	case TimelineEventType::MediaStop:
	case TimelineEventType::MediaPause:
	case TimelineEventType::MediaResume:
	case TimelineEventType::MediaSeekTo:
		return (evt.type == TimelineEventType::MediaSeekTo && !MediaTarget::isExplicit(payload)) ||
		       !available(MediaTarget::resolve(evt.sourceName, MediaTarget::decode(payload)));
	case TimelineEventType::SetParameterValue:
		if (const auto step = MacroParameter::decodeValue(payload))
			return !MacroParameter::describe(step->binding);
		if (const auto ramp = MacroParameter::decodeRamp(payload))
			return !MacroParameter::describe(ramp->start.binding);
		return true;
	case TimelineEventType::HotkeyTrigger:
		return HotkeyCatalog::resolve(evt.sourceName, payload.startsWith("hotkey:") ? payload : QString()) ==
		       OBS_INVALID_HOTKEY_ID;
	default:
		return false;
	}
}

void ObsExecutor::handleSceneSwitch(const TimelineEvent &evt)
{
	if (evt.sourceName.isEmpty())
		return;

	obs_source_t *scene = obs_get_source_by_name(evt.sourceName.toUtf8().constData());
	if (scene) {
		QString transitionName = evt.data.toString();
		obs_source_t *transition = nullptr;

		if (!transitionName.isEmpty()) {
			transition = find_transition(transitionName.toUtf8().constData());
			if (!transition) {
				blog(LOG_WARNING, "[Timeline] ┌─ Transition not found");
				blog(LOG_WARNING, "[Timeline] └─ Name : %s", transitionName.toUtf8().constData());
			}
		}

		if (obs_frontend_preview_program_mode_active())
			obs_frontend_set_current_preview_scene(scene);

		if (transition) {
			if (!originalTransition)
				originalTransition = obs_frontend_get_current_transition();
			if (currentTemporaryTransition)
				obs_source_release(currentTemporaryTransition);
			currentTemporaryTransition = transition;

			obs_frontend_set_current_transition(transition);

			const int durationMs = obs_frontend_get_transition_duration();
			const int restoreDelayMs = durationMs > 0 ? durationMs : 300;
			restoreTimer->start(restoreDelayMs);
		}

		obs_frontend_set_current_scene(scene);
		obs_source_release(scene);
		blog(LOG_INFO, "[Timeline] Scene switch → '%s' [%s]", evt.sourceName.toUtf8().constData(),
		     transitionName.isEmpty() ? "default" : transitionName.toUtf8().constData());
	} else {
		blog(LOG_WARNING, "[Timeline] ┌─ Scene not found");
		blog(LOG_WARNING, "[Timeline] └─ Name : %s", evt.sourceName.toUtf8().constData());
	}
}

void ObsExecutor::handleMediaAction(const TimelineEvent &evt, bool start)
{
	const auto selection = MediaTarget::decode(evt.data.toString());
	if (evt.type == TimelineEventType::MediaSeekTo && !MediaTarget::isExplicit(evt.data.toString()))
		return; // Never interpret absent seek data as zero.
	auto *source = MediaTarget::resolve(evt.sourceName, selection);
	if (!source) {
		blog(LOG_WARNING, "[Timeline] Media target missing or invalid: %s",
		     evt.sourceName.toUtf8().constData());
		return;
	}
	switch (evt.type) {
	case TimelineEventType::MediaStart:
	case TimelineEventType::MediaStop:
		if ((evt.type == TimelineEventType::MediaStart) == start)
			obs_source_media_restart(source);
		else
			obs_source_media_stop(source);
		break;
	case TimelineEventType::MediaPause:
	case TimelineEventType::MediaResume:
		obs_source_media_play_pause(source, (evt.type == TimelineEventType::MediaPause) == start);
		break;
	case TimelineEventType::MediaSeekTo: {
		const auto duration = obs_source_media_get_duration(source);
		const auto position = duration > 0 ? qMin<qint64>(selection.positionMs, duration)
						   : selection.positionMs;
		obs_source_media_set_time(source, position);
		break;
	}
	default:
		break;
	}
	obs_source_release(source);
}

void ObsExecutor::handleSourceVisibility(const TimelineEvent &evt, bool visible)
{
	const auto target = evt.data.toString();
	if (SceneItemTarget::isExplicit(target)) {
		if (!SceneItemTarget::setVisible(target, visible))
			blog(LOG_WARNING,
			     "[Timeline] Explicit scene item is missing or invalid; no fallback performed");
		return;
	}
	if (evt.sourceName.isEmpty())
		return;

	// Helper lambda to try setting visibility in a given scene source
	auto trySetVisibility = [&](obs_source_t *sceneSrc) -> bool {
		obs_scene_t *sc = obs_scene_from_source(sceneSrc);
		if (!sc)
			return false;
		obs_sceneitem_t *item = obs_scene_find_source(sc, evt.sourceName.toUtf8().constData());
		if (!item)
			return false;
		obs_sceneitem_set_visible(item, visible);
		blog(LOG_INFO, "[Timeline] Source '%s' → %s", evt.sourceName.toUtf8().constData(),
		     visible ? "visible" : "hidden");
		return true;
	};

	// Try current scene first
	obs_source_t *currentSceneSrc = obs_frontend_get_current_scene();
	if (currentSceneSrc) {
		bool found = trySetVisibility(currentSceneSrc);
		obs_source_release(currentSceneSrc);
		if (found)
			return;
	}

	// Fallback: search all scenes (can be expensive on large collections)
	struct obs_frontend_source_list list = {};
	obs_frontend_get_scenes(&list);
	bool foundAny = false;
	for (size_t i = 0; i < list.sources.num; i++) {
		if (trySetVisibility(list.sources.array[i])) {
			foundAny = true;
			break;
		}
	}
	obs_frontend_source_list_free(&list);

	if (!foundAny) {
		blog(LOG_WARNING, "[Timeline] ┌─ Source not found");
		blog(LOG_WARNING, "[Timeline] └─ Name : %s", evt.sourceName.toUtf8().constData());
	}
}

void ObsExecutor::handleFilterEnable(const TimelineEvent &evt, bool enable)
{
	// An explicit UUID binding must never fall back to a name, even if
	// the old name is now used by a different filter.
	if (FilterTarget::isExplicit(evt.data.toString())) {
		auto *filter = FilterTarget::resolve(evt.data.toString());
		if (!filter) {
			blog(LOG_WARNING, "[Timeline] Exact filter target unavailable");
			return;
		}
		obs_source_set_enabled(filter, enable);
		obs_source_release(filter);
		return;
	}

	if (evt.sourceName.isEmpty() || evt.filterName.isEmpty()) {
		blog(LOG_WARNING, "[Timeline] ┌─ Filter event incomplete");
		blog(LOG_WARNING, "[Timeline] └─ Missing source or filter name");
		return;
	}

	QString sourceName = evt.sourceName;
	QString filterName = evt.filterName;

	obs_source_t *source = obs_get_source_by_name(sourceName.toUtf8().constData());
	if (source) {
		obs_source_t *filter = obs_source_get_filter_by_name(source, filterName.toUtf8().constData());
		if (filter) {
			obs_source_set_enabled(filter, enable);
			blog(LOG_INFO, "[Timeline] Filter '%s' on '%s' → %s", filterName.toUtf8().constData(),
			     sourceName.toUtf8().constData(), enable ? "enabled" : "disabled");
			obs_source_release(filter);
		} else {
			blog(LOG_WARNING, "[Timeline] ┌─ Filter not found on source");
			blog(LOG_WARNING, "[Timeline] ├─ Source : %s", sourceName.toUtf8().constData());
			blog(LOG_WARNING, "[Timeline] └─ Filter : %s", filterName.toUtf8().constData());
		}
		obs_source_release(source);
	} else {
		blog(LOG_WARNING, "[Timeline] ┌─ Source not found for filter operation");
		blog(LOG_WARNING, "[Timeline] └─ Name : %s", sourceName.toUtf8().constData());
	}
}

void ObsExecutor::handleDownstreamKeyerScene(const TimelineEvent &evt)
{
	const QString keyerName = evt.sourceName.trimmed();
	if (keyerName.isEmpty()) {
		blog(LOG_WARNING, "[Timeline] Downstream Keyer action skipped: keyer name is empty");
		return;
	}

#if OBS_TIMELINE_HAS_WEBSOCKET
	obs_data_t *vendorData = obs_data_create();
	obs_data_set_string(vendorData, "view_name", evt.data.toString().trimmed().toUtf8().constData());
	obs_data_set_string(vendorData, "dsk_name", keyerName.toUtf8().constData());
	// An empty scene is the downstream-keyer API's way to clear/hide the overlay.
	obs_data_set_string(vendorData, "scene", evt.filterName.trimmed().toUtf8().constData());

	obs_data_t *requestData = obs_data_create();
	obs_data_set_string(requestData, "vendorName", "downstream-keyer");
	obs_data_set_string(requestData, "requestType", "dsk_select_scene");
	obs_data_set_obj(requestData, "requestData", vendorData);
	obs_data_release(vendorData);

	// This uses obs-websocket's in-process request API, not a TCP socket or stored credentials.
	auto *response = obs_websocket_call_request("CallVendorRequest", requestData);
	obs_data_release(requestData);
	if (!response) {
		blog(LOG_WARNING, "[Timeline] Downstream Keyer request unavailable (obs-websocket API not loaded)");
		return;
	}

	bool accepted = false;
	QString error;
	if (response->status_code != 100) {
		error = response->comment ? QString::fromUtf8(response->comment)
					  : QStringLiteral("vendor request unavailable");
	} else if (response->response_data) {
		const QJsonDocument document = QJsonDocument::fromJson(response->response_data);
		const QJsonObject payload = document.object().value("responseData").toObject();
		accepted = payload.value("success").toBool(false);
		error = payload.value("error").toString();
		if (!accepted && error.isEmpty())
			error = QStringLiteral("Downstream Keyer rejected the target keyer or scene");
	} else {
		error = QStringLiteral("Downstream Keyer returned no response");
	}
	obs_websocket_request_response_free(response);

	if (!accepted) {
		blog(LOG_WARNING, "[Timeline] Downstream Keyer '%s' failed: %s", keyerName.toUtf8().constData(),
		     error.toUtf8().constData());
		return;
	}
	blog(LOG_INFO, "[Timeline] Downstream Keyer '%s' scene -> '%s'", keyerName.toUtf8().constData(),
	     evt.filterName.isEmpty() ? "(hidden)" : evt.filterName.toUtf8().constData());
#else
	blog(LOG_WARNING, "[Timeline] Downstream Keyer action requires obs-websocket API support at build time");
#endif
}

void ObsExecutor::handleHotkey(const TimelineEvent &evt)
{
	if (evt.sourceName.isEmpty())
		return;

	const QString data = evt.data.toString();
	const auto id = HotkeyCatalog::resolve(evt.sourceName, data.startsWith("hotkey:") ? data : QString());
	if (id == OBS_INVALID_HOTKEY_ID) {
		blog(LOG_WARNING, "[Timeline] Hotkey unavailable or ambiguous: '%s'",
		     evt.sourceName.toUtf8().constData());
		return;
	}
	// Resolve before dispatch; callbacks may modify the hotkey registry.
	obs_hotkey_trigger_routed_callback(id, true);
	obs_hotkey_trigger_routed_callback(id, false);
	blog(LOG_INFO, "[Timeline] Hotkey → '%s' (triggered)", evt.sourceName.toUtf8().constData());
}

void ObsExecutor::handleTriggerTimeline(const TimelineEvent &evt)
{
	QString filePath = evt.data.toString();
	if (filePath.isEmpty()) {
		// Fallback: Check if sourceName was used for filename (legacy/alternative)
		filePath = evt.sourceName;
	}

	if (filePath.isEmpty()) {
		blog(LOG_WARNING, "[Timeline] ┌─ TriggerTimeline failed");
		blog(LOG_WARNING, "[Timeline] └─ No file path specified");
		return;
	}

	// A child inherits its ancestors so A -> B -> A is rejected even though
	// each nested timeline owns a separate ObsExecutor.
	const QString canonicalPath = QFileInfo(filePath).canonicalFilePath();
	if (canonicalPath.isEmpty()) {
		blog(LOG_WARNING, "[Timeline] Nested timeline file not found: %s", filePath.toUtf8().constData());
		return;
	}
	if (timelineAncestry.contains(canonicalPath)) {
		blog(LOG_WARNING, "[Timeline] Recursive timeline trigger prevented: %s",
		     canonicalPath.toUtf8().constData());
		return;
	}
	for (auto *t : activeTimelines) {
		if (QFileInfo(t->getFilePath()).canonicalFilePath() == canonicalPath) {
			blog(LOG_WARNING, "[Timeline] ┌─ Recursive timeline trigger prevented");
			blog(LOG_WARNING, "[Timeline] └─ Path : %s", canonicalPath.toUtf8().constData());
			return;
		}
	}

	// Bound the entire active execution tree, not each branch individually.
	// A chain is depth-limited; branching cannot multiply the instance budget.
	constexpr int maxDepth = 8;
	constexpr int maxInstances = 16;
	auto *root = this;
	while (auto *parentTimeline = qobject_cast<HeadlessTimeline *>(root->parent())) {
		auto *parentExecutor = qobject_cast<ObsExecutor *>(parentTimeline->parent());
		if (!parentExecutor)
			break;
		root = parentExecutor;
	}
	if (timelineAncestry.size() >= maxDepth || root->findChildren<HeadlessTimeline *>().size() >= maxInstances) {
		blog(LOG_WARNING, "[Timeline] Nested timeline limit reached: %s", canonicalPath.toUtf8().constData());
		return;
	}

	// Create headless timeline
	HeadlessTimeline *timeline = new HeadlessTimeline(this);
	QStringList childAncestry = timelineAncestry;
	childAncestry.append(canonicalPath);
	timeline->setAncestorPaths(childAncestry);
	timeline->setObsWebSocketVendor(obsWebSocketVendor);
	timeline->setFilePath(filePath);
	if (timeline->loadFromFile(filePath)) {
		activeTimelines.push_back(timeline);

		// Cleanup when done — use QPointer to guard against race with cancelAll()
		QPointer<HeadlessTimeline> safeTimeline = timeline;
		connect(timeline, &HeadlessTimeline::finished, this, [this, safeTimeline]() {
			if (!safeTimeline)
				return;
			auto it = std::find(activeTimelines.begin(), activeTimelines.end(), safeTimeline.data());
			if (it != activeTimelines.end()) {
				activeTimelines.erase(it);
				safeTimeline->deleteLater();
			}
			blog(LOG_INFO, "[Timeline] Nested timeline finished");
		});

		timeline->start();
		blog(LOG_INFO, "[Timeline] Nested timeline → '%s'", filePath.toUtf8().constData());
	} else {
		timeline->deleteLater(); // Consistent with cancelAll() ownership model
		blog(LOG_WARNING, "[Timeline] ┌─ Failed to load nested timeline");
		blog(LOG_WARNING, "[Timeline] └─ Path : %s", filePath.toUtf8().constData());
	}
}
