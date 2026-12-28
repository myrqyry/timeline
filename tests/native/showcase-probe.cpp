// Actual OBS frontend capture probe. Never loaded in the normal user profile.
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QMainWindow>
#include <QDockWidget>
#include <QDialog>
#include <QPushButton>
#include <QCheckBox>
#include <QAbstractSlider>
#include <QElapsedTimer>
#include <QAction>
#include <QTimer>
#include <QTest>
#include <QFile>
#include <QScreen>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QComboBox>
#include <QFontInfo>
#include <QCursor>
#include <QMenu>
#include <functional>
OBS_DECLARE_MODULE()
static QMainWindow *mainWindow;
static QString output;
static int failures = 0, shots = 0;
static void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "TIMELINE_SHOWCASE %s=%d", name, ok);
	if (!ok)
		++failures;
}
static QDockWidget *dock(const QString &title)
{
	for (auto *d : mainWindow->findChildren<QDockWidget *>())
		if (d->windowTitle() == title)
			return d;
	return nullptr;
}
static void save(QWidget *w, const QString &name, bool screen = false)
{
	if (!w) {
		check(qPrintable(name), false);
		return;
	}
	QApplication::processEvents();
	QTest::qWait(220);
	QCursor::setPos(1598, 998);
	auto pix = screen ? w->screen()->grabWindow(w->winId()) : w->grab();
	bool ok = !pix.isNull() && pix.width() > 100 && pix.height() > 35 && pix.save(output + "/" + name + ".png");
	check(qPrintable("shot-" + name), ok);
	if (ok)
		++shots;
}
static bool current(const char *name)
{
	auto *s = obs_frontend_get_current_scene();
	const bool same = s && QString::fromUtf8(obs_source_get_name(s)) == QString::fromUtf8(name);
	if (s)
		obs_source_release(s);
	return same;
}
static void dialog(const QString &actionName, const QString &file, const std::function<void(QDialog *)> &setup = {})
{
	QAction *action = nullptr;
	for (auto *a : mainWindow->findChildren<QAction *>())
		if (a->text() == actionName) {
			action = a;
			break;
		}
	if (!action) {
		check(qPrintable("menu-" + file), false);
		return;
	}
	bool opened = false;
	QTimer::singleShot(350, mainWindow, [&] {
		auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!d) {
			for (auto *w : QApplication::topLevelWidgets())
				if (w->isVisible() && qobject_cast<QDialog *>(w)) {
					d = qobject_cast<QDialog *>(w);
					break;
				}
		}
		if (d) {
			opened = true;
			if (setup)
				setup(d);
			save(d, file);
			d->reject();
		}
	});
	action->trigger();
	QTest::qWait(400);
	check(qPrintable("dialog-" + file), opened);
}
static void run()
{
	mainWindow = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	output = qEnvironmentVariable("TIMELINE_SHOWCASE_OUTPUT");
	auto *tl = dock("Timeline"), *macro = dock("Macro Strip");
	check("real-docks", tl && macro);
	if (!tl || !macro) {
		mainWindow->close();
		return;
	}
	check("demo-source", current("Live studio"));
	mainWindow->resize(1530, 900);
	mainWindow->move(20, 20);
	for (auto *d : mainWindow->findChildren<QDockWidget *>())
		if (d != tl && d != macro && mainWindow->dockWidgetArea(d) == Qt::BottomDockWidgetArea)
			d->hide();
	mainWindow->addDockWidget(Qt::BottomDockWidgetArea, tl);
	mainWindow->addDockWidget(Qt::BottomDockWidgetArea, macro);
	tl->setFloating(false);
	macro->setFloating(false);
	mainWindow->splitDockWidget(tl, macro, Qt::Vertical);
	tl->show();
	macro->show();
	tl->raise();
	macro->raise();
	mainWindow->resizeDocks({tl, macro}, {200, 130}, Qt::Vertical);
	QTest::qWait(4200);
	blog(LOG_INFO, "SHOWCASE font app=%s dock=%s button=%s base=%s", qPrintable(QFontInfo(qApp->font()).family()),
	     qPrintable(QFontInfo(tl->font()).family()), qPrintable(QFontInfo(tl->font()).family()),
	     qPrintable(tl->palette().color(QPalette::Window).name()));
	check("loaded-theme", qEnvironmentVariable("TIMELINE_SHOWCASE_STOCK") == "1" ||
				      QFontInfo(tl->font()).family() == "Bricolage Grotesque");
	check("docks-visible", tl->isVisible() && macro->isVisible() && !tl->isFloating() && !macro->isFloating() &&
				       macro->width() > 550);
	auto *view = tl->findChild<QGraphicsView *>();
	check("timeline-has-real-cues", view && view->scene() && view->scene()->items().size() >= 6);
	auto *slider = macro->findChild<QAbstractSlider *>("macro-parameter-slider");
	check("macro-has-grid-and-slider",
	      macro->findChild<QWidget *>("macro-button-grid") && slider && slider->isEnabled());
	auto *knob = macro->findChild<QWidget *>("macro-parameter-knob");
	check("macro-knob-ready", knob && knob->isEnabled());
	save(mainWindow, "studio", true);
	save(tl, "timeline");
	save(macro, "macro-strip");
	auto *compact = tl->findChild<QCheckBox *>("timeline-compact-mode");
	if (compact) {
		compact->setChecked(true);
		QTest::qWait(180);
		save(tl, "timeline-compact");
		compact->setChecked(false);
	} else
		check("compact", false);
	const auto beforeItems = view && view->scene() ? view->scene()->items().size() : 0;
	auto *rec = tl->findChild<QPushButton *>("timeline-record-automation-btn");
	if (rec) {
		QTest::mouseClick(rec, Qt::LeftButton);
		check("automation-record-armed", rec->isChecked());
		save(tl, "record");
		if (slider && slider->isEnabled()) {
			slider->setValue(slider->value() + 60);
			QTest::qWait(200);
			slider->setValue(slider->value() + 50);
			QTest::qWait(200);
		}
		QTest::mouseClick(rec, Qt::LeftButton);
	} else
		check("record", false);
	QTest::qWait(350);
	check("recorded-cue-added", view && view->scene() && view->scene()->items().size() > beforeItems);
	auto *add = tl->findChild<QPushButton *>("timeline-add-event-btn");
	bool editor = false;
	if (add) {
		QTimer::singleShot(250, mainWindow, [&] {
			auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			if (d) {
				editor = true;
				save(d, "add-event");
				d->reject();
			}
		});
		QTest::mouseClick(add, Qt::LeftButton);
		QTest::qWait(220);
	}
	check("event-editor", editor);
	dialog("Timeline Automation Triggers", "rules", [](QDialog *d) { d->resize(1200, 650); });
	dialog("Timeline Automation Inspector", "inspector", [](QDialog *d) { d->resize(850, 520); });
	dialog("Timeline Production Morph", "morph", [](QDialog *d) { d->resize(620, 520); });
	check("no-active-output", !obs_frontend_streaming_active() && !obs_frontend_recording_active());
	save(tl, "recorded-take");
	check("capture-count", shots == 10);
	QFile receipt(output + "/receipt.txt");
	if (receipt.open(QIODevice::WriteOnly))
		receipt.write(failures ? "FAIL\n" : "PASS\n");
	QTimer::singleShot(180, mainWindow, &QMainWindow::close);
}
static void event(obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1600, qApp, run);
	else if (e == OBS_FRONTEND_EVENT_EXIT)
		obs_frontend_remove_event_callback(event, nullptr);
}
bool obs_module_load()
{
	obs_frontend_add_event_callback(event, nullptr);
	return true;
}
void obs_module_unload() {}
