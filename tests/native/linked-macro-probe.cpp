#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QDial>
#include <QTest>
#include <QTimer>
#include <cmath>

OBS_DECLARE_MODULE()

namespace {
int failures = 0;
void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "LINKEDMACRO %s=%d", name, ok);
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
void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	QDockWidget *dock = nullptr;
	for (auto *candidate : main->findChildren<QDockWidget *>())
		if (candidate->windowTitle() == "Macro Strip")
			dock = candidate;
	auto *a = createColor("Linked macro primary", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
	auto *b = createColor("Linked macro follower", "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");
	auto *scene = obs_scene_create("Linked macro verification");
	if (a)
		obs_scene_add(scene, a);
	if (b)
		obs_scene_add(scene, b);
	obs_frontend_set_current_scene(obs_scene_get_source(scene));
	check("native_color_sources", a && b && setting(a, "width") > 0 && setting(b, "height") > 0);
	if (dock) {
		dock->show();
		dock->raise();
	}
	auto *dial = dock ? dock->findChild<QDial *>("macro-parameter-knob") : nullptr;
	for (int i = 0; dial && !dial->isEnabled() && i < 30; ++i)
		QTest::qWait(100);
	check("native_linked_knob", dial && dial->isEnabled() && dial->isVisible());
	if (dial && dial->isEnabled() && a && b) {
		dial->setFocus();
		QTest::keyClick(dial, Qt::Key_End);
		QTest::qWait(250);
		const auto high = setting(a, "width");
		const auto invertedLow = setting(a, "height");
		const auto followerHigh = setting(b, "width");
		QTest::keyClick(dial, Qt::Key_Home);
		QTest::qWait(250);
		check("primary_changes", high > setting(a, "width"));
		check("inverted_follower", invertedLow < setting(a, "height"));
		check("independent_follower", followerHigh > setting(b, "width"));
		const auto width = setting(a, "width");
		auto *patch = obs_data_create();
		obs_data_set_int(patch, "width", high);
		obs_source_update(a, patch);
		obs_data_release(patch);
		QTest::qWait(400);
		check("passive_readback", dial->value() == dial->maximum() && setting(a, "width") > width &&
						  setting(b, "width") < followerHigh);
		obs_source_remove(b);
		QTest::keyClick(dial, Qt::Key_Home);
		QTest::qWait(300);
		check("missing_follower_blocks", setting(a, "width") == high);
	} else {
		for (const auto *name : {"primary_changes", "inverted_follower", "independent_follower",
					 "passive_readback", "missing_follower_blocks"})
			check(name, false);
	}
	if (a)
		obs_source_release(a);
	if (b)
		obs_source_release(b);
	obs_scene_release(scene);
	blog(LOG_INFO, "LINKEDMACRO failures=%d", failures);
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
	obs_frontend_add_event_callback(frontend, nullptr);
	return true;
}
void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(frontend, nullptr);
}
