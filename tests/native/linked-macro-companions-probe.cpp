#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QDial>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QSpinBox>
#include <QPushButton>
#include <QTest>
#include <QTimer>
#include <cmath>
#include <array>
#include <util/platform.h>
#include <util/dstr.h>

OBS_DECLARE_MODULE()

namespace {
int failures = 0;
void check(const char *name, bool ok)
{
	blog(ok ? LOG_INFO : LOG_ERROR, "COMPANIONMACRO %s=%d", name, ok);
	if (!ok)
		++failures;
}
const char *audioName(void *)
{
	return "Macro test audio";
}
void *audioCreate(obs_data_t *, obs_source_t *)
{
	return new int(0);
}
void audioDestroy(void *p)
{
	delete static_cast<int *>(p);
}
obs_source_info audioInfo{};
obs_source_t *create(const char *id, const char *name, const char *uuid, obs_data_t *settings = nullptr)
{
	auto *entry = obs_data_create();
	obs_data_set_string(entry, "id", id);
	obs_data_set_string(entry, "name", name);
	obs_data_set_string(entry, "uuid", uuid);
	if (settings)
		obs_data_set_obj(entry, "settings", settings);
	auto *source = obs_load_source(entry);
	obs_data_release(entry);
	return source;
}
double setting(obs_source_t *source, const char *key)
{
	if (!source)
		return NAN;
	auto *data = obs_source_get_settings(source);
	const auto value = obs_data_get_double(data, key);
	obs_data_release(data);
	return value;
}
bool near(double actual, double expected)
{
	return std::abs(actual - expected) < .011;
}
bool shaderRendering(obs_source_t *source)
{
	if (!source)
		return false;
	auto *privateData = obs_source_get_private_settings(source);
	const bool ready = QString::fromUtf8(obs_data_get_string(privateData, "hypershader_live_state")) == "ready";
	obs_data_release(privateData);
	calldata_t call;
	calldata_init(&call);
	const bool rendering =
		proc_handler_call(obs_source_get_proc_handler(source), "hypershader_live_status", &call) &&
		calldata_bool(&call, "rendering");
	calldata_free(&call);
	return ready && rendering;
}
double stereoSideFraction(obs_source_t *source)
{
	calldata_t call;
	calldata_init(&call);
	const bool available =
		proc_handler_call(obs_source_get_proc_handler(source), "hyperdsp_stereo_status_v1", &call) &&
		calldata_bool(&call, "available");
	const double result = available ? calldata_float(&call, "side_fraction") : NAN;
	calldata_free(&call);
	return result;
}
static std::array<int, 4> pixel(obs_source_t *source)
{
	std::array<int, 4> result{-1, -1, -1, -1};
	obs_enter_graphics();
	auto *target = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	auto *stage = gs_stagesurface_create(128, 128, GS_RGBA);
	if (target && stage && gs_texrender_begin(target, 128, 128)) {
		struct vec4 clear {};
		gs_clear(GS_CLEAR_COLOR, &clear, 0, 0);
		gs_projection_push();
		gs_matrix_push();
		gs_matrix_identity();
		gs_ortho(0, 128, 0, 128, -100, 100);
		obs_source_video_render(source);
		gs_matrix_pop();
		gs_projection_pop();
		gs_texrender_end(target);
		gs_stage_texture(stage, gs_texrender_get_texture(target));
		uint8_t *data = nullptr;
		uint32_t pitch = 0;
		if (gs_stagesurface_map(stage, &data, &pitch)) {
			auto *p = data + 64 * pitch + 64 * 4;
			result = {p[0], p[1], p[2], p[3]};
			gs_stagesurface_unmap(stage);
		}
	}
	if (stage)
		gs_stagesurface_destroy(stage);
	if (target)
		gs_texrender_destroy(target);
	obs_leave_graphics();
	return result;
}
void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	QDockWidget *dock = nullptr;
	for (auto *candidate : main->findChildren<QDockWidget *>())
		if (candidate->windowTitle() == "Macro Strip")
			dock = candidate;
	auto *audio = create("companion_macro_audio", "Macro audio", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
	auto *videoSettings = obs_data_create();
	obs_data_set_int(videoSettings, "width", 320);
	obs_data_set_int(videoSettings, "height", 240);
	auto *video = create("color_source_v3", "Macro video", "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb", videoSettings);
	obs_data_release(videoSettings);
	auto *dsp = create("hyperdsp_stereo_filter", "Macro stereo", "cccccccc-cccc-cccc-cccc-cccccccccccc");
	auto *shaderSettings = obs_data_create();
	obs_data_set_string(shaderSettings, "shader_file", qgetenv("COMPANION_SHADER").constData());
	auto *shader =
		create("hypershader_filter", "Macro shader", "dddddddd-dddd-dddd-dddd-dddddddddddd", shaderSettings);
	obs_data_release(shaderSettings);
	auto *codec = create("framerot_filter", "Macro codec", "eeeeeeee-eeee-eeee-eeee-eeeeeeeeeeee");
	const bool loaded = audio && video && dsp && shader && codec &&
			    QString::fromUtf8(obs_source_get_id(dsp)) == "hyperdsp_stereo_filter" &&
			    QString::fromUtf8(obs_source_get_id(shader)) == "hypershader_filter" &&
			    QString::fromUtf8(obs_source_get_id(codec)) == "framerot_filter" &&
			    obs_source_get_type(dsp) == OBS_SOURCE_TYPE_FILTER &&
			    obs_source_get_type(shader) == OBS_SOURCE_TYPE_FILTER &&
			    obs_source_get_type(codec) == OBS_SOURCE_TYPE_FILTER;
	check("real_companion_filters", loaded);
	if (loaded) {
		obs_source_filter_add(audio, dsp);
		obs_source_filter_add(video, shader);
		obs_source_filter_add(video, codec);
	}
	auto *sceneSource =
		create("scene", "Companion instrument verification", "77777777-7777-7777-7777-777777777777");
	auto *scene = sceneSource ? obs_scene_from_source(sceneSource) : nullptr;
	if (!scene) {
		check("scene_fixture", false);
		main->close();
		return;
	}
	obs_sceneitem_t *placement = nullptr;
	if (audio)
		obs_scene_add(scene, audio);
	if (video)
		placement = obs_scene_add(scene, video);
	obs_source_t *browser = nullptr, *decoy = nullptr;
	const auto fixture = qgetenv("MORPH_BROWSER_FIXTURE");
	if (!fixture.isEmpty()) {
		auto *settings = obs_data_create();
		obs_data_set_bool(settings, "is_local_file", true);
		obs_data_set_string(settings, "local_file", fixture.constData());
		obs_data_set_int(settings, "width", 128);
		obs_data_set_int(settings, "height", 128);
		obs_data_set_bool(settings, "shutdown", false);
		browser = create("browser_source", "Morph browser", "ffffffff-ffff-ffff-ffff-ffffffffffff", settings);
		decoy = create("browser_source", "Unselected browser", "99999999-9999-9999-9999-999999999999",
			       settings);
		obs_data_release(settings);
		if (browser)
			placement = obs_scene_add(scene, browser);
		if (decoy)
			obs_scene_add(scene, decoy);
	}
	if (placement)
		obs_sceneitem_set_id(placement, 10);
	obs_frontend_set_current_scene(obs_scene_get_source(scene));
	if (dock) {
		dock->show();
		dock->raise();
	}
	auto *dial = dock ? dock->findChild<QDial *>("macro-parameter-knob") : nullptr;
	for (int i = 0; dial && !dial->isEnabled() && i < 35; ++i)
		QTest::qWait(100);
	check("live_linked_control", loaded && dial && dial->isEnabled() && dial->isVisible());
	QTimer audioTimer;
	uint64_t samples = 0;
	obs_audio_info audioInfo{};
	obs_get_audio_info(&audioInfo);
	const unsigned rate = audioInfo.samples_per_sec;
	QObject::connect(&audioTimer, &QTimer::timeout, &audioTimer, [&] {
		if (!audio || rate < 8000 || rate > 96000)
			return;
		std::array<float, 960> left{}, right{};
		const unsigned frames = rate / 100;
		for (unsigned i = 0; i < frames; ++i) {
			const double t = double(samples + i) / rate;
			const auto mid = float(.15 * std::sin(6.28318530718 * 440 * t));
			const auto side = float(.12 * std::sin(6.28318530718 * 700 * t));
			left[i] = mid + side;
			right[i] = mid - side;
		}
		obs_source_audio packet{};
		packet.data[0] = reinterpret_cast<uint8_t *>(left.data());
		packet.data[1] = reinterpret_cast<uint8_t *>(right.data());
		packet.frames = frames;
		packet.samples_per_sec = rate;
		packet.speakers = SPEAKERS_STEREO;
		packet.format = AUDIO_FORMAT_FLOAT_PLANAR;
		packet.timestamp = os_gettime_ns();
		obs_source_output_audio(audio, &packet);
		samples += frames;
	});
	audioTimer.start(10);
	for (int i = 0; !shaderRendering(shader) && i < 40; ++i)
		QTest::qWait(100);
	check("shader_compiled_and_rendering", shaderRendering(shader));
	if (!fixture.isEmpty()) {
		for (int i = 0; browser && decoy && i < 100 && (pixel(browser)[3] < 200 || pixel(decoy)[3] < 200); ++i)
			QTest::qWait(100);
		check("morph_real_cef_ready", browser && decoy && pixel(browser)[3] > 220 && pixel(decoy)[3] > 220);
	}

	if (loaded && dial && dial->isEnabled()) {
		dial->setFocus();
		QTest::keyClick(dial, Qt::Key_Home);
		QTest::qWait(600);
		const double monoSide = stereoSideFraction(dsp);
		check("minimum_mapping", near(setting(dsp, "width"), 0) &&
						 near(setting(shader, "compose_effect_opacity"), .2) &&
						 near(setting(codec, "wet_mix"), 40));
		dial->setValue(dial->minimum() + (dial->maximum() - dial->minimum()) / 2);
		QTest::qWait(250);
		check("midpoint_curves", near(setting(dsp, "width"), 1) &&
						 near(setting(shader, "compose_effect_opacity"), .5) &&
						 near(setting(codec, "wet_mix"), 30));
		QTest::keyClick(dial, Qt::Key_End);
		QTest::qWait(250);
		QTest::qWait(350);
		const double wideSide = stereoSideFraction(dsp);
		blog(LOG_INFO, "COMPANIONMACRO audio metrics mono=%f wide=%f", monoSide, wideSide);
		check("dsp_real_audio_response", std::isfinite(monoSide) && std::isfinite(wideSide) && monoSide < .03 &&
							 wideSide > monoSide + .25);
		check("maximum_mapping", near(setting(dsp, "width"), 2) &&
						 near(setting(shader, "compose_effect_opacity"), .8) &&
						 near(setting(codec, "wet_mix"), 0));
		auto *morph = main->findChild<QAction *>("timeline-production-morph");
		check("morph_menu", morph != nullptr);
		struct Progress {
			uint32_t version, size;
			uint64_t timestamp, session;
			float progress, eased;
			uint32_t state, duration;
		};
		using Reader = bool (*)(Progress *, uint32_t);
		auto *timeline = obs_get_module("timeline");
		auto reader = timeline ? reinterpret_cast<Reader>(
						 os_dlsym(obs_get_module_lib(timeline), "timeline_morph_progress_v1"))
				       : nullptr;
		Progress frame{};
		check("morph_progress_export", reader != nullptr);
		check("morph_idle_unavailable", reader && !reader(&frame, sizeof(frame)) && !frame.timestamp);
		check("morph_wrong_size_refused", reader && !reader(&frame, sizeof(frame) - 1));

		auto startMorph = [&](int percent, int duration, int browserOpacity = -1,
				      QString destination = "position") {
			if (!morph)
				return false;
			bool accepted = false;
			QTimer::singleShot(0, qApp, [&] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				if (!dialog)
					return;
				auto *target = dialog->findChild<QComboBox *>("morph-target");
				auto *position = dialog->findChild<QSpinBox *>("morph-position");
				auto *time = dialog->findChild<QSpinBox *>("morph-duration");
				auto *curve = dialog->findChild<QComboBox *>("morph-easing");
				auto *buttons = dialog->findChild<QDialogButtonBox *>();
				if (target && target->count() && position && time && curve && buttons) {
					auto *mode = dialog->findChild<QComboBox *>("morph-destination");
					if (destination != "position") {
						if (!mode || mode->findData(destination) < 0) {
							dialog->reject();
							return;
						}
						mode->setCurrentIndex(mode->findData(destination));
					}
					position->setValue(percent);
					time->setValue(duration);
					curve->setCurrentIndex(curve->findData("linear"));
					if (browserOpacity >= 0) {
						auto *bs = dialog->findChild<QComboBox *>("morph-browser");
						auto *op = dialog->findChild<QSpinBox *>("morph-browser-opacity");
						if (!bs || !op ||
						    bs->findData("ffffffff-ffff-ffff-ffff-ffffffffffff") < 0) {
							dialog->reject();
							return;
						}
						bs->setCurrentIndex(
							bs->findData("ffffffff-ffff-ffff-ffff-ffffffffffff"));
						op->setValue(browserOpacity);
					}

					accepted = buttons->button(QDialogButtonBox::Ok)->isEnabled();
					if (accepted)
						buttons->button(QDialogButtonBox::Ok)->click();
					else
						dialog->reject();
				} else
					dialog->reject();
			});
			morph->trigger();
			return accepted;
		};
		// Deliberately diverge the shader from the linked knob's mapping.
		auto *patch = obs_data_create();
		obs_data_set_double(patch, "compose_effect_opacity", .4);
		obs_source_update(shader, patch);
		obs_data_release(patch);
		QTest::qWait(200);
		check("morph_start", startMorph(0, 1600, fixture.isEmpty() ? -1 : 40));
		QTest::qWait(750);
		const auto widthMid = setting(dsp, "width"), opacityMid = setting(shader, "compose_effect_opacity");
		check("morph_shared_midpoint", reader && reader(&frame, sizeof(frame)) && frame.state == 1 &&
						       frame.progress > .35f && frame.progress < .65f &&
						       std::abs(frame.progress - frame.eased) < .001f);
		const auto session = frame.session;
		if (!fixture.isEmpty()) {
			const auto rgba = pixel(browser), other = pixel(decoy);
			blog(LOG_INFO, "MORPH_CEF midpoint rgba=%d,%d,%d,%d decoy alpha=%d", rgba[0], rgba[1], rgba[2],
			     rgba[3], other[3]);
			check("morph_cef_midpoint", rgba[3] > 125 && rgba[3] < 225 && other[3] > 220);
		}

		check("morph_continuous_actual_start", widthMid > .75 && widthMid < 1.4 && opacityMid > .26 &&
							       opacityMid < .36 && setting(codec, "wet_mix") > 12 &&
							       setting(codec, "wet_mix") < 28);
		QTest::qWait(1100);
		check("morph_exact_end", near(setting(dsp, "width"), 0) &&
						 near(setting(shader, "compose_effect_opacity"), .2) &&
						 near(setting(codec, "wet_mix"), 40));
		check("morph_dsp_audio_response", stereoSideFraction(dsp) < .03);
		check("morph_shared_complete", reader && reader(&frame, sizeof(frame)) && frame.state == 2 &&
						       frame.progress == 1 && frame.eased == 1 &&
						       frame.session == session);

		if (!fixture.isEmpty()) {
			const auto rgba = pixel(browser), other = pixel(decoy);
			blog(LOG_INFO, "MORPH_CEF endpoint rgba=%d,%d,%d,%d decoy alpha=%d", rgba[0], rgba[1], rgba[2],
			     rgba[3], other[3]);
			check("morph_cef_endpoint_isolated", rgba[3] > 75 && rgba[3] < 130 && other[3] > 220);
		}
		check("morph_restart", startMorph(100, 1600, fixture.isEmpty() ? -1 : 100));
		QTest::qWait(500);
		patch = obs_data_create();
		obs_data_set_double(patch, "compose_effect_opacity", .33);
		obs_source_update(shader, patch);
		obs_data_release(patch);
		QTest::qWait(200);
		const auto stopped = setting(dsp, "width");
		const auto browserStopped = browser ? pixel(browser)[3] : -1;
		check("morph_shared_abort", reader && reader(&frame, sizeof(frame)) && frame.state == 3 &&
						    frame.progress < 1 && frame.session != session);
		QTest::qWait(900);
		check("morph_manual_takeover", near(setting(dsp, "width"), stopped) &&
						       near(setting(shader, "compose_effect_opacity"), .33) &&
						       stopped < 1.5);
		check("morph_terminal_expires", reader && !reader(&frame, sizeof(frame)) && !frame.timestamp);
		if (!fixture.isEmpty())
			check("morph_cef_abort_holds", browserStopped > 100 && browserStopped < 235 &&
							       std::abs(pixel(browser)[3] - browserStopped) <= 3 &&
							       pixel(decoy)[3] > 220);

		check("morph_loss_start", startMorph(100, 1600));
		QTest::qWait(400);
		obs_source_filter_remove(video, codec);
		QTest::qWait(180);
		const auto lost = setting(dsp, "width");
		QTest::qWait(1200);
		check("morph_lost_target_stops_group", near(setting(dsp, "width"), lost) && lost < 1.7);
		obs_source_filter_add(video, codec);
		QTest::qWait(200);
		// Restore the original maximum before running existing rename/detach
		// checks; their key gestures assume a nonzero, enabled dial.
		for (int i = 0; !dial->isEnabled() && i < 30; ++i)
			QTest::qWait(100);
		QTest::qWait(400);
		check("morph_recover_after_loss", startMorph(100, 500));
		QTest::qWait(800);
		check("morph_recovered_endpoint", near(setting(dsp, "width"), 2) &&
							  near(setting(shader, "compose_effect_opacity"), .8) &&
							  near(setting(codec, "wet_mix"), 0));
		check("morph_operator_stop_start", startMorph(0, 1600));
		QTest::qWait(400);
		morph->trigger();
		const auto manualStop = setting(dsp, "width");
		QTest::qWait(900);
		check("morph_operator_stop",
		      manualStop > .5 && manualStop < 2 && near(setting(dsp, "width"), manualStop));
		// Reset to maximum before the existing Home key gesture.
		check("morph_fixture_restore", startMorph(100, 500));
		QTest::qWait(800);
		obs_source_set_name(shader, "Renamed shader");
		QTest::keyClick(dial, Qt::Key_Home);
		QTest::qWait(250);
		check("rename_retains_binding",
		      near(setting(shader, "compose_effect_opacity"), .2) && near(setting(codec, "wet_mix"), 40));
		obs_source_filter_remove(video, codec);
		QTest::keyClick(dial, Qt::Key_End);
		QTest::qWait(300);
		check("detached_filter_blocks_group",
		      near(setting(dsp, "width"), 0) && near(setting(shader, "compose_effect_opacity"), .2));
		obs_source_filter_add(video, codec);
		for (int i = 0; !dial->isEnabled() && i < 30; ++i)
			QTest::qWait(100);
		QTest::keyClick(dial, Qt::Key_End);
		QTest::qWait(250);
		check("reattached_filter_recovers", near(setting(dsp, "width"), 2) &&
							    near(setting(shader, "compose_effect_opacity"), .8) &&
							    near(setting(codec, "wet_mix"), 0));
		auto set = [&](obs_source_t *source, const char *key, double value) {
			auto *patch = obs_data_create();
			if (std::strcmp(key, "wet_mix") == 0)
				obs_data_set_int(patch, key, int(value));
			else
				obs_data_set_double(patch, key, value);
			obs_source_update(source, patch);
			obs_data_release(patch);
		};
		auto capture = [&](const char *slot, int opacity) {
			bool captured = false;
			QTimer::singleShot(0, qApp, [&] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				if (!dialog)
					return;
				auto *button = dialog->findChild<QPushButton *>(slot);
				auto *bs = dialog->findChild<QComboBox *>("morph-browser");
				auto *op = dialog->findChild<QSpinBox *>("morph-browser-opacity");
				if (button && button->isEnabled()) {
					if (opacity >= 0 && bs && op) {
						bs->setCurrentIndex(
							bs->findData("ffffffff-ffff-ffff-ffff-ffffffffffff"));
						op->setValue(opacity);
					}
					button->click();
					captured = true;
				}
				dialog->reject();
			});
			morph->trigger();
			return captured;
		};
		auto move = [&](float x) {
			if (placement) {
				vec2 v;
				obs_sceneitem_get_pos(placement, &v);
				v.x = x;
				obs_sceneitem_set_pos(placement, &v);
			}
		};
		auto x = [&] {
			vec2 v{};
			if (placement)
				obs_sceneitem_get_pos(placement, &v);
			return placement ? v.x : NAN;
		};
		move(120);
		set(shader, "compose_effect_opacity", .57);
		QTest::qWait(150);
		check("snapshot_capture_a", capture("morph-capture-a", fixture.isEmpty() ? -1 : 30));
		check("snapshot_capture_no_write", near(setting(dsp, "width"), 2) &&
							   near(setting(shader, "compose_effect_opacity"), .57) &&
							   near(setting(codec, "wet_mix"), 0));
		move(-60);
		set(dsp, "width", .7);
		set(shader, "compose_effect_opacity", .31);
		set(codec, "wet_mix", 25);
		QTest::qWait(150);
		check("snapshot_capture_b", capture("morph-capture-b", fixture.isEmpty() ? -1 : 80));
		check("snapshot_recall_a", startMorph(50, 600, -1, "a"));
		QTest::qWait(850);
		check("snapshot_a_independent_values", near(setting(dsp, "width"), 2) &&
							       near(setting(shader, "compose_effect_opacity"), .57) &&
							       near(setting(codec, "wet_mix"), 0));
		check("snapshot_a_native_placement", near(x(), 120));

