#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QMainWindow>
#include <QDockWidget>
#include <QPushButton>
#include <QCheckBox>
#include <QSlider>
#include <QMenu>
#include <QTimer>
#include <QTest>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <cstring>
#include <QScrollArea>
#include <QPointer>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QSet>
#include <QImage>

OBS_DECLARE_MODULE()

static int failures = 0;
static const char *audioName(void *)
{
	return "Macro layout probe audio";
}
static void *audioCreate(obs_data_t *, obs_source_t *)
{
	return new int(0);
}
static void audioDestroy(void *data)
{
	delete static_cast<int *>(data);
}
static obs_source_info audioInfo = {};

static void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "MACROLAYOUT %s=%d", name, ok);
	if (!ok)
		++failures;
}

static QDockWidget *findDock(QMainWindow *main, const QString &title)
{
	for (auto *dock : main->findChildren<QDockWidget *>())
		if (dock->windowTitle() == title)
			return dock;
	return nullptr;
}

static bool choose(QWidget *strip, const QString &name)
{
	auto *add = strip->findChild<QPushButton *>("macro-strip-add");
	if (!add)
		return false;
	bool found = false;
	QTimer::singleShot(0, add, [&] {
		auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
		if (!menu)
			return;
		for (auto *action : menu->actions()) {
			if (action->objectName() == name && action->isEnabled()) {
				found = true;
				QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
						  menu->actionGeometry(action).center());
				return;
			}
		}
		menu->close();
	});
	QTest::mouseClick(add, Qt::LeftButton);
	QCoreApplication::processEvents();
	return found;
}

static bool current(const char *name)
{
	auto *source = obs_frontend_get_current_scene();
	const bool ok = source && !std::strcmp(obs_source_get_name(source), name);
	if (source)
		obs_source_release(source);
	return ok;
}

