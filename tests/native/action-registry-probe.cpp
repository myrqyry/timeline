#include <obs-module.h>
#include <obs-frontend-api.h>
#include <obs-audio-controls.h>
#include <util/platform.h>
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QTimer>
#include <thread>

OBS_DECLARE_MODULE()
using Call = bool (*)(const char *, size_t, char *, size_t);
static void check(const char *label, bool pass)
{
	blog(pass ? LOG_INFO : LOG_ERROR, "ACTIONREG %s=%d", label, pass);
}
static void probe()
{
	auto *module = obs_get_module("timeline");
	auto call = module ? reinterpret_cast<Call>(os_dlsym(obs_get_module_lib(module), "timeline_native_action_v1"))
			   : nullptr;
	check("export", call != nullptr);
	if (!call) {
		static_cast<QMainWindow *>(obs_frontend_get_main_window())->close();
		return;
	}
	char *collectionRaw = obs_frontend_get_current_scene_collection();
	const QString collection = QString::fromUtf8(collectionRaw);
	bfree(collectionRaw);
	auto invoke = [&](QJsonObject obj) {
		obj["collection"] = collection;
		const auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
		char buffer[4096]{};
		if (!call(bytes.constData(), size_t(bytes.size()), buffer, sizeof buffer))
			return QJsonObject{};
		return QJsonDocument::fromJson(buffer).object();
	};
	auto ok = [&](QJsonObject obj) {
		return invoke(obj)["ok"].toBool();
	};
	const auto actions = invoke({{"action", "describe"}})["actions"].toArray();
	check("catalog", actions.contains("scene-item.visibility.set") && actions.contains("transform.set"));
	auto *scene = obs_scene_create("Registry test");
	auto *source = obs_source_create("color_source_v3", "Registry source", nullptr, nullptr);
	auto *item = scene && source ? obs_scene_add(scene, source) : nullptr;
	auto *other = scene && source ? obs_scene_add(scene, source) : nullptr;
	check("fixtures", item && other);
	QCoreApplication::processEvents();
	const auto sceneKey =
		scene ? QString("scene:v1:") + QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene)))
		      : QString();
	check("scene_catalog", actions.contains("scene.switch"));
	check("scene_switch", ok({{"action", "scene.switch"}, {"target", sceneKey}}));
	auto *current = obs_frontend_get_current_scene();
	check("scene_current", scene && current == obs_scene_get_source(scene));
	if (current)
		obs_source_release(current);
	check("scene_name_refused", !ok({{"action", "scene.switch"}, {"target", "Registry test"}}));
	obs_frontend_set_preview_program_mode(true);
	QCoreApplication::processEvents();
	check("scene_studio_refused",
	      obs_frontend_preview_program_mode_active() &&
		      invoke({{"action", "scene.switch"}, {"target", sceneKey}})["error"] == "studio-mode");
	obs_frontend_set_preview_program_mode(false);
	QCoreApplication::processEvents();

	if (item && other) {
		const QString target = QString("scene-item:v1:%1:%2:%3")
					       .arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
					       .arg(obs_sceneitem_get_id(item))
					       .arg(QString::fromUtf8(obs_source_get_uuid(source)));
		const QJsonObject hide{{"action", "scene-item.visibility.set"}, {"target", target}, {"value", false}};
		const auto bytes = QJsonDocument(QJsonObject{{"action", "scene-item.visibility.set"},
							     {"collection", collection},
							     {"target", target},
							     {"value", false}})
					   .toJson(QJsonDocument::Compact);
		char shortBuffer[32]{};
		check("small_buffer_no_mutation",
		      !call(bytes.constData(), bytes.size(), shortBuffer, sizeof shortBuffer) &&
			      obs_sceneitem_visible(item));
		bool foreignAccepted = true;
		std::thread foreign([&] {
			char result[4096]{};
			foreignAccepted = call(bytes.constData(), bytes.size(), result, sizeof result);
		});
		foreign.join();
		check("foreign_thread_no_mutation", !foreignAccepted && obs_sceneitem_visible(item));
		auto wrong = hide;
		wrong["collection"] = "not-current";
		const auto wrongBytes = QJsonDocument(wrong).toJson(QJsonDocument::Compact);
		char result[4096]{};
		check("wrong_collection", call(wrongBytes.constData(), wrongBytes.size(), result, sizeof result) &&
						  !QJsonDocument::fromJson(result).object()["ok"].toBool() &&
						  obs_sceneitem_visible(item));
		check("visibility_set", ok(hide) && !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		check("visibility_read",
		      invoke({{"action", "scene-item.visibility.get"}, {"target", target}})["value"] == false);
		check("bad_value",
		      !ok({{"action", "scene-item.visibility.set"}, {"target", target}, {"value", "true"}}) &&
			      !obs_sceneitem_visible(item));
		check("rotation_set",
		      ok({{"action", "transform.set"}, {"target", target}, {"key", "rotation"}, {"value", 90}}));
		obs_transform_info first{}, second{};
		obs_sceneitem_get_info2(item, &first);
		obs_sceneitem_get_info2(other, &second);
		check("rotation_actual", first.rot == 90 && second.rot == 0);
		check("rotation_read",
		      invoke({{"action", "transform.get"}, {"target", target}, {"key", "rotation"}})["value"] == 90);
		check("rotation_range",
		      !ok({{"action", "transform.set"}, {"target", target}, {"key", "rotation"}, {"value", 99999}}));
		obs_sceneitem_remove(item);
		check("removed_target", !ok(hide) && obs_sceneitem_visible(other));
	}
	// An attached filter can be private; only the exact public parent may resolve it.
	auto *secondParent = obs_source_create("color_source_v3", "Registry second source", nullptr, nullptr);
	auto *filter = obs_source_create_private("color_filter_v2", "Registry filter", nullptr);
	check("filter_fixtures", source && secondParent && filter);
	if (source && secondParent && filter) {
		obs_source_filter_add(source, filter);
		const auto filterId = QString::fromUtf8(obs_source_get_uuid(filter));
		const auto target =
			QString("filter:v1:%1:%2").arg(QString::fromUtf8(obs_source_get_uuid(source)), filterId);
		const auto secondTarget =
			QString("filter:v1:%1:%2").arg(QString::fromUtf8(obs_source_get_uuid(secondParent)), filterId);
		check("filter_catalog",
		      actions.contains("filter.enabled.get") && actions.contains("filter.enabled.set"));
		check("filter_set", ok({{"action", "filter.enabled.set"}, {"target", target}, {"value", false}}) &&
					    !obs_source_enabled(filter));
		check("filter_read", invoke({{"action", "filter.enabled.get"}, {"target", target}})["value"] == false);
		const QJsonObject contrast{{"action", "property.set"},
					   {"target", target},
					   {"key", "contrast"},
					   {"type", "float"},
					   {"value", 0.25}};
		check("filter_property_write", ok(contrast));
		auto *filterSettings = obs_source_get_settings(filter);
		check("filter_property_actual", qAbs(obs_data_get_double(filterSettings, "contrast") - 0.25) < 0.0001);
		obs_data_release(filterSettings);
		obs_source_filter_remove(source, filter);
		obs_source_filter_add(secondParent, filter);
		auto stale = contrast;
		stale["value"] = 0.5;
		check("filter_property_stale", !ok(stale));
		filterSettings = obs_source_get_settings(filter);
		check("filter_property_unchanged",
		      qAbs(obs_data_get_double(filterSettings, "contrast") - 0.25) < 0.0001);
		obs_data_release(filterSettings);

		check("filter_reparent_refused",
		      !ok({{"action", "filter.enabled.set"}, {"target", target}, {"value", true}}) &&
			      !obs_source_enabled(filter));
		check("filter_new_parent",
		      ok({{"action", "filter.enabled.set"}, {"target", secondTarget}, {"value", true}}) &&
			      obs_source_enabled(filter));
		obs_source_filter_remove(secondParent, filter);
	}
	// Native OBS properties, not a substitute configuration store.
	check("property_catalog", actions.contains("property.describe") && actions.contains("property.get") &&
					  actions.contains("property.set") && actions.contains("mixer.get") &&
					  actions.contains("mixer.set"));
	if (source) {
		const auto target = QString("source:v1:%1").arg(QString::fromUtf8(obs_source_get_uuid(source)));
		auto request = QJsonObject{{"action", "property.describe"},
					   {"target", target},
					   {"key", "width"},
					   {"type", "int"}};
		const auto page = invoke({{"action", "property.list"}, {"target", target}});
		bool foundWidth = false;
		for (const auto &entry : page["properties"].toArray()) {
			const auto property = entry.toObject();
			if (property["key"] == "width" && property["type"] == "int")
				foundWidth = true;
		}
		check("property_list", page["ok"].toBool() && foundWidth);
		check("property_list_bad_offset",
		      !ok({{"action", "property.list"}, {"target", target}, {"offset", -1}}));
		const auto schema = invoke(request);
		check("width_schema",
		      schema["ok"].toBool() && schema["type"] == "int" && schema["max"].toDouble() >= 640);
		request["action"] = "property.set";
		request["value"] = 640;
		const auto wrote = invoke(request);
		auto *settings = obs_source_get_settings(source);
		check("width_write", wrote["ok"].toBool() && obs_data_get_int(settings, "width") == 640);
		obs_data_release(settings);
		request["action"] = "property.get";
		check("width_read", invoke(request)["value"] == 640);
		request["action"] = "property.set";
		request["value"] = 640.5;
		check("fractional_int_refused", !ok(request));
		request["value"] = 99999999;
		check("width_range_refused", !ok(request));
		request["value"] = 128;
		request["type"] = "float";
		check("width_wrong_type_refused", !ok(request));
		settings = obs_source_get_settings(source);
		check("width_unchanged", obs_data_get_int(settings, "width") == 640);
		obs_data_release(settings);
	}
	auto *media = obs_source_create("ffmpeg_source", "Registry media", nullptr, nullptr);
	check("media_fixture", media && (obs_source_get_output_flags(media) & OBS_SOURCE_AUDIO));
	check("media_control_catalog", actions.contains("media.control"));
	if (media) {
		const auto key = QString("media:v1:") + QString::fromUtf8(obs_source_get_uuid(media));
		check("media_control_invalid_op",
		      !ok({{"action", "media.control"}, {"target", key}, {"operation", "invalid"}}));
		check("media_control_unknown_duration", invoke({{"action", "media.control"},
								{"target", key},
								{"operation", "seek"},
								{"positionMs", 1000}})["error"] == "seek-unavailable");
		check("media_control_fractional_seek",
		      !ok({{"action", "media.control"}, {"target", key}, {"operation", "seek"}, {"positionMs", 1.5}}));
		check("media_control_name_refused",
		      !ok({{"action", "media.control"}, {"target", "Registry media"}, {"operation", "stop"}}));
		check("media_control_submitted",
		      invoke({{"action", "media.control"}, {"target", key}, {"operation", "stop"}})["value"] ==
			      "submitted");
	}

	if (media) {
		const auto target = QString("source:v1:%1").arg(QString::fromUtf8(obs_source_get_uuid(media)));
		check("mute_set", ok({{"action", "mixer.set"}, {"target", target}, {"key", "mute"}, {"value", true}}) &&
					  obs_source_muted(media));
		check("mute_read",
		      invoke({{"action", "mixer.get"}, {"target", target}, {"key", "mute"}})["value"] == true);
		check("mute_invalid",
		      !ok({{"action", "mixer.set"}, {"target", target}, {"key", "mute"}, {"value", 1}}) &&
			      obs_source_muted(media));
		check("volume_set",
		      ok({{"action", "mixer.set"}, {"target", target}, {"key", "volume"}, {"value", 70}}));
		auto *fader = obs_fader_create(OBS_FADER_LOG);
		obs_fader_set_deflection(fader, 0.7f);
		check("volume_actual", qAbs(obs_source_get_volume(media) - obs_fader_get_mul(fader)) < 0.0001);
		obs_fader_destroy(fader);
		check("volume_read",
		      qAbs(invoke({{"action", "mixer.get"}, {"target", target}, {"key", "volume"}})["value"].toDouble() -
			   70) < 0.01);
		obs_source_remove(media);
		check("media_control_removed",
		      !ok({{"action", "media.control"},
			   {"target", QString("media:v1:") + QString::fromUtf8(obs_source_get_uuid(media))},
			   {"operation", "restart"}}));
		check("removed_source_refused",
		      !ok({{"action", "mixer.set"}, {"target", target}, {"key", "mute"}, {"value", false}}));
		obs_source_release(media);
	}
	auto *textSource = obs_source_create("text_ft2_source_v2", "Registry text", nullptr, nullptr);
	check("text_fixture", textSource != nullptr);
	if (textSource) {
		const auto target = QString("source:v1:%1").arg(QString::fromUtf8(obs_source_get_uuid(textSource)));
		auto request = QJsonObject{{"action", "property.set"},
					   {"target", target},
					   {"key", "text"},
					   {"type", "text"},
					   {"value", "Native automation"}};
		check("text_write", ok(request));
		auto *settings = obs_source_get_settings(textSource);
		check("text_actual", QString::fromUtf8(obs_data_get_string(settings, "text")) == "Native automation");
		obs_data_release(settings);
		request["action"] = "property.get";
		check("text_read", invoke(request)["value"] == "Native automation");
		request["action"] = "property.set";
		request["value"] = QString(513, 'x');
		check("text_bound", !ok(request));
		obs_source_release(textSource);
	}
	if (filter)
		obs_source_release(filter);
	if (secondParent)
		obs_source_release(secondParent);
	if (scene)
		obs_scene_release(scene);
	if (source)
		obs_source_release(source);
	static_cast<QMainWindow *>(obs_frontend_get_main_window())->close();
}
static bool frontendExited = false;
static void frontend(enum obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_EXIT)
		frontendExited = true;
	if (e == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1800, qApp, probe);
}
bool obs_module_load(void)
{
	obs_frontend_add_event_callback(frontend, nullptr);
	return true;
}
void obs_module_post_load(void)
{
	auto *module = obs_get_module("timeline");
	auto call = module ? reinterpret_cast<Call>(os_dlsym(obs_get_module_lib(module), "timeline_native_action_v1"))
			   : nullptr;
	const QByteArray request = R"({"action":"describe"})";
	char response[4096]{};
	check("pre_frontend_refused", call && !call(request.constData(), request.size(), response, sizeof response));
}
void obs_module_unload(void)
{
	if (!frontendExited)
		obs_frontend_remove_event_callback(frontend, nullptr);
}
