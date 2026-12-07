#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QDial>
#include <QTest>
#include <QTimer>
#include <cmath>
#include <array>
#include <util/platform.h>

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
	auto *scene = obs_scene_create("Companion instrument verification");
	if (audio)
		obs_scene_add(scene, audio);
	if (video)
		obs_scene_add(scene, video);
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
	} else {
		for (const auto *name :
		     {"minimum_mapping", "midpoint_curves", "maximum_mapping", "rename_retains_binding",
		      "detached_filter_blocks_group", "reattached_filter_recovers"})
			check(name, false);
		check("dsp_real_audio_response", false);
	}
	audioTimer.stop();
	for (auto *source : {dsp, shader, codec, audio, video})
		if (source)
			obs_source_release(source);
	obs_scene_release(scene);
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
