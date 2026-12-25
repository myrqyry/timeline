#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/bmem.h>
#include <QMainWindow>
#include <QDir>
#include <QDockWidget>
#include <QAction>
#include <QPointer>
#include <QTimer>
#include <QCoreApplication>
#include <QThread>
#include <QJsonDocument>
#include <cstring>
#include "native-action-api.h"
#include "chat-triggers.h"
#include "crowd-conductor.h"
#include "production-morph.h"
#include "browser-link.h"
#include <mutex>
#include <memory>
#include "rhythm-triggers.h"
#include "timeline-dock.h"
#include "macro-strip-dock.h"
#include "plugin-integrations.h"
#if OBS_TIMELINE_HAS_WEBSOCKET
#include <obs-websocket-api.h>
#endif

static QPointer<TimelineDock> g_timelineDock;
static std::unique_ptr<mqr::RhythmTriggers> rhythmTriggers;
static std::unique_ptr<ChatTriggers> chatTriggers;
static std::unique_ptr<CrowdConductor> crowdConductor;
static std::unique_ptr<ProductionMorph> productionMorph;
static std::unique_ptr<BrowserLink> browserLink;
static QPointer<MacroStripDock> g_macroStripDock;
static obs_frontend_event_cb g_macroStripEventCb = nullptr;
static QPointer<QTimer> g_transportTimer;
static std::mutex g_transportMutex;
static mqr_musical_transport_v1 g_transport{};
static synapse_music_intent_v1 g_musicIntent{};

// These lifecycle flags are accessed only on the OBS GUI thread.
static bool g_nativeActionsFrontendLoaded = false;
static bool g_nativeActionsReady = false;
static bool g_nativeActionActive = false;
static bool g_frontendExited = false;

MODULE_EXPORT bool timeline_native_action_v1(const char *request, size_t requestSize, char *response,
					     size_t responseCapacity)
{
	if (!QCoreApplication::instance() || QThread::currentThread() != QCoreApplication::instance()->thread() ||
	    !g_nativeActionsReady || g_nativeActionActive || !request || !response || requestSize == 0 ||
	    requestSize > 4096 || responseCapacity < 4096)
		return false;
	// A synchronous OBS mutation can fire callbacks. Do not allow a nested
	// consumer to reenter this API before the current action finishes.
	struct Guard {
		Guard() { g_nativeActionActive = true; }
		~Guard() { g_nativeActionActive = false; }
	} guard;
	const auto doc = QJsonDocument::fromJson(QByteArray(request, int(requestSize)));
	QJsonObject result;
	if (!doc.isObject()) {
		result = {{"ok", false}, {"error", "invalid-json"}};
	} else {
		char *raw = obs_frontend_get_current_scene_collection();
		const QString collection = raw ? QString::fromUtf8(raw) : QString();
		bfree(raw);
		result = NativeActionApi::dispatch(doc.object(), collection, productionMorph.get());
	}
	const auto bytes = QJsonDocument(result).toJson(QJsonDocument::Compact);
	if (size_t(bytes.size()) >= responseCapacity)
		return false;
	std::memcpy(response, bytes.constData(), size_t(bytes.size()) + 1);
	return true;
}

static void publishTransport()
{
	const auto snapshot = g_timelineDock ? g_timelineDock->musicalTransportSnapshot() : mqr_musical_transport_v1{};
	const auto intent = g_timelineDock ? g_timelineDock->musicIntentSnapshot(snapshot) : synapse_music_intent_v1{};
	std::lock_guard<std::mutex> lock(g_transportMutex);
	g_transport = snapshot;
	g_musicIntent = intent;
}

MODULE_EXPORT bool timeline_musical_transport_v1(mqr_musical_transport_v1 *out, uint32_t size)
{
	if (!out || size != sizeof(*out))
		return false;
	std::unique_lock<std::mutex> lock(g_transportMutex, std::try_to_lock);
	if (!lock || !g_transport.timestamp_ns)
		return false;
	*out = g_transport;
	return true;
}

MODULE_EXPORT bool timeline_music_intent_v1(synapse_music_intent_v1 *out, uint32_t size)
{
	if (!out || size != sizeof(*out))
		return false;
	std::unique_lock<std::mutex> lock(g_transportMutex, std::try_to_lock);
	if (!lock || !g_musicIntent.timestamp_ns)
		return false;
	*out = g_musicIntent;
	return true;
}

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("timeline", "en-US")

