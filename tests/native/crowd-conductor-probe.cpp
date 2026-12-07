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

OBS_DECLARE_MODULE()

namespace {
int failures = 0;
void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "CROWDMACRO %s=%d", name, ok);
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
long long setting(obs_source_t *source, const char *key)
{
	if (!source)
		return -1;
	auto *data = obs_source_get_settings(source);
	const auto result = obs_data_get_int(data, key);
	obs_data_release(data);
	return result;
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
void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	QDockWidget *dock = nullptr;
	for (auto *candidate : main->findChildren<QDockWidget *>())
		if (candidate->windowTitle() == "Macro Strip")
			dock = candidate;
	auto *menu = main->findChild<QAction *>("timeline-crowd-conductor");
	check("one_conductor_menu", main->findChildren<QAction *>("timeline-crowd-conductor").size() == 1);
	auto *a = createColor("Crowd primary", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
	auto *b = createColor("Crowd follower", "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");
	auto *scene = obs_scene_create("Crowd instrument");
	if (a)
		obs_scene_add(scene, a);
	if (b)
		obs_scene_add(scene, b);
	obs_frontend_set_current_scene(obs_scene_get_source(scene));
	if (dock) {
		dock->show();
		dock->raise();
	}
	auto *dial = dock ? dock->findChild<QDial *>("macro-parameter-knob") : nullptr;
	for (int i = 0; dial && !dial->isEnabled() && i < 30; ++i)
		QTest::qWait(100);
	check("real_control", a && b && dial && dial->isEnabled() && menu);
	if (a && b && dial && dial->isEnabled() && menu) {
		const auto initial = setting(a, "width"), follower = setting(b, "width");
		synapse::AudienceEnvelopeV1 frame{};
		auto *module = obs_get_module("timeline");
		auto reader = module ? reinterpret_cast<synapse::AudienceEnvelopeReaderV1>(
					       os_dlsym(obs_get_module_lib(module), "timeline_audience_envelope_v1"))
				     : nullptr;
		check("shared_reader_export", reader != nullptr);
		check("disarmed_unavailable", reader && !synapse::read_audience_v1(frame) && !frame.timestamp_ns);
		check("wrong_size_refused", reader && !reader(&frame, sizeof(frame) - 1));

		const auto port = qEnvironmentVariableIntValue("CROWD_SSE_PORT");
		QTcpSocket good, other, unscoped;
		QByteArray goodWire, otherWire, unscopedWire;
		if (port) {
			auto open = [&](QTcpSocket &socket, const QByteArray &scope) {
				socket.connectToHost(QHostAddress::LocalHost, quint16(port));
				for (int i = 0; i < 30 && socket.state() != QAbstractSocket::ConnectedState; ++i)
					QTest::qWait(30);
				socket.write("GET /events?token=" + QByteArray(64, 'a') + scope +
					     " HTTP/1.1\r\nHost: localhost\r\nOrigin: http://localhost:5219\r\n\r\n");
			};
			open(good, "&channel=twitch%3Aroom");
			open(other, "&channel=kick%3Aroom");
			open(unscoped, "");
			QTest::qWait(300);
			goodWire = good.readAll();
			otherWire = other.readAll();
			unscopedWire = unscoped.readAll();
			check("bridge_connected", goodWire.contains("text/event-stream") &&
							  otherWire.contains("text/event-stream") &&
							  unscopedWire.contains("text/event-stream"));
			check("bridge_disarmed_no_signal", !goodWire.contains("synapse-audience"));
		}
		check("arm", arm(menu));
		QTest::qWait(250);
		check("armed_idle_snapshot",
		      synapse::read_audience_v1(frame) && frame.level == 0 && frame.participants == 0);
		const auto session = frame.session;
		using ScopedReader = bool (*)(const char *, uint32_t, synapse::AudienceEnvelopeV1 *, uint32_t);
		auto scoped = module ? reinterpret_cast<ScopedReader>(
					       os_dlsym(obs_get_module_lib(module), "timeline_audience_scope_v1"))
				     : nullptr;
		synapse::AudienceEnvelopeV1 scopedFrame{};
		check("scoped_match", scoped && scoped("twitch:room", 11, &scopedFrame, sizeof(scopedFrame)) &&
					      scopedFrame.session == session);
		check("scoped_other_denied", scoped && !scoped("kick:room", 9, &scopedFrame, sizeof(scopedFrame)) &&
						     !scopedFrame.timestamp_ns);
		check("scoped_unqualified_denied", scoped && !scoped("", 0, &scopedFrame, sizeof(scopedFrame)));

		emitChat("1", "viewer-a");
		emitChat("2", "viewer-a");
		emitChat("3", "viewer-b", "replay");
		emitChat("4", "viewer-b", "live", "other");
		emitChat("5", "viewer-b", "live", "room", false);
		QTest::qWait(500);
		check("no_unqualified_writes", setting(a, "width") == initial && setting(b, "width") == follower);
		emitChat("6", "viewer-b");
		QTest::qWait(2400);
		const auto high = setting(a, "width"), linked = setting(b, "width");
		check("live_shared_envelope", synapse::read_audience_v1(frame) && frame.level > .9f &&
						      frame.participants == 2 && frame.session == session);
		if (port) {
			goodWire += good.readAll();
			otherWire += other.readAll();
			unscopedWire += unscoped.readAll();
			bool live = false;
			for (const auto &line : goodWire.split('\n')) {
				if (!line.startsWith("data: "))
					continue;
				const auto v = QJsonDocument::fromJson(line.mid(6)).object();
				if (v["scope"] == "twitch:room" && v["version"] == 1 && v["participants"] == 2 &&
				    v["level"].toDouble() > .9 &&
				    std::abs(QDateTime::currentMSecsSinceEpoch() - v["timestamp"].toInteger()) < 750)
					live = true;
			}
			check("bridge_real_audience", live && goodWire.contains("event: synapse-audience-v1"));
			check("bridge_other_room_isolated",
			      !otherWire.contains("synapse-audience") && !unscopedWire.contains("synapse-audience"));
		}
		const auto old = frame;
		synapse::AudienceEnvelopeV1 workerFrame{};
		bool workerOk = false;
		std::thread worker([&] { workerOk = synapse::read_audience_v1(workerFrame); });
		worker.join();
		check("worker_reader", workerOk && workerFrame.session == session && workerFrame.level > .9f);

		check("stale_snapshot_refused",
		      !synapse::valid_audience_v1(old, old.timestamp_ns + synapse::audience_fresh_ns + 1));

		check("two_viewers_drive_linked_control", high != initial && linked != follower &&
								  dial->value() > dial->maximum() * 0.55 &&
								  dial->value() <= dial->maximum() * 0.61);
		QTest::qWait(8700);
		check("shared_decay", synapse::read_audience_v1(frame) && frame.level < .3f && frame.participants == 0);
		check("decays_without_input", setting(a, "width") < high && dial->value() < dial->maximum() * 0.25);
		// Manual movement must stop the audience rather than fight the operator.
		dial->setFocus();
		QTest::keyClick(dial, Qt::Key_End);
		QTest::qWait(300);
		const auto manual = setting(a, "width");
		emitChat("7", "viewer-a");
		emitChat("8", "viewer-b");
		QTest::qWait(500);
		check("manual_takeover", !menu->text().contains("(armed)") && setting(a, "width") == manual);
		check("manual_invalidates_snapshot", !synapse::read_audience_v1(frame) && !frame.timestamp_ns);
		if (port) {
			good.readAll();
			QTest::qWait(850);
			check("bridge_disarm_stops_heartbeat", !good.readAll().contains("synapse-audience"));
		}
		check("rearm", arm(menu));
		check("new_session", synapse::read_audience_v1(frame) && frame.session != session && frame.level == 0);

		emitChat("9", "viewer-a");
		emitChat("10", "viewer-b");
		QTest::qWait(700);
		obs_source_remove(b);
		QTest::qWait(500);
		const auto detached = setting(a, "width");
		emitChat("11", "viewer-c");
		QTest::qWait(500);
		check("target_loss_disarms", !menu->text().contains("(armed)") && setting(a, "width") == detached);
		check("lost_target_invalidates_snapshot", !synapse::read_audience_v1(frame) && !frame.timestamp_ns);
	} else
		for (const auto *name : {"arm", "no_unqualified_writes", "two_viewers_drive_linked_control",
					 "decays_without_input", "manual_takeover", "rearm", "target_loss_disarms"})
			check(name, false);
	if (a)
		obs_source_release(a);
	if (b)
		obs_source_release(b);
	obs_scene_release(scene);
	blog(LOG_INFO, "CROWDMACRO failures=%d", failures);
	main->close();
}
void frontend(enum obs_frontend_event event, void *)
{
	if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1500, qApp, probe);
}
} // namespace

bool obs_module_load(void)
{
	signal_handler_add(
		obs_get_signal_handler(),
		"void chatterino7_chat_event_v1(int sequence, string type, string platform, string channel, string json)");
	obs_frontend_add_event_callback(frontend, nullptr);
	return true;
}
void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(frontend, nullptr);
}
