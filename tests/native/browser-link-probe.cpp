#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QDial>
#include <QTest>
#include <QTimer>
#include <cmath>
#include <thread>
#include "../../src/shared-synapse/audience_envelope_v1.hpp"
#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QComboBox>
#include <QSpinBox>
#include <QPushButton>
#include <QDateTime>
#include <QTcpSocket>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QListWidget>
#include <QFile>
#include <QUrl>
#include <QUrlQuery>
#include <obs.hpp>
#include "../../src/browser-signal-v1.h"

OBS_DECLARE_MODULE()

namespace {
int failures = 0;
void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "BROWSERLINK %s=%d", name, ok);
	if (!ok)
		++failures;
}
obs_source_t *createColor(const char *name, const char *uuid)
{
	auto *entry = obs_data_create();
	obs_data_set_string(entry, "id", "color_source_v3");
	obs_data_set_string(entry, "name", name);
	obs_data_set_string(entry, "uuid", uuid);
	auto *source = obs_load_source(entry);
	obs_data_release(entry);
	return source;
}
void emitChat(const QString &id, const QString &user, const QString &origin = "live", const QString &room = "room",
	      bool emote = true)
{
	const QJsonObject actor{{"platform", "twitch"}, {"id", user}, {"username", user}};
	QJsonObject event{
		{"type", "message"},
		{"platform", "twitch"},
		{"channelName", room},
		{"id", id},
		{"origin", origin},
		{"timestamp", QDateTime::currentMSecsSinceEpoch()},
		{"user", actor},
		{"message",
		 QJsonObject{{"id", id},
			     {"platform", "twitch"},
			     {"channelName", room},
			     {"user", actor},
			     {"fragments", QJsonArray{QJsonObject{
						   {"type", emote ? "emote" : "text"},
						   {"emote", QJsonObject{{"id", "test"}, {"provider", "twitch"}}}}}}}}};
	const auto bytes = QJsonDocument(event).toJson(QJsonDocument::Compact);
	calldata_t data;
	calldata_init(&data);
	calldata_set_int(&data, "sequence", 1);
	calldata_set_string(&data, "type", "message");
	calldata_set_string(&data, "platform", "twitch");
	calldata_set_string(&data, "channel", qPrintable(room));
	calldata_set_string(&data, "json", bytes.constData());
	signal_handler_signal(obs_get_signal_handler(), "chatterino7_chat_event_v1", &data);
	calldata_free(&data);
}
bool arm(QAction *menu)
{
	if (!menu)
		return false;
	bool accepted = false;
	QTimer::singleShot(0, qApp, [&] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!dialog)
			return;
		auto *channel = dialog->findChild<QLineEdit *>("crowd-channel");
		auto *target = dialog->findChild<QComboBox *>("crowd-target");
		auto *full = dialog->findChild<QSpinBox *>("crowd-full");
		auto *low = dialog->findChild<QSpinBox *>("crowd-low");
		auto *high = dialog->findChild<QSpinBox *>("crowd-high");
		auto *buttons = dialog->findChild<QDialogButtonBox *>();
		if (channel && target && target->count() == 1 && full && low && high && buttons) {
			channel->setText("room");
			full->setValue(2);
			low->setValue(10);
			high->setValue(60);
			accepted = buttons->button(QDialogButtonBox::Ok)->isEnabled();
		}
		if (accepted)
			dialog->accept();
		else
			dialog->reject();
	});
	menu->trigger();
	return accepted && menu->text().contains("(armed)");
}