static void macroStripSaveCallback(obs_data_t *save_data, bool saving, void *private_data)
{
	(void)private_data;
	if (!g_macroStripDock)
		return;
	if (saving) {
		const QByteArray json = g_macroStripDock->toJsonText().toUtf8();
		obs_data_set_string(save_data, "timeline_macro_strip_json", json.constData());
	} else {
		const char *json = obs_data_get_string(save_data, "timeline_macro_strip_json");
		if (!json || !*json)
			return;
		g_macroStripDock->restoreFromObsJson(QByteArray(json));
	}
}

static void macroStripFrontendEvent(enum obs_frontend_event event, void *private_data)
{
	(void)private_data;
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		g_nativeActionsFrontendLoaded = true;
		g_nativeActionsReady = true;
		if (browserLink)
			browserLink->setReady(true);
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		g_nativeActionsReady = g_nativeActionsFrontendLoaded;
		if (browserLink)
			browserLink->setReady(g_nativeActionsReady);
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		if (browserLink)
			browserLink->setReady(false);
		g_nativeActionsReady = false;
		if (g_timelineDock)
			g_timelineDock->clearMusicIntent();
		{
			std::lock_guard<std::mutex> lock(g_transportMutex);
			g_musicIntent = {};
		}
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		if (browserLink)
			browserLink->setReady(false);
		g_frontendExited = true;
		if (g_transportTimer)
			g_transportTimer->stop();
		{
			std::lock_guard<std::mutex> lock(g_transportMutex);
			g_transport = {};
			g_musicIntent = {};
		}
		g_nativeActionsFrontendLoaded = false;
		g_nativeActionsReady = false;
		break;
	default:
		break;
	}
	if (g_macroStripDock)
		g_macroStripDock->onFrontendEvent(event);
	// Keep callback owners alive until OBS finishes dispatching EXIT.
}

bool obs_module_load(void)
{
	g_frontendExited = false;
	blog(LOG_INFO, "[Timeline] ╔══════════════════════════════════════╗");
	blog(LOG_INFO, "[Timeline] ║  Timeline for OBS                    ║");
	blog(LOG_INFO, "[Timeline] ╚══════════════════════════════════════╝");

	// Preferences belong to Timeline's writable module config, not timeline JSON.
	char *integrationsPath = obs_module_config_path("integrations.ini");
	PluginIntegrations::instance().setStoragePath(integrationsPath ? QString::fromUtf8(integrationsPath)
								       : QString());
	bfree(integrationsPath);
	PluginIntegrations::instance().refreshLoadedModules();
	g_timelineDock = new TimelineDock();
	obs_frontend_add_dock_by_id("timeline_dock", "Timeline", g_timelineDock);
	rhythmTriggers = std::make_unique<mqr::RhythmTriggers>(
		"timeline_rhythm_triggers_v1", "Timeline Rhythm Triggers",
		[] {
			return QList<QPair<QString, QString>>{{"start", "Start from beginning"},
							      {"stop", "Stop and rewind"}};
		},
		[](const QString &action) { return g_timelineDock && g_timelineDock->runRhythmTrigger(action); });
	chatTriggers = std::make_unique<ChatTriggers>(
		[](const QJsonObject &request) {
			const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact);
			char result[4096]{};
			return timeline_native_action_v1(bytes.constData(), size_t(bytes.size()), result,
							 sizeof result) &&
			       QJsonDocument::fromJson(result).object()["ok"].toBool();
		},
		[] { return productionMorph.get(); });
	// Heartbeat includes stopped/paused states; consumers expire a stalled UI.
	g_transportTimer = new QTimer(g_timelineDock);
	g_transportTimer->setTimerType(Qt::PreciseTimer);
	g_transportTimer->setInterval(16);
	QObject::connect(g_transportTimer, &QTimer::timeout, g_timelineDock, publishTransport);
	publishTransport();
	g_transportTimer->start();

	// Store editable macro state in OBS's per-plugin config directory, never
	// in installed plugin data (read-only on some platforms).
	char *macroPath = obs_module_config_path("macro_buttons.json");
	const QString macroStoragePath = macroPath ? QString::fromUtf8(macroPath) : QString();
	bfree(macroPath);
	if (macroStoragePath.isEmpty())
		blog(LOG_WARNING, "[MacroStrip] OBS config path unavailable; falling back to legacy path");
	const QString legacyMacroPath =
		QDir::homePath() + "/.config/obs-studio/plugins/timeline/data/macro_buttons.json";
	g_macroStripDock = new MacroStripDock(nullptr, macroStoragePath, legacyMacroPath);
	obs_frontend_add_dock_by_id("timeline_macro_strip", "Macro Strip", g_macroStripDock);
	if (g_timelineDock) {
		g_macroStripDock->setObsExecutor(g_timelineDock->obsExecutor());
		QObject::connect(g_macroStripDock, &MacroStripDock::parameterCommitted, g_timelineDock,
				 &TimelineDock::recordParameterChange);
	}

	// Restore registered dock IDs before OBS restores its main-window layout.
	g_macroStripDock->loadNow();
	crowdConductor = std::make_unique<CrowdConductor>(g_macroStripDock);
	productionMorph = std::make_unique<ProductionMorph>(g_macroStripDock, [] {
		return (crowdConductor && crowdConductor->armed()) ||
		       (g_timelineDock && g_timelineDock->morphBlocked());
	});
	browserLink = std::make_unique<BrowserLink>(
		[](synapse_music_intent_v1 &value) { return timeline_music_intent_v1(&value, sizeof(value)); });
	obs_frontend_add_save_callback(macroStripSaveCallback, nullptr);
	g_macroStripEventCb = macroStripFrontendEvent;
	obs_frontend_add_event_callback(g_macroStripEventCb, nullptr);

	blog(LOG_INFO, "[Timeline] Runtime status:");
	blog(LOG_INFO, "[Timeline]  ├─ Timeline Dock    : registered");
	blog(LOG_INFO, "[Timeline]  ├─ Macro Strip Dock : registered");
	blog(LOG_INFO, "[Timeline]  └─ Status           : loaded");

	return true;
}

