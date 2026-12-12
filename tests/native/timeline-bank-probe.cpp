#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/bmem.h>
#include <QApplication>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QInputDialog>
#include <QMessageBox>
#include <QTimer>
#include <QEventLoop>

OBS_DECLARE_MODULE()

static void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "BANK %s=%d", name, ok);
}
static QString collection()
{
	char *raw = obs_frontend_get_current_scene_collection();
	const QString name = QString::fromUtf8(raw ? raw : "");
	bfree(raw);
	return name;
}
static void settle()
{
	QEventLoop loop;
	QTimer::singleShot(400, &loop, &QEventLoop::quit);
	loop.exec();
}
static void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *menu = main->findChild<QMenu *>("timeline-bank-menu");
	auto *loop = main->findChild<QPushButton *>("timeline-loop-toggle");
	auto *snap = main->findChild<QPushButton *>("timeline-snap-toggle");
	auto *play = main->findChild<QPushButton *>("timeline-play-btn");
	check("widgets", menu && loop && snap && play);
	if (!menu || !loop || !snap || !play) {
		main->close();
		return;
	}
	auto action = [menu](const char *id) {
		QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection);
		for (auto *a : menu->actions())
			if (a->objectName() == id)
				return a;
		return static_cast<QAction *>(nullptr);
	};
	auto switchTo = [&](const char *id) {
		auto *a = action(id);
		if (a && a->isEnabled())
			a->trigger();
		settle();
	};
	auto nameEntry = [&](const char *id, const QString &name) {
		auto *a = action(id);
		if (!a || !a->isEnabled())
			return false;
		QTimer::singleShot(100, main, [name] {
			auto *d = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
			if (d) {
				d->setTextValue(name);
				d->accept();
			}
		});
		a->trigger();
		settle();
		return menu->title().contains(name);
	};
	const bool restart = qEnvironmentVariableIsSet("BANK_RESTART");
	const bool corrupt = qEnvironmentVariableIsSet("BANK_CORRUPT");
	if (!restart && !corrupt) {
		const auto first = collection();
		check("initial_blank", !loop->isChecked() && !snap->isChecked());
		auto *legacy = action("timeline-bank-legacy");
		check("legacy_available", legacy && legacy->isEnabled());
		if (legacy && legacy->isEnabled()) {
			QTimer::singleShot(100, main, [] {
				if (auto *d = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
					d->button(QMessageBox::Yes)->click();
			});
			legacy->trigger();
		}
		settle();
		check("legacy_imported", loop->isChecked());
		check("named_new", nameEntry("timeline-bank-new", "Second") && !loop->isChecked());
		snap->setChecked(true);
		check("named_renamed", nameEntry("timeline-bank-rename", "Second renamed"));
		switchTo("timeline-bank-entry-0");
		check("named_restore_first", loop->isChecked() && !snap->isChecked());
		play->click();
		check("new_collection", obs_frontend_add_scene_collection("Timeline bank B"));
		settle();
		blog(LOG_INFO, "Bank B: %s loop=%d snap=%d enabled=%d extra=%d", qPrintable(collection()),
		     loop->isChecked(), snap->isChecked(), loop->isEnabled(),
		     action("timeline-bank-entry-1") != nullptr);
		check("new_collection_blank", collection() == "Timeline bank B" && !loop->isChecked() &&
						      !snap->isChecked() && play->isEnabled() &&
						      !action("timeline-bank-entry-1"));
		snap->setChecked(true);
		obs_frontend_save();
		obs_frontend_set_current_scene_collection(qPrintable(first));
		settle();
		check("collection_a_restored", collection() == first && loop->isChecked() && !snap->isChecked());
		switchTo("timeline-bank-entry-1");
		check("second_restored",
		      !loop->isChecked() && snap->isChecked() && menu->title().contains("Second renamed"));
	} else {
		if (corrupt) {
			obs_frontend_set_current_scene_collection("Timeline bank B");
			settle();
			check("corrupt_refused",
			      collection() == "Timeline bank B" && !loop->isEnabled() && !play->isEnabled());
		} else {
			check("restart_active",
			      !loop->isChecked() && snap->isChecked() && menu->title().contains("Second renamed"));
			switchTo("timeline-bank-entry-0");
			check("restart_first", loop->isChecked() && !snap->isChecked());
			obs_frontend_set_current_scene_collection("Timeline bank B");
			settle();
			check("restart_b", collection() == "Timeline bank B" && !loop->isChecked() &&
						   snap->isChecked() && !action("timeline-bank-entry-1"));
		}
	}
	obs_frontend_save();
	settle();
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
