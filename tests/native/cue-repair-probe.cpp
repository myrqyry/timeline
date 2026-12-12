#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QMainWindow>
#include <QDialog>
#include <QComboBox>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QTimer>
#include <QEventLoop>
#include "import-legacy-timeline.h"

OBS_DECLARE_MODULE()

static void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "REPAIR %s=%d", name, ok);
}
static void wait(int ms)
{
	QEventLoop loop;
	QTimer::singleShot(ms, &loop, &QEventLoop::quit);
	loop.exec();
}
static void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("REPAIR_RESTART");
	auto *sceneSource = obs_frontend_get_current_scene();
	auto *newScene = restart ? nullptr : obs_scene_create("Repair destination scene");
	auto *destination = restart ? obs_get_source_by_name("Repair destination scene")
				    : (newScene ? obs_source_get_ref(obs_scene_get_source(newScene)) : nullptr);
	wait(200);
	auto *scene = sceneSource ? obs_scene_from_source(sceneSource) : nullptr;
	auto *source = restart ? obs_get_source_by_name("Repair source")
			       : obs_source_create("color_source_v3", "Repair source", nullptr, nullptr);
	auto *filter = source ? (restart ? obs_source_get_filter_by_name(source, "Repair destination")
					 : obs_source_create("color_filter_v2", "Repair destination", nullptr, nullptr))
			      : nullptr;
	auto *decoy = source ? (restart ? obs_source_get_filter_by_name(source, "Missing filter")
					: obs_source_create("color_filter_v2", "Missing filter", nullptr, nullptr))
			     : nullptr;
	auto *item = scene && source
			     ? (restart ? obs_scene_find_source(scene, "Repair source") : obs_scene_add(scene, source))
			     : nullptr;
	auto *repair = main->findChild<QAction *>("timeline-repair-targets");
	auto *undo = main->findChild<QAction *>("timeline-undo-action");
	auto *redo = main->findChild<QAction *>("timeline-redo-action");
	auto *play = main->findChild<QPushButton *>("timeline-play-btn");
	auto *stop = main->findChild<QPushButton *>("timeline-stop-btn");
	check("fixture",
	      scene && destination && source && filter && decoy && item && repair && undo && redo && play && stop);
	if (scene && destination && source && filter && decoy && item && repair && undo && redo && play && stop) {
		if (!restart) {
			obs_source_filter_add(source, filter);
			obs_source_filter_add(source, decoy);
			check("legacy_import", importLegacyTimeline(main));
			const QString filterKey = QString("filter:v1:%1:%2")
							  .arg(QString::fromUtf8(obs_source_get_uuid(source)),
							       QString::fromUtf8(obs_source_get_uuid(filter)));
			const QString itemKey = QString("scene-item:v1:%1:%2:%3")
							.arg(QString::fromUtf8(obs_source_get_uuid(sceneSource)))
							.arg(obs_sceneitem_get_id(item))
							.arg(QString::fromUtf8(obs_source_get_uuid(source)));
			const QString sceneKey = "scene:v1:" + QString::fromUtf8(obs_source_get_uuid(destination));
			bool selected = false;
			QTimer::singleShot(100, main, [&] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				if (!dialog)
					return;
				auto *first = dialog->findChild<QComboBox *>("timeline-repair-target-0");
				auto *second = dialog->findChild<QComboBox *>("timeline-repair-target-1");
				auto *third = dialog->findChild<QComboBox *>("timeline-repair-target-2");
				selected = first && second && third && first->currentIndex() == 0 &&
					   second->currentIndex() == 0 && third->currentIndex() == 0 &&
					   !dialog->findChild<QComboBox *>("timeline-repair-target-3") &&
					   third->findData(sceneKey) > 0 && first->findData(filterKey) > 0 &&
					   second->findData(itemKey) > 0;
				if (!selected) {
					dialog->reject();
					return;
				}
				first->setCurrentIndex(first->findData(filterKey));
				second->setCurrentIndex(second->findData(itemKey));
				third->setCurrentIndex(third->findData(sceneKey));
				dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
			});
			repair->trigger();
			check("grouped_selection", selected);
			check("one_undo", undo->isEnabled());
			undo->trigger();
			check("whole_batch_undo", !undo->isEnabled() && redo->isEnabled());
			redo->trigger();
			check("whole_batch_redo", undo->isEnabled() && !redo->isEnabled());
		}
		stop->click();
		obs_source_set_enabled(filter, true);
		obs_source_set_enabled(decoy, true);
		obs_sceneitem_set_visible(item, true);
		play->click();
		wait(400);
		check("filter_disabled_exact", !obs_source_enabled(filter) && obs_source_enabled(decoy));
		wait(450);
		check("scene_item_hidden", !obs_sceneitem_visible(item));
		wait(650);
		check("filter_reenabled", obs_source_enabled(filter) && obs_source_enabled(decoy));
		wait(650);
		auto *current = obs_frontend_get_current_scene();
		check("scene_switched", current == destination);
		if (current)
			obs_source_release(current);
		stop->click();
		obs_frontend_set_current_scene(sceneSource);
		wait(400);
		obs_frontend_save();
	}
	if (filter)
		obs_source_release(filter);
	if (decoy)
		obs_source_release(decoy);
	if (source)
		obs_source_release(source);
	if (sceneSource)
		obs_source_release(sceneSource);
	if (destination)
		obs_source_release(destination);
	if (newScene)
		obs_scene_release(newScene);
	main->close();
}
static bool exited = false;
static void frontend(enum obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_EXIT)
		exited = true;
	if (e == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1800, qApp, probe);
}
bool obs_module_load()
{
	obs_frontend_add_event_callback(frontend, nullptr);
	return true;
}
void obs_module_unload()
{
	if (!exited)
		obs_frontend_remove_event_callback(frontend, nullptr);
}