void obs_module_unload(void)
{
	browserLink.reset();
	productionMorph.reset();
	crowdConductor.reset();
	chatTriggers.reset();
	g_nativeActionsFrontendLoaded = false;
	g_nativeActionsReady = false;
	rhythmTriggers.reset();
	if (g_transportTimer) {
		g_transportTimer->stop();
		delete g_transportTimer.data();
	}
	{
		std::lock_guard<std::mutex> lock(g_transportMutex);
		g_transport = {};
		g_musicIntent = {};
	}
	if (g_macroStripEventCb) {
		if (!g_frontendExited)
			obs_frontend_remove_event_callback(g_macroStripEventCb, nullptr);
		g_macroStripEventCb = nullptr;
	}
	if (!g_frontendExited)
		obs_frontend_remove_save_callback(macroStripSaveCallback, nullptr);

	if (g_macroStripDock) {
		g_macroStripDock->saveNow();
		g_macroStripDock->closeIndividualDocks();
		obs_frontend_remove_dock("timeline_macro_strip");
		g_macroStripDock->deleteLater();
	}
	g_macroStripDock = nullptr;

	if (g_timelineDock) {
		obs_frontend_remove_dock("timeline_dock");
		g_timelineDock->deleteLater();
	}
	g_timelineDock = nullptr;

	blog(LOG_INFO, "[Timeline] └─ Unloaded");
}

void obs_module_post_load(void)
{
	PluginIntegrations::instance().refreshLoadedModules();
#if OBS_TIMELINE_HAS_WEBSOCKET
	if (!g_timelineDock)
		return;

	obs_websocket_vendor vendor = obs_websocket_register_vendor("timeline");
	if (vendor) {
		blog(LOG_INFO, "[Timeline] ├─ WebSocket vendor : registered");
		g_timelineDock->setObsWebSocketVendor(vendor);
	} else {
		blog(LOG_WARNING, "[Timeline] └─ WebSocket vendor : registration failed");
	}
#else
	blog(LOG_INFO, "[Timeline] └─ WebSocket vendor : disabled at build time");
#endif

	if (g_macroStripDock) {
		g_macroStripDock->loadNow();
		g_macroStripDock->activateAutoSave();
	}
}