static void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *audio = findDock(main, "Macro Strip: Audio");
	auto *scenes = findDock(main, "Macro Strip: Scenes");
	const bool restart = qgetenv("MACROLAYOUT_RESTART") == "1";
	check("two_native_docks", audio && scenes && audio != scenes);
	if (!audio || !scenes) {
		main->close();
		return;
	}
	check("stable_native_ids", audio->objectName().startsWith("timeline_macro_strip_") &&
					   scenes->objectName().startsWith("timeline_macro_strip_") &&
					   audio->objectName() != scenes->objectName());
	auto *timeline = findDock(main, "Timeline");
	auto *rec = timeline ? timeline->findChild<QPushButton *>("timeline-record-automation-btn") : nullptr;
	auto *play = timeline ? timeline->findChild<QPushButton *>("timeline-play-btn") : nullptr;
	auto *stop = timeline ? timeline->findChild<QPushButton *>("timeline-stop-btn") : nullptr;
	auto *showRecord = timeline ? timeline->findChild<QCheckBox *>("timeline-show-record") : nullptr;
	if (restart) {
		check("restored_record_hidden", rec && rec->isHidden() && showRecord && !showRecord->isChecked());
		check("restored_audio_area", main->dockWidgetArea(audio) == Qt::RightDockWidgetArea);
		check("restored_scenes_area", main->dockWidgetArea(scenes) == Qt::BottomDockWidgetArea);
		check("restored_visible", audio->isVisible() && scenes->isVisible());
		auto *cell = scenes->findChild<QWidget *>("macro-grid-cell-0");
		check("restored_compact", cell && cell->size() == QSize(16, 16));
		check("restored_duplicate", scenes->findChildren<QWidget *>("macro-grid-cell-0").size() == 2);
		auto *slider = audio->findChild<QSlider *>("macro-parameter-slider");
		check("restored_independent_density", slider && slider->height() == 100);
		main->close();
		return;
	}
	if (timeline) {
		timeline->show();
		timeline->raise();
		QTest::qWait(150);
	}
	check("record_icon_parity", rec && play && stop && rec->isVisible() && rec->text().isEmpty() &&
					    !rec->icon().isNull() && rec->size() == play->size() &&
					    rec->iconSize() == stop->iconSize());
	bool active = false, stopped = false, hidden = false, restored = false;
	if (rec && showRecord) {
		const auto before = rec->icon().pixmap(rec->iconSize()).toImage();
		if (timeline)
			timeline->grab().save(qEnvironmentVariable("MACROLAYOUT_ROOT") +
					      "/timeline-record-visible.png");
		QTest::mouseClick(rec, Qt::LeftButton);
		active = rec->isChecked() && !showRecord->isEnabled() &&
			 before != rec->icon().pixmap(rec->iconSize()).toImage();
		QTest::mouseClick(rec, Qt::LeftButton);
		stopped = !rec->isChecked() && showRecord->isEnabled();
		auto *menu = timeline->findChild<QMenu *>("timeline-settings-menu");
		auto toggle = [&] {
			if (!menu)
				return;
			menu->popup(timeline->mapToGlobal(QPoint(10, 10)));
			QTest::qWait(50);
			QTest::mouseClick(showRecord, Qt::LeftButton, Qt::NoModifier,
					  QPoint(8, showRecord->height() / 2));
			menu->hide();
			QTest::qWait(80);
		};
		toggle();
		hidden = rec->isHidden() && !showRecord->isChecked();
		if (timeline)
			timeline->grab().save(qEnvironmentVariable("MACROLAYOUT_ROOT") + "/timeline-record-hidden.png");
		toggle();
		restored = rec->isVisible() && showRecord->isChecked();
		toggle(); // persist the hidden choice through the native restart
		QTest::qWait(300);
	}
	check("record_active_icon_and_guard", active);
	check("record_finish", stopped);
	check("record_hide_menu", hidden);
	check("record_show_menu", restored);
	// Other system-installed docks can constrain the available space.
	// Hide them in this disposable profile; never touch normal OBS layout.
	for (auto *dock : main->findChildren<QDockWidget *>())
		if (dock != audio && dock != scenes)
			dock->hide();
	main->resize(1400, 900);
	main->addDockWidget(Qt::RightDockWidgetArea, audio);
	main->addDockWidget(Qt::BottomDockWidgetArea, scenes);
	audio->setFloating(false);
	scenes->setFloating(false);
	audio->show();
	scenes->show();
	main->resizeDocks({audio}, {235}, Qt::Horizontal);
	main->resizeDocks({scenes}, {160}, Qt::Vertical);
	main->resizeDocks({audio}, {235}, Qt::Horizontal);
	QTest::qWait(250);
	check("both_visible", audio->isVisible() && scenes->isVisible());
	check("vertical_fader",
	      audio->findChild<QSlider *>("macro-parameter-slider") &&
		      audio->findChild<QSlider *>("macro-parameter-slider")->orientation() == Qt::Vertical);
	auto *grid = scenes->findChild<QWidget *>("macro-button-grid");
	auto *cell0 = grid ? grid->findChild<QWidget *>("macro-grid-cell-0") : nullptr;
	auto *cell1 = grid ? grid->findChild<QWidget *>("macro-grid-cell-1") : nullptr;
	check("native_grid", cell0 && cell1 && cell0->isVisible() && cell1->isVisible() && cell0->x() < cell1->x());
	QWidget *standalone = nullptr;
	for (auto *w : scenes->findChildren<QWidget *>())
		if (w->property("macro-control-id").toString() == "other")
			standalone = w;
	check("uniform_grid_band", grid && standalone && grid->height() == standalone->height());
	auto *band = grid ? grid->findChild<QWidget *>("macro-grid-control-row") : nullptr;
	check("normal_grid_footprint", cell0 && cell0->size() == QSize(20, 20) && band && band->height() == 40);
	auto aligned = [&] {
		auto *caption = grid ? grid->findChild<QWidget *>("macro-grid-caption") : nullptr;
		auto *last = grid ? grid->findChild<QWidget *>("macro-grid-cell-3") : nullptr;
		if (!caption || !band || !cell0 || !last || !standalone)
			return false;
		auto y = [&](QWidget *w, int offset) {
			return w->mapTo(scenes, QPoint(0, offset)).y();
		};
		const int center = y(band, band->height() / 2);
		return y(caption, 0) == y(standalone, 0) &&
		       qAbs((y(cell0, cell0->height() / 2) + y(last, last->height() / 2)) / 2 - center) <= 1 &&
		       qAbs(y(standalone, caption->height() + band->height() / 2) - center) <= 1;
	};
	check("normal_center_alignment", aligned());
	auto *scroll = scenes->findChild<QScrollArea *>();
	auto *area = scroll ? scroll->widget() : nullptr;
	bool blankMenu = false;
	if (area) {
		QTimer::singleShot(0, area, [&] {
			if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
				auto *add = menu->findChild<QMenu *>("macro-context-add");
				blankMenu = add && add->actions().size() == 5 &&
					    add->findChild<QAction *>("macro-add-grid") &&
					    menu->findChild<QAction *>("macro-strip-compact");
				menu->close();
			}
		});
		const QPoint pos(area->width() - 10, area->height() / 2);
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos, area->mapToGlobal(pos));
		QApplication::sendEvent(area, &event);
		QCoreApplication::processEvents();
	}
	check("blank_context_add", blankMenu);
	QSet<QRgb> fills;
	bool square = true;
	for (int i = 0; i < 4; ++i) {
		auto *cell = grid ? grid->findChild<QWidget *>(QString("macro-grid-cell-%1").arg(i)) : nullptr;
		if (!cell) {
			square = false;
			continue;
		}
		square &= cell->width() == cell->height();
		const auto pixels = cell->grab().toImage();
		if (!pixels.isNull())
			fills.insert(pixels.pixel(pixels.width() / 2 + 3, pixels.height() / 2 + 3));
	}
	check("four_theme_slot_colors", square && fills.size() == 4);

	auto *first = obs_scene_create("Macro probe first");
	auto *second = obs_scene_create("Macro probe second");
	auto *entry = obs_data_create();
	obs_data_set_string(entry, "id", "macro_layout_probe_audio");
	obs_data_set_string(entry, "name", "Probe volume");
	obs_data_set_string(entry, "uuid", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
	auto *audioSource = obs_load_source(entry);
	obs_data_release(entry);
	if (audioSource) {
		obs_scene_add(second, audioSource);
		obs_source_set_volume(audioSource, .4f);
	}
	auto *slider = audio->findChild<QSlider *>("macro-parameter-slider");
	for (int i = 0; slider && !slider->isEnabled() && i < 30; ++i)
		QTest::qWait(100);
	check("live_fader", audioSource && slider && slider->isVisible() && slider->isEnabled());
	if (slider && slider->isEnabled()) {
		auto *viewport = audio->findChild<QScrollArea *>()->viewport();
		check("fader_fits",
		      viewport->rect().contains(QRect(slider->mapTo(viewport, QPoint()), slider->size())));
		slider->setFocus();
		QTest::keyClick(slider, Qt::Key_End);
		QTest::qWait(100);
		check("fader_writes_volume", audioSource && obs_source_get_volume(audioSource) > .9f);
		QTest::keyClick(slider, Qt::Key_PageDown);
		QTest::qWait(100);
	} else {
		check("fader_fits", false);
		check("fader_writes_volume", false);
	}
	obs_frontend_set_current_scene(obs_scene_get_source(first));
	if (cell0)
		QTest::mouseClick(cell0, Qt::LeftButton, Qt::NoModifier, cell0->rect().center());
	QTest::qWait(200);
	check("grid_scene_switch", current("Macro probe second"));

	QTest::qWait(300);
	check("grid_live_state", cell0 && cell0->property("macro-action-state").toString() == "active");
	const auto activeImage = cell0 ? cell0->grab().toImage() : QImage();
	obs_frontend_set_current_scene(obs_scene_get_source(first));
	QTest::qWait(500);
	check("grid_external_state", cell0 && cell0->property("macro-action-state").toString() == "inactive" &&
				     cell0->grab().toImage() != activeImage);

	const auto originalHeight = scenes->widget()->minimumHeight();
	const auto originalCell = cell0 ? cell0->size() : QSize();
	check("compact_menu", choose(scenes->widget(), "macro-strip-compact"));
	QTest::qWait(200);
	check("compact_geometry",
	      cell0 && cell0->size() == QSize(16, 16) && scenes->widget()->minimumHeight() < originalHeight);
	check("compact_center_alignment", aligned());
	check("compact_independent_density", slider && slider->height() == 100);
	obs_frontend_set_current_scene(obs_scene_get_source(first));
	if (cell0)
		QTest::mouseClick(cell0, Qt::LeftButton, Qt::NoModifier, cell0->rect().center());
	QTest::qWait(100);
	check("compact_still_fires", current("Macro probe second"));
	check("compact_toggle_back", choose(scenes->widget(), "macro-strip-compact"));
	QTest::qWait(100);
	check("normal_geometry_restored",
	      cell0 && cell0->size() == originalCell && scenes->widget()->minimumHeight() == originalHeight);
	check("compact_toggle_again", choose(scenes->widget(), "macro-strip-compact"));
	QTest::qWait(100);
	const auto base = QString::fromUtf8(qgetenv("MACROLAYOUT_ROOT"));
	main->grab().save(base + "/native-live.png");
	audio->grab().save(base + "/native-audio.png");
	scenes->grab().save(base + "/native-scenes.png");
	check("enter_layout_edit", choose(scenes->widget(), "macro-strip-edit-layout"));
	auto *grip = scenes->findChild<QWidget *>("macro-layout-grip-other");
	check("edit_grip_and_safety", grip && grip->isVisible() && cell0 && !cell0->isEnabled());
	if (grip) {
		const QPoint p = grip->rect().center();
		const QPoint global = grip->mapToGlobal(p);
		QTest::mousePress(grip, Qt::LeftButton, Qt::ShiftModifier, p);
		QMouseEvent move(QEvent::MouseMove, QPointF(p + QPoint(72, 0)), QPointF(global + QPoint(72, 0)),
				 Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
		QCoreApplication::sendEvent(grip, &move);
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(p + QPoint(72, 0)),
				    QPointF(global + QPoint(72, 0)), Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
		QCoreApplication::sendEvent(grip, &release);
	}
	QTest::qWait(100);
	main->grab().save(base + "/native-edit.png");
	scenes->grab().save(base + "/native-scenes-edit.png");
	check("layout_undo", choose(scenes->widget(), "macro-layout-undo"));
	QTest::qWait(160);
	check("layout_redo", choose(scenes->widget(), "macro-layout-redo"));
	QTest::qWait(160);
	check("finish_edit", choose(scenes->widget(), "macro-strip-edit-layout"));
	QTest::qWait(450);
	QFile f(QString::fromUtf8(qgetenv("XDG_CONFIG_HOME")) +
		"/obs-studio/plugin_config/timeline/macro_buttons.json");
	bool persisted = false;
	if (f.open(QIODevice::ReadOnly)) {
		const auto root = QJsonDocument::fromJson(f.readAll()).object();
		for (const auto &strip : root["individualStrips"].toArray())
			if (strip.toObject()["id"].toString() == "scenes")
				for (const auto &button : strip.toObject()["buttons"].toArray())
					if (button.toObject()["id"].toString() == "other")
						persisted = button.toObject()["gapBefore"].toInt() == 72;
	}
	check("gap_saved", persisted);

	obs_frontend_set_current_scene(obs_scene_get_source(first));
	QTest::qWait(100);
	auto *cell = scenes->findChild<QWidget *>("macro-grid-cell-0");
	bool duplicated = false;
	if (cell) {
		QTimer::singleShot(0, scenes, [&] {
			if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
				for (auto *action : menu->actions()) {
					if (action->objectName() == "macro-duplicate-grid" && action->isEnabled()) {
						duplicated = true;
						QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
								  menu->actionGeometry(action).center());
						return;
					}
				}
				menu->close();
			}
		});
		const auto pos = cell->rect().center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos, cell->mapToGlobal(pos));
		QApplication::sendEvent(cell, &event);
	}
	auto cells = [&] {
		QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
		QCoreApplication::processEvents();
		return scenes->findChildren<QWidget *>("macro-grid-cell-0");
	};
	check("duplicate_grid_menu", duplicated);
	check("two_grids", cells().size() == 2);
	check("duplicate_does_not_fire", current("Macro probe first"));
	check("undo_duplicate", choose(scenes->widget(), "macro-layout-undo") && cells().size() == 1);
	check("redo_duplicate", choose(scenes->widget(), "macro-layout-redo") && cells().size() == 2);
	const auto copies = cells();
	if (copies.size() == 2)
		QTest::mouseClick(copies.last(), Qt::LeftButton, Qt::NoModifier, copies.last()->rect().center());
	QTest::qWait(500);
	check("duplicate_action_fires", current("Macro probe second"));

	check("wrap_menu", choose(scenes->widget(), "macro-strip-wrap"));
	scenes->setFloating(true);
	scenes->resize(160, 330);
	QTest::qWait(250);
	auto *wrappedGrid = scenes->findChild<QWidget *>("macro-button-grid");
	auto *otherGrip = scenes->findChild<QWidget *>("macro-layout-grip-other");
	check("wrap_narrow", wrappedGrid && otherGrip && otherGrip->y() > wrappedGrid->y());
	scenes->grab().save(base + "/native-wrap.png");
	scenes->resize(850, 330);
	QTest::qWait(200);
	check("wrap_wide", wrappedGrid && otherGrip && otherGrip->y() == wrappedGrid->y());
	scenes->setFloating(false);
	main->addDockWidget(Qt::BottomDockWidgetArea, scenes);
	QTest::qWait(400);


	if (audioSource)
		obs_source_release(audioSource);
	obs_scene_release(first);
	obs_scene_release(second);
	blog(LOG_INFO, "MACROLAYOUT failures=%d", failures);
	main->close();
}

static void frontend(enum obs_frontend_event event, void *)
{
	if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1500, qApp, probe);
}
bool obs_module_load(void)
{
	audioInfo.id = "macro_layout_probe_audio";
	audioInfo.type = OBS_SOURCE_TYPE_INPUT;
	audioInfo.output_flags = OBS_SOURCE_AUDIO;
	audioInfo.get_name = audioName;
	audioInfo.create = audioCreate;
	audioInfo.destroy = audioDestroy;
	obs_register_source(&audioInfo);
	obs_frontend_add_event_callback(frontend, nullptr);
	return true;
}
void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(frontend, nullptr);
}
