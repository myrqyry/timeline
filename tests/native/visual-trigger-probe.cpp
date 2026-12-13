#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QMainWindow>
#include <QDockWidget>
#include <QTabWidget>
#include <QComboBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QTimer>
#include <QTest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QImage>
#include <QDir>

OBS_DECLARE_MODULE()
static bool exited = false;
static void check(const char *n, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "VISPROBE %s=%d", n, ok);
}
static bool until(const std::function<bool()> &fn, int ms = 5000)
{
	for (int i = 0; i < ms; i += 50) {
		if (fn())
			return true;
		QTest::qWait(50);
	}
	return fn();
}
static QJsonObject report()
{
	calldata_t c;
	calldata_init(&c);
	QJsonObject o;
	if (proc_handler_call(obs_get_proc_handler(), "soma_visual_watchers_v1", &c))
		o = QJsonDocument::fromJson(calldata_string(&c, "json")).object();
	calldata_free(&c);
	return o;
}
static QString state()
{
	auto rows = report().value("watchers").toArray();
	return rows.size() == 1 ? rows.first().toObject().value("state").toString() : QString();
}
static QString featurePath(bool present)
{
	return QDir::home().filePath(present ? "visual-feature.png" : "visual-empty.png");
}
static bool featureImages()
{
	QImage frame(128,72,QImage::Format_RGBA8888);
	frame.fill(Qt::black);
	if(!frame.save(featurePath(false)))return false;
	uint32_t seed=12345;
	auto random=[&](unsigned max){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed%max;};
	for(int i=0;i<120;++i){
		const int cx=18+random(54),cy=11+random(42),radius=1+random(4),v=80+random(176);
		for(int y=std::max(8,cy-radius);y<std::min(56,cy+radius+1);++y)
			for(int x=std::max(15,cx-radius);x<std::min(75,cx+radius+1);++x)
				if((x-cx)*(x-cx)+(y-cy)*(y-cy)<=radius*radius)frame.setPixelColor(x,y,QColor(v,v,v,255));
	}
	return frame.save(featurePath(true));
}
static void color(obs_source_t *s, long long value)
{
	auto *d = obs_data_create();
	if(qEnvironmentVariableIsSet("VIS_FEATURE"))
		obs_data_set_string(d,"file",qPrintable(featurePath(value==0xff0000ff)));
	else obs_data_set_int(d, "color", value);
	obs_source_update(s, d);
	obs_data_release(d);
}
static void run()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *dock = main->findChild<QDockWidget *>("live-latent-lab-soma.native-dock");
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	const bool restart = qEnvironmentVariableIsSet("VIS_RESTART");
	check("modules", dock && menu);
	if (!dock || !menu) {
		main->close();
		return;
	}
	dock->show();
	dock->resize(500, 750);
	auto *tabs = dock->findChild<QTabWidget *>("soma-workspaces");
	auto *views = dock->findChild<QTabWidget *>("soma-perception-views");
	bool selected = false;
	if (tabs && views)
		for (int i = 0; i < tabs->count(); ++i) {
			auto *box = tabs->widget(i)->findChild<QComboBox *>("soma-workspace-view");
			if (box && box->findText("Perception") >= 0) {
				tabs->setCurrentIndex(i);
				box->setCurrentIndex(box->findText("Perception"));
				views->setCurrentIndex(1);
				selected = true;
				break;
			}
		}
	check("visual_workspace", selected);
	auto *sourceBox = dock->findChild<QComboBox *>("framebridge.source");
	auto *apply = dock->findChild<QPushButton *>("framebridge.apply");
	auto *canvas = dock->findChild<QWidget *>("framebridge.canvas");
	auto *name = dock->findChild<QLineEdit *>("soma-watcher-name");
	auto *save = dock->findChild<QPushButton *>("soma-watcher-pattern");
	auto *arm = dock->findChild<QPushButton *>("soma-watcher-arm");
	if (!selected || !sourceBox || !apply || !canvas || !name || !save || !arm) {
		main->close();
		return;
	}
	auto *scene = obs_frontend_get_current_scene();
	obs_source_t *source = nullptr, *marker = nullptr;
	if (restart) {
		source = obs_get_source_by_name("Visual signal");
		marker = obs_get_source_by_name("Visual marker");
	} else {
		auto *settings = obs_data_create();
		obs_data_set_int(settings, "color", 0xff0000ff);
		obs_data_set_int(settings, "width", 128);
		obs_data_set_int(settings, "height", 72);
		if(qEnvironmentVariableIsSet("VIS_FEATURE")){
			const bool images=featureImages();
			if(images){
				obs_data_set_string(settings,"file",qPrintable(featurePath(true)));
				source=obs_source_create("image_source","Visual signal",settings,nullptr);
			}
		}else source = obs_source_create("color_source_v3", "Visual signal", settings, nullptr);
		marker = obs_source_create("color_source_v3", "Visual marker", settings, nullptr);
		obs_data_release(settings);
		if (scene && source && marker) {
			obs_scene_add(obs_scene_from_source(scene), source);
			obs_scene_add(obs_scene_from_source(scene), marker);
		}
	}
	auto *item = scene && marker ? obs_scene_find_source(obs_scene_from_source(scene), "Visual marker") : nullptr;
	check("fixture", source && marker && item);
	if (source && marker && item) {
		obs_sceneitem_set_visible(item, true);
		color(source, 0xff0000ff);
		if (!restart) {
			for (auto *b : dock->findChildren<QPushButton *>())
				if (b->text() == "Refresh")
					b->click();
			sourceBox->setCurrentIndex(sourceBox->findData(QString::fromUtf8(obs_source_get_uuid(source))));
			dock->findChild<QSpinBox *>("framebridge.width")->setValue(128);
			dock->findChild<QSpinBox *>("framebridge.height")->setValue(72);
			dock->findChild<QSpinBox *>("framebridge.rate")->setValue(10);
			apply->click();
			QTest::qWait(700);
			QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier,
					  canvas->rect().center() - QPoint(12, 8));
			QTest::mouseMove(canvas, canvas->rect().center() + QPoint(12, 8));
			QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier,
					    canvas->rect().center() + QPoint(12, 8));
			if(qEnvironmentVariableIsSet("VIS_FEATURE")){
				auto *learn=dock->findChild<QPushButton *>("soma-feature-learn");
				auto *saveFeature=dock->findChild<QPushButton *>("soma-feature-save");
				auto at=[&](int x,int y){
					QSizeF fit(128,72);fit.scale(canvas->size(),Qt::KeepAspectRatio);
					return QPoint(qRound((canvas->width()-fit.width())/2+fit.width()*(x+.5)/128),
						qRound((canvas->height()-fit.height())/2+fit.height()*(y+.5)/72));
				};
				auto select=[&](int x,int y,int right,int bottom){
					QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,at(x,y));
					QTest::mouseMove(canvas,at(right,bottom));
					QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,at(right,bottom));
				};
				select(15,8,74,55);
				if(learn&&learn->isEnabled())learn->click();
				select(9,5,110,60);name->setText("Red signal");
				const bool authored=saveFeature&&saveFeature->isEnabled();
				if(authored)saveFeature->click();
				check("feature_authored",authored&&report().value("watchers").toArray().size()==1);
			}else if (qEnvironmentVariableIsSet("VIS_HSV")) {
				auto *hsv = dock->findChild<QPushButton *>("soma-watcher-hsv");
				name->setText("Red signal");
				bool authored = false;
				QTimer::singleShot(150, main, [&] {
					auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
					auto *field = dialog ? dialog->findChild<QLineEdit *>("soma-hsv-color") : nullptr;
					auto *area = dialog ? dialog->findChild<QSpinBox *>("soma-hsv-area") : nullptr;
					if (!field || !area) { if (dialog) dialog->reject(); return; }
					field->setText("#FF0000");area->setValue(16);
					if (qEnvironmentVariableIsSet("VIS_SHAPE")) {
						auto *shape = dialog->findChild<QComboBox *>("soma-hsv-shape");
						if (!shape || shape->findText("Rectangle") < 0) { dialog->reject(); return; }
						shape->setCurrentIndex(shape->findText("Rectangle"));
					}
					dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
					authored = true;
				});
				if (hsv && hsv->isEnabled()) hsv->click();
				check("hsv_authored", authored && report().value("watchers").toArray().size() == 1 &&
					report().value("watchers").toArray().first().toObject().value("mode") == "color");
			} else if (qEnvironmentVariableIsSet("VIS_TEMPLATE") || qEnvironmentVariableIsSet("VIS_SEARCH")) {
				auto *refName = dock->findChild<QLineEdit *>("soma-reference-name");
				auto *crop = dock->findChild<QPushButton *>("soma-reference-crop");
				auto *use = dock->findChild<QPushButton *>(qEnvironmentVariableIsSet("VIS_SEARCH") ?
					"soma-reference-search" : "soma-reference-watcher");
				const bool controls = refName && crop && use;
				check("template_controls", controls);
				if (controls) {
					refName->setText("Signal template");
					crop->click();
					if (qEnvironmentVariableIsSet("VIS_SEARCH")) {
						QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, canvas->rect().center()-QPoint(40,24));
						QTest::mouseMove(canvas, canvas->rect().center()+QPoint(40,24));
						QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, canvas->rect().center()+QPoint(40,24));
					}
					name->setText("Red signal");
					use->click();
				}
			} else {
				name->setText("Red signal");
				save->click();
			}
			check("watcher_created", state() == "disarmed");
			const auto id = report().value("watchers").toArray().first().toObject().value("id").toString();
			const auto target = QString("scene-item:v1:%1:%2:%3")
						    .arg(QString::fromUtf8(obs_source_get_uuid(scene)))
						    .arg(obs_sceneitem_get_id(item))
						    .arg(QString::fromUtf8(obs_source_get_uuid(marker)));
			bool editor = false;
			QTimer::singleShot(150, main, [&] {
				auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				auto *trigger = dlg ? dlg->findChild<QComboBox *>("chat-trigger-source") : nullptr;
				auto *watcher = dlg ? dlg->findChild<QComboBox *>("automation-visual-watcher")
						    : nullptr;
				auto *edge = dlg ? dlg->findChild<QComboBox *>("automation-visual-edge") : nullptr;
				auto *targetBox = dlg ? dlg->findChild<QComboBox *>("chat-trigger-target") : nullptr;
				editor = trigger && watcher && edge && targetBox && watcher->findData(id) > 0 &&
					 trigger->findData("visual") >= 0 && targetBox->findData(target) >= 0;
				if (!editor) {
					if (dlg)
						dlg->reject();
					return;
				}
				trigger->setCurrentIndex(trigger->findData("visual"));
				watcher->setCurrentIndex(watcher->findData(id));
				edge->setCurrentIndex(edge->findData("lost"));
				targetBox->setCurrentIndex(targetBox->findData(target));
				dlg->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dlg->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
			});
			menu->trigger();
			check("timeline_editor", editor);
			if (qEnvironmentVariableIsSet("VIS_EDIT")) {
				auto *edit = dock->findChild<QPushButton *>("soma-watcher-edit");
				bool renamed = false;
				QTimer::singleShot(150, main, [&] {
					auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
					auto *field = dialog ? dialog->findChild<QLineEdit *>("soma-edit-watcher-name") : nullptr;
					if (!field) { if (dialog) dialog->reject(); return; }
					field->setText("Renamed signal");
					dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
					renamed = true;
				});
				if (edit && edit->isEnabled()) edit->click();
				const auto row = report().value("watchers").toArray().first().toObject();
				check("watcher_edited_same_uuid", renamed && row.value("id") == id && row.value("name") == "Renamed signal");
			}
		} else {
			check("restored_disarmed", state() == "disarmed");
			if (qEnvironmentVariableIsSet("VIS_EDIT"))
				check("restored_edited_name", report().value("watchers").toArray().first().toObject().value("name") == "Renamed signal");
		}
		arm->click();
		check("baseline_no_action", until([] { return state() == "matched"; }) && obs_sceneitem_visible(item));
		if(qEnvironmentVariableIsSet("VIS_FLOW"))
			check("flow_estimate_no_action",until([]{
				const auto rows=report().value("watchers").toArray();
				return rows.size()==1&&rows.first().toObject().value("tracking").toBool();
			})&&obs_sceneitem_visible(item)&&report().value("events").toArray().isEmpty());
		dock->hide();
		color(source, 0xffff0000);
		check("real_visual_native_action",
		      until([&] { return state() == "lost" && !obs_sceneitem_visible(item); }));
		obs_sceneitem_set_visible(item, true);
		QTest::qWait(1300);
		check("no_replay", obs_sceneitem_visible(item));
		color(source, 0xff0000ff);
		check("matched_again", until([] { return state() == "matched"; }) && obs_sceneitem_visible(item));
		QTest::qWait(1100);
		// Editing suspends all automation. An edge produced while editing is discarded.
		QTimer::singleShot(100, main, [&] {
			auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			if (!dlg)
				return;
			color(source, 0xffff0000);
			QTest::qWait(900);
			dlg->reject();
		});
		menu->trigger();
		QTest::qWait(400);
		check("edit_gap_no_replay", state() == "lost" && obs_sceneitem_visible(item));
		color(source, 0xff0000ff);
		until([] { return state() == "matched"; });
		color(source, 0xffff0000);
		check("resumed_new_edge", until([&] { return !obs_sceneitem_visible(item); }));
		color(source, 0xff0000ff);
		until([] { return state() == "matched"; });
		obs_sceneitem_set_visible(item, true);
		obs_frontend_set_preview_program_mode(true);
		color(source, 0xffff0000);
		check("studio_mode_paused", until([] { return state() == "lost"; }) && obs_sceneitem_visible(item));
		obs_frontend_set_preview_program_mode(false);
		QTest::qWait(400);
		check("studio_mode_no_replay", obs_sceneitem_visible(item));
		color(source, 0xff0000ff);
		until([] { return state() == "matched"; });
		QTest::qWait(1100);
		color(source, 0xffff0000);
		check("studio_mode_fresh_edge", until([&] { return !obs_sceneitem_visible(item); }));
		color(source, 0xff0000ff);
		until([] { return state() == "matched"; });
		obs_sceneitem_set_visible(item, true);
		obs_frontend_save();
	}
	if (marker)
		obs_source_release(marker);
	if (source)
		obs_source_release(source);
	if (scene)
		obs_source_release(scene);
	main->close();
}
static void event(obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_EXIT)
		exited = true;
	if (e == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1800, qApp, run);
}
bool obs_module_load()
{
	qRegisterMetaType<std::string>("std::string");
	obs_frontend_add_event_callback(event, nullptr);
	return true;
}
void obs_module_unload()
{
	if (!exited)
		obs_frontend_remove_event_callback(event, nullptr);
}
