#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/platform.h>
#include <QApplication>
#include <QMainWindow>
#include <QPushButton>
#include <QTimer>
#include <QFile>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <cstdint>
#include <cstring>
#include "import-legacy-timeline.h"
OBS_DECLARE_MODULE()
static obs_source_t *provider = nullptr;
static constexpr const char *uuid = "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa";
using Snapshot = size_t (*)(const char *, char *, size_t, uint64_t *, uint64_t *);
static Snapshot snapshot = nullptr;
static uint64_t initial = 0;
static void check(const char *label, bool pass)
{
	blog(pass ? LOG_INFO : LOG_ERROR, "SOURCECUE %s=%d", label, pass);
}
static uint64_t sequence()
{
	uint64_t seq = 0;
	if (snapshot)
		snapshot(uuid, nullptr, 0, &seq, nullptr);
	return seq;
}
static void probe()
{
	QFile port(QString::fromUtf8(qgetenv("SOURCECUE_ROOT")) + "/port");
	port.open(QIODevice::ReadOnly);
	const QString url = "http://127.0.0.1:" + QString::fromUtf8(port.readAll());
	QJsonObject request{{"url", url},
			    {"url_or_file", "url"},
			    {"method", "GET"},
			    {"body", ""},
			    {"inputs", QJsonArray{}},
			    {"headers", QJsonObject{}},
			    {"output_type", "JSON"},
			    {"output_json_pointer", "/value"},
			    {"output_xpath", ""},
			    {"output_xquery", ""},
			    {"output_regex", ""},
			    {"output_regex_flags", ""},
			    {"output_regex_group", "0"},
			    {"fail_on_http_error", true}};
	auto *s = obs_data_create();
	obs_data_set_string(s, "request_data", QJsonDocument(request).toJson(QJsonDocument::Compact).constData());
	obs_data_set_string(s, "output_mapping_data", "[]");
	obs_data_set_bool(s, "share_parsed_data", true);
	obs_data_set_bool(s, "allow_refresh_action", true);
	obs_data_set_bool(s, "run_while_not_visible", true);
	obs_data_set_int(s, "update_timer", 60000);
	auto *entry = obs_data_create();
	obs_data_set_string(entry, "id", "url_source");
	obs_data_set_string(entry, "name", "Action provider");
	obs_data_set_string(entry, "uuid", uuid);
	obs_data_set_obj(entry, "settings", s);
	provider = obs_load_source(entry);
	obs_data_release(entry);
	obs_data_release(s);
	check("provider_uuid", provider && !strcmp(obs_source_get_uuid(provider), uuid));
	auto *module = obs_get_module("obs-urlsource");
	if (module)
		snapshot = reinterpret_cast<Snapshot>(os_dlsym(obs_get_module_lib(module), "urlsource_snapshot_v1"));
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	if (!importLegacyTimeline(main)) {
		check("legacy_import_unavailable", false);
		main->close();
		return;
	}
	auto *play = main->findChild<QPushButton *>("timeline-play-btn");
	check("play_button", play != nullptr);
	QTimer::singleShot(1200, qApp, [play] {
		initial = sequence();
		check("initial_snapshot", initial > 0);
		if (provider)
			obs_source_set_name(provider, "Renamed action provider");
		if (play)
			play->click();
	});
	QTimer::singleShot(2600, qApp, [] { check("scheduled_refresh", initial > 0 && sequence() == initial + 1); });
	QTimer::singleShot(4200, qApp, [] {
		check("changed_descriptor_refused", initial > 0 && sequence() == initial + 1);
		if (provider)
			obs_source_remove(provider);
	});
	QTimer::singleShot(5600, qApp, [] {
		check("removed_refused", sequence() == 0);
		if (provider)
			obs_source_release(provider);
		static_cast<QMainWindow *>(obs_frontend_get_main_window())->close();
	});
}
static void frontend(enum obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1800, qApp, probe);
}
bool obs_module_load(void)
{
	obs_frontend_add_event_callback(frontend, nullptr);
	return true;
}
void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(frontend, nullptr);
}