		auto *directA = dock->findChild<QPushButton *>("macro-morph-a");
		auto *directB = dock->findChild<QPushButton *>("macro-morph-b");
		check("direct_morph_widgets", directA && directB && directA->isEnabled() && directB->isEnabled());

		if (!fixture.isEmpty())
			check("snapshot_a_browser_endpoint",
			      std::abs(pixel(browser)[3] - 76) <= 4 && pixel(decoy)[3] > 220);
		check("snapshot_recall_b", startMorph(50, 600, -1, "b"));
		QTest::qWait(850);
		check("snapshot_b_independent_values", near(setting(dsp, "width"), .7) &&
							       near(setting(shader, "compose_effect_opacity"), .31) &&
							       near(setting(codec, "wet_mix"), 25));
		check("snapshot_b_native_placement", near(x(), -60));

		if (directA)
			QTest::mouseClick(directA, Qt::LeftButton);
		QTest::qWait(850);
		check("direct_morph_a", near(setting(dsp, "width"), 2) &&
		      near(setting(shader, "compose_effect_opacity"), .57) &&
		      near(setting(codec, "wet_mix"), 0) && near(x(), 120));
		if (directB)
			QTest::mouseClick(directB, Qt::LeftButton);
		QTest::qWait(850);
		check("direct_morph_b", near(setting(dsp, "width"), .7) &&
		      near(setting(shader, "compose_effect_opacity"), .31) &&
		      near(setting(codec, "wet_mix"), 25) && near(x(), -60));
		QWidget *held = nullptr, *latched = nullptr;
		for (auto *w : dock->findChildren<QWidget *>()) {
			const auto id = w->property("macro-control-id").toString();
			if (id == "held-filter")
				held = w;
			else if (id == "latched-filter")
				latched = w;
		}
		obs_source_set_enabled(dsp, true);
		if (held)
			QTest::mousePress(held, Qt::LeftButton);
		check("native_hold_applied", held && !obs_source_enabled(dsp));
		if (held)
			QTest::mouseRelease(held, Qt::LeftButton, Qt::NoModifier, QPoint(-5, -5));
		check("native_hold_restored", held && obs_source_enabled(dsp));
		if (latched)
			QTest::mouseClick(latched, Qt::LeftButton);
		const bool toggled = !obs_source_enabled(dsp);
		if (latched)
			QTest::mouseClick(latched, Qt::LeftButton);
		check("native_latch_toggles", latched && toggled && obs_source_enabled(dsp));