bool link(QAction *menu)
{
	if (!menu || !menu->isEnabled())
		return false;
	bool saved = false;
	QTimer::singleShot(0, qApp, [&] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *list = dialog ? dialog->findChild<QListWidget *>("synapseBrowserSources") : nullptr;
		auto *buttons = dialog ? dialog->findChild<QDialogButtonBox *>() : nullptr;
		if (list && buttons) {
			int checked = 0;
			for (int i = 0; i < list->count(); ++i) {
				auto *item = list->item(i);
				const bool target = item->text() == "Overlay native" ||
						    item->text() == "Hitumote native";
				item->setCheckState(target ? Qt::Checked : Qt::Unchecked);
				checked += target;
			}
			if (checked == 2) {
				saved = true;
				buttons->button(QDialogButtonBox::Save)->click();
				return;
			}
		}
		if (dialog)
			dialog->reject();
	});
	menu->trigger();
	return saved;
}
bool receipt(const QByteArray &value)
{
	QFile file(qEnvironmentVariable("SYNAPSE_PROBE_RECEIPT"));
	return file.open(QIODevice::ReadOnly) && file.readAll().contains(value);
}
bool latestReceipt(const QByteArray &name, const QByteArray &value)
{
	QFile file(qEnvironmentVariable("SYNAPSE_PROBE_RECEIPT"));
	if (!file.open(QIODevice::ReadOnly))
		return false;
	QByteArray last;
	for (const auto &row : file.readAll().split('\n'))
		if (row.startsWith(name + ":"))
			last = row;
	return last == value;
}
bool waitReceipt(const QByteArray &value)
{
	for (int i = 0; i < 100; ++i) {
		if (receipt(value))
			return true;
		QTest::qWait(100);
	}
	return false;
}
obs_source_t *browser(const char *name, const QString &url)
{
	OBSDataAutoRelease data(obs_data_create());
	obs_data_set_string(data, "url", url.toUtf8().constData());
	obs_data_set_int(data, "width", 640);
	obs_data_set_int(data, "height", 360);
	obs_data_set_bool(data, "shutdown", false);
	obs_data_set_bool(data, "is_local_file", false);
	return obs_source_create("browser_source", name, data, nullptr);
}
void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *menu = main->findChild<QAction *>("timeline-synapse-browser-link");
	auto *crowd = main->findChild<QAction *>("timeline-crowd-conductor");
	auto *a = createColor("Crowd primary", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
	auto *b = createColor("Crowd follower", "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");
	auto *overlay = browser("Overlay native", qEnvironmentVariable("SYNAPSE_OVERLAY_URL"));
	auto *hitumote = browser("Hitumote native", qEnvironmentVariable("SYNAPSE_HITUMOTE_URL"));
	auto *decoy = browser("Decoy", qEnvironmentVariable("SYNAPSE_DECOY_URL"));
	auto *scene = obs_scene_create("Synapse browser qualification");
	for (auto *source : {a, b, overlay, hitumote, decoy})
		if (source) {
			obs_scene_add(scene, source);
			if (source == overlay || source == hitumote || source == decoy)
				obs_source_inc_showing(source);
		}
	obs_frontend_set_current_scene(obs_scene_get_source(scene));
	check("native_sources", overlay && hitumote && decoy && a && b && menu && crowd);
	if (overlay && hitumote && decoy && a && b && menu && crowd) {
		check("default_no_link",
		      !synapse::browserSignalLinked(overlay) && !synapse::browserSignalLinked(hitumote));
		check("real_menu_selection", link(menu));
		check("selected_only", synapse::browserSignalLinked(overlay) &&
					       synapse::browserSignalLinked(hitumote) &&
					       !synapse::browserSignalLinked(decoy));
		check("overlay_linked", waitReceipt("overlay:linked:0"));
		check("hitumote_linked", waitReceipt("hitumote:linked:0"));
		check("decoy_no_link", !receipt("decoy:linked:"));
		QDockWidget *dock = nullptr;
		for (auto *candidate : main->findChildren<QDockWidget *>())
			if (candidate->windowTitle() == "Macro Strip")
				dock = candidate;
		if (dock) {
			dock->show();
			dock->raise();
		}
		auto *dial = dock ? dock->findChild<QDial *>("macro-parameter-knob") : nullptr;
		for (int i = 0; dial && !dial->isEnabled() && i < 30; ++i)
			QTest::qWait(100);
		check("real_crowd_arm", dial && dial->isEnabled() && arm(crowd));
		for (int i = 0; i < 12 && !receipt("hitumote:live:1"); ++i) {
			emitChat(QString::number(i * 2 + 1), "viewer-a");
			emitChat(QString::number(i * 2 + 2), "viewer-b");
			QTest::qWait(250);
		}
		check("overlay_live_effect", waitReceipt("overlay:live:1"));
		check("hitumote_live_effect", waitReceipt("hitumote:live:1"));
		check("decoy_no_live", !receipt("decoy:live:"));
		if (crowd->text().contains("(armed)")) {
			QTimer::singleShot(0, qApp, [] {
				if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
					dialog->reject();
			});
			crowd->trigger();
		}
		QTest::qWait(1000);
		check("disarmed_fallback",
		      latestReceipt("overlay", "overlay:linked:0") && latestReceipt("hitumote", "hitumote:linked:0"));
		obs_source_set_name(overlay, "Overlay renamed");
		check("rename_preserves_link", synapse::browserSignalLinked(overlay));
		OBSDataAutoRelease changed(obs_data_create());
		obs_data_set_string(changed, "url",
				    qEnvironmentVariable("SYNAPSE_REPLACEMENT_URL").toUtf8().constData());
		obs_source_update(overlay, changed);
		check("destination_change_revokes", !synapse::browserSignalLinked(overlay));
		QTest::qWait(1600);
		check("replacement_never_receives", !receipt("replacement:linked:") && !receipt("replacement:live:"));
	}
	for (auto *source : {a, b, overlay, hitumote, decoy})
		if (source) {
			if (source == overlay || source == hitumote || source == decoy)
				obs_source_dec_showing(source);
			obs_source_release(source);
		}
	obs_scene_release(scene);
	blog(LOG_INFO, "BROWSERLINK failures=%d", failures);
	main->close();
}
// Test sink for the isolated native UI / real-provider regression. The
// separate CEF diagnostic runs the real Browser Source instead.
static void sinkEvent(void *context, calldata_t *data)
{
	auto *source = static_cast<obs_source_t *>(context);
	if (QByteArray(calldata_string(data, "eventName")) != synapse::browserSignalEvent)
		return;
	auto parsed = QJsonDocument::fromJson(QByteArray(calldata_string(data, "jsonString"))).object();
	const auto audience = parsed.value("audience").toObject();
	const auto music = parsed.value("music").toObject();
	auto *settings = obs_source_get_settings(source);
	const auto url = QString::fromUtf8(obs_data_get_string(settings, "url"));
	obs_data_release(settings);
	const auto name = QUrlQuery(QUrl(url)).queryItemValue("probe").toUtf8();
	const bool live = !audience.isEmpty() || !music.isEmpty();
	bool active = audience.value("level").toDouble() > 0;
	for (const auto &level : music.value("levels").toArray())
		active |= level.toDouble() > 0;
	QFile file(qEnvironmentVariable("SYNAPSE_PROBE_RECEIPT"));
	if (file.open(QIODevice::Append))
		file.write(name + (live ? ":live:" : ":linked:") + (active ? "1\n" : "0\n"));
}
static void *sinkCreate(obs_data_t *, obs_source_t *source)
{
	proc_handler_add(obs_source_get_proc_handler(source),
			 "void javascript_event(string eventName, string jsonString)", sinkEvent, source);
	return source;
}
static void registerSink()
{
	obs_source_info info{};
	info.id = "browser_source";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	info.get_name = [](void *) {
		return "Synthetic Browser Proc";
	};
	info.create = sinkCreate;
	info.destroy = [](void *) {
	};
	info.get_width = [](void *) {
		return uint32_t(640);
	};
	info.get_height = [](void *) {
		return uint32_t(360);
	};
	info.video_render = [](void *, gs_effect_t *) {
	};
	obs_register_source(&info);
}
bool exited = false;
void frontend(enum obs_frontend_event event, void *)
{
	if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1500, qApp, probe);
	if (event == OBS_FRONTEND_EVENT_EXIT)
		exited = true;
}
} // namespace
bool obs_module_load(void)
{
	if (qEnvironmentVariableIsSet("SYNAPSE_PROC_FIXTURE"))
		registerSink();
	signal_handler_add(
		obs_get_signal_handler(),
		"void chatterino7_chat_event_v1(int sequence, string type, string platform, string channel, string json)");
	obs_frontend_add_event_callback(frontend, nullptr);
	return true;
}
void obs_module_unload(void)
{
	if (!exited)
		obs_frontend_remove_event_callback(frontend, nullptr);
}