		if (!fixture.isEmpty())
			check("snapshot_b_browser_endpoint",
			      std::abs(pixel(browser)[3] - 204) <= 4 && pixel(decoy)[3] > 220);
		obs_source_filter_remove(video, codec);
		QTest::qWait(150);
		check("snapshot_missing_target_no_write", !startMorph(50, 600, -1, "a") &&
								  near(setting(dsp, "width"), .7) &&
								  near(setting(shader, "compose_effect_opacity"), .31));
		obs_source_filter_add(video, codec);
		QTest::qWait(150);
		// Verify persistent storage, then simulate an unreadable saved look
		// within the isolated profile. Explicit capture must not overwrite it.
		QDir dir(QDir::homePath() + "/.config/obs-studio/plugin_config/timeline/production-morph-snapshots");
		const auto files = dir.entryList({"*-a.json"}, QDir::Files);
		QFile file(files.size() == 1 ? dir.filePath(files.first()) : QString());
		QByteArray original;
		if (file.open(QIODevice::ReadOnly)) {
			original = file.readAll();
			file.close();
		}
		check("snapshot_files_persisted",
		      !original.isEmpty() && dir.entryList({"*-b.json"}, QDir::Files).size() == 1);
		const QByteArray corrupt = "{invalid snapshot";
		bool wrote = false;
		if (!original.isEmpty() && file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			wrote = file.write(corrupt) == corrupt.size();
			file.close();
		}
		check("snapshot_corrupt_recall_refused",
		      wrote && !startMorph(50, 600, -1, "a") && near(setting(dsp, "width"), .7) && near(x(), -60));
		capture("morph-capture-a", -1);
		QByteArray after;
		if (file.open(QIODevice::ReadOnly)) {
			after = file.readAll();
			file.close();
		}
		check("snapshot_corrupt_file_preserved", wrote && after == corrupt);
		if (wrote && file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			file.write(original);
			file.close();
		}
	} else {
		for (const auto *name :
		     {"minimum_mapping", "midpoint_curves", "maximum_mapping", "rename_retains_binding",
		      "detached_filter_blocks_group", "reattached_filter_recovers"})
			check(name, false);
		check("dsp_real_audio_response", false);
	}
	audioTimer.stop();
	for (auto *source : {dsp, shader, codec, audio, video, browser, decoy})
		if (source)
			obs_source_release(source);
	obs_source_release(sceneSource);
	blog(LOG_INFO, "COMPANIONMACRO failures=%d", failures);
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
	audioInfo.id = "companion_macro_audio";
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
