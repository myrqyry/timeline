#include "../../src/shared-synapse/morph_progress_v1.hpp"
#include <obs-module.h>
#include <util/platform.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QTimer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>
#include <functional>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <cmath>
#include <QFile>
#include <QDir>
#include <QJsonArray>
#include <obs-audio-controls.h>

OBS_DECLARE_MODULE()
static void check(const char *name, bool pass)
{
	blog(pass ? LOG_INFO : LOG_ERROR, "CHATTRIG %s=%d", name, pass);
}
static void emitChat(const QString &id, const QString &channel = "room", const QString &user = "123",
		     const QString &origin = "live", const QString &command = "!hide", const QString &username = {})
{
	auto now = QDateTime::currentMSecsSinceEpoch();
	QJsonObject identity{{"id", user}, {"platform", "twitch"}, {"username", username}};
	QJsonObject message{{"id", id},         {"platform", "twitch"}, {"channelName", channel},
			    {"user", identity}, {"text", command},      {"timestamp", now}};
	QJsonObject event{{"type", "message"}, {"platform", "twitch"}, {"channelName", channel}, {"origin", origin},
			  {"id", id},          {"user", identity},     {"message", message},     {"timestamp", now}};
	auto bytes = QJsonDocument(event).toJson(QJsonDocument::Compact);
	calldata_t data;
	calldata_init(&data);
	calldata_set_int(&data, "sequence", 1);
	calldata_set_string(&data, "type", "message");
	calldata_set_string(&data, "platform", "twitch");
	calldata_set_string(&data, "channel", qPrintable(channel));
	calldata_set_string(&data, "json", bytes.constData());
	signal_handler_signal(obs_get_signal_handler(), "chatterino7_chat_event_v1", &data);
	calldata_free(&data);
}
static obs_hotkey_id automationHotkey(int slot)
{
	struct Search {
		QByteArray name;
		obs_hotkey_id id = OBS_INVALID_HOTKEY_ID;
	} search{QString("Timeline.Automation.%1").arg(slot).toUtf8()};
	obs_enum_hotkeys(
		[](void *data, obs_hotkey_id id, obs_hotkey_t *key) {
			auto &s = *static_cast<Search *>(data);
			if (s.name == obs_hotkey_get_name(key)) {
				s.id = id;
				return false;
			}
			return true;
		},
		&search);
	return search.id;
}
static void pressAutomation(int slot)
{
	const auto id = automationHotkey(slot);
	if (id != OBS_INVALID_HOTKEY_ID) {
		obs_hotkey_trigger_routed_callback(id, true);
		obs_hotkey_trigger_routed_callback(id, false);
	}
}
static void emitReward(const QString &platform, const QString &id, const QString &reward,
		       const QString &channel = "room", const QString &origin = "live",
		       const QString &status = "unfulfilled", qint64 age = 0, const QString &redemption = {},
		       bool automatic = false, const QString &viewer = "viewer-7", const QString &username = "viewer")
{
	QJsonObject rewardData{{"id", reward}, {"title", "Same reward title"}, {"cost", 100}};
	if (automatic)
		rewardData["kind"] = "automatic";
	QJsonObject data{{"redemptionId", redemption.isEmpty() ? id : redemption}, {"reward", rewardData}};
	if (platform == "twitch") {
		data["status"] = status;
		data["source"] = "twitch-eventsub";
	} else {
		data["userInput"] = "!hide";
	}
	const QJsonObject event{{"type", "reward-redemption"},
				{"platform", platform},
				{"channelName", channel},
				{"origin", origin},
				{"id", id},
				{"timestamp", QDateTime::currentMSecsSinceEpoch() - age},
				{"user",
				 QJsonObject{{"platform", platform}, {"id", viewer}, {"username", username}}},
				{"data", data}};
	auto bytes = QJsonDocument(event).toJson(QJsonDocument::Compact);
	calldata_t cd;
	calldata_init(&cd);
	calldata_set_int(&cd, "sequence", 1);
	calldata_set_string(&cd, "type", "reward-redemption");
	calldata_set_string(&cd, "platform", qPrintable(platform));
	calldata_set_string(&cd, "channel", qPrintable(channel));
	calldata_set_string(&cd, "json", bytes.constData());
	signal_handler_signal(obs_get_signal_handler(), "chatterino7_chat_event_v1", &cd);
	calldata_free(&cd);
}
static bool inspectAutomationTrace(QMainWindow *main, const QStringList &expected)
{
	auto *menu = main->findChild<QAction *>("timeline-automation-inspector");
	if (!menu)
		return false;
	menu->trigger();
	auto *dialog = main->findChild<QDialog *>("timeline-automation-inspector-dialog");
	auto *snapshot = dialog ? dialog->findChild<QPlainTextEdit *>("timeline-automation-inspector-snapshot") : nullptr;
	bool ok = dialog && !dialog->isModal() && snapshot && snapshot->isReadOnly();
	if (snapshot) {
		const auto text = snapshot->toPlainText();
		for (const auto &entry : expected)
			ok &= text.contains(entry);
		ok &= !text.contains("alice2") && !text.contains("!points") && !text.contains("reward-points");
	}
	if (dialog)
		dialog->close();
	return ok;
}
static void viewerCounterProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	const bool restart = qEnvironmentVariableIsSet("VIEWER_COUNTER_RESTART");
	check("viewer_menu", menu != nullptr);
	if (!menu) {
		main->close();
		return;
	}
	auto inspect = [&](const QString &expected) {
		bool ok = false;
		QObject context;
		QTimer::singleShot(100, &context, [&] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *group = dialog ? dialog->findChild<QComboBox *>("automation-viewer-ranking-group") : nullptr;
			auto *button = dialog ? dialog->findChild<QPushButton *>("automation-viewer-ranking-toggle") : nullptr;
			auto *snapshot = dialog ? dialog->findChild<QPlainTextEdit *>("automation-viewer-ranking") : nullptr;
			if (group && button && snapshot && group->findData("twitch/room/points") >= 0) {
				button->click();
				group->setCurrentIndex(group->findData("twitch/room/points"));
				ok = snapshot->isVisible() && snapshot->isReadOnly() && snapshot->toPlainText() == expected;
			}
			if (dialog)
				dialog->reject();
		});
		menu->trigger();
		return ok;
	};
	if (!restart) {
		bool configured = false;
		QObject context;
		QTimer::singleShot(100, &context, [&] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
			auto *trigger = dialog ? dialog->findChild<QComboBox *>("chat-trigger-source") : nullptr;
			configured = kind && trigger && kind->findData("viewer-counter") >= 0;
			check("viewer_editor", configured);
			if (!configured) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto configure = [&](bool reward) {
				trigger->setCurrentIndex(trigger->findData(reward ? "reward" : "chat"));
				kind->setCurrentIndex(kind->findData("viewer-counter"));
				dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
				dialog->findChild<QLineEdit *>("chat-trigger-command")->setText("!points");
				dialog->findChild<QLineEdit *>("chat-trigger-reward-id")->setText("reward-points");
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dialog->findChild<QLineEdit *>("chat-trigger-variable")->setText("points");
				auto *op = dialog->findChild<QComboBox *>("chat-trigger-variable-op");
				op->setCurrentIndex(op->findData("add"));
				dialog->findChild<QSpinBox *>("chat-trigger-variable-value")->setValue(reward ? 5 : 2);
			};
			configure(false);
			check("viewer_any_identity_only", !dialog->findChild<QLineEdit *>("chat-trigger-user")->isVisible() && !dialog->findChild<QLineEdit *>("chat-trigger-user")->isEnabled());
			dialog->findChild<QPushButton *>("chat-trigger-add")->click();
			configure(true);
			QTimer::singleShot(1200, dialog, [dialog] { dialog->reject(); });
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
		if (!configured) {
			main->close();
			return;
		}
		// One GUI turn: different actors and repeated unique events must all count.
		emitChat("v1", "room", "7", "live", "!points", "alice");
		emitChat("v2", "room", "8", "live", "!points", "bob");
		emitChat("v3", "room", "7", "live", "!points", "alice2");
		emitChat("v3", "room", "7", "live", "!points", "alice2");
		emitChat("v4", "room", "", "live", "!points", "invalid");
		emitChat("v5", "room", "7", "replay", "!points", "alice2");
		emitChat("v6", "elsewhere", "7", "live", "!points", "alice2");
		emitReward("twitch", "v7", "reward-points", "room", "live", "unfulfilled", 0, {}, false, "8", "bob");
		emitReward("twitch", "v7", "reward-points", "room", "live", "fulfilled", 0, {}, false, "8", "bob");
		QCoreApplication::processEvents();
		check("viewer_burst_dedup_isolation", inspect("bob [8] = 7\nalice2 [7] = 4") &&
		      inspectAutomationTrace(main, {"Social events received: 9", "Duplicate event: 2",
		                                   "No matching rule: 2", "Non-live event: 1", "Viewer updates applied: 4"}));
		// Editing invalidates queued work, even if it is admitted just before open.
		emitChat("v8", "room", "7", "live", "!points", "alice2");
		check("viewer_edit_cancels_pending", inspect("bob [8] = 7\nalice2 [7] = 4"));
	} else {
		check("viewer_restart_snapshot", inspect("bob [8] = 7\nalice2 [7] = 4"));
		emitChat("after-restart", "room", "7", "live", "!points", "alice3");
		QCoreApplication::processEvents();
		check("viewer_restart_rule", inspect("bob [8] = 7\nalice3 [7] = 6"));
	}
	obs_frontend_save();
	main->close();
}

static void rewardProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("REWARD_RESTART");
	auto *source = restart ? obs_get_source_by_name("Reward probe source")
			       : obs_source_create("color_source_v3", "Reward probe source", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Reward probe scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Reward probe scene");
	auto *item = scene && source
			     ? (restart ? obs_scene_find_sceneitem_by_id(scene, 1) : obs_scene_add(scene, source))
			     : nullptr;
	auto *other = scene && source
			      ? (restart ? obs_scene_find_sceneitem_by_id(scene, 2) : obs_scene_add(scene, source))
			      : nullptr;
	check("reward_fixture", item && other);
	if (!item || !other) {
		main->close();
		return;
	}
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	if (!menu) {
		check("reward_menu", false);
		main->close();
		return;
	}
	auto finish = [=] {
		obs_frontend_save();
		if (restart)
			obs_source_release(sceneSource);
		else
			obs_scene_release(scene);
		obs_source_release(source);
		main->close();
	};
	obs_sceneitem_set_visible(item, true);
	obs_sceneitem_set_visible(other, true);
	if (restart) {
		emitReward("twitch", "restart-reward", "reward-a");
		QCoreApplication::processEvents();
		check("reward_rule_persisted", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		finish();
		return;
	}
	auto target = [=](obs_sceneitem_t *i) {
		return QString("scene-item:v1:%1:%2:%3")
			.arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
			.arg(obs_sceneitem_get_id(i))
			.arg(QString::fromUtf8(obs_source_get_uuid(source)));
	};
	QTimer::singleShot(100, main, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *trigger = dialog ? dialog->findChild<QComboBox *>("chat-trigger-source") : nullptr;
		auto *reward = dialog ? dialog->findChild<QLineEdit *>("chat-trigger-reward-id") : nullptr;
		auto *provider = dialog ? dialog->findChild<QComboBox *>("chat-trigger-platform") : nullptr;
		bool found = trigger && reward && provider && trigger->findData("reward") >= 0;
		check("reward_editor", found);
		if (!found) {
			if (dialog)
				dialog->reject();
			return;
		}
		auto configure = [&](const QString &platform, const QString &id, obs_sceneitem_t *i) {
			trigger->setCurrentIndex(trigger->findData("reward"));
			provider->setCurrentIndex(provider->findData(platform));
			reward->setText(id);
			dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
			dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
			auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
			box->setCurrentIndex(box->findData(target(i)));
		};
		configure("twitch", "reward-a", item);
		dialog->findChild<QPushButton *>("chat-trigger-add")->click();
		configure("kick", "reward-b", other);
		dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	emitReward("twitch", "wrong", "reward-b");
	emitReward("twitch", "wrong-room", "reward-a", "elsewhere");
	emitReward("twitch", "replayed", "reward-a", "room", "replay");
	emitReward("twitch", "cancelled", "reward-a", "room", "live", "canceled");
	emitReward("twitch", "old", "reward-a", "room", "live", "unfulfilled", 40000);
	emitReward("twitch", "mismatch", "reward-a", "room", "live", "unfulfilled", 0, "other-id");
	emitReward("twitch", "", "reward-a");
	emitReward("twitch", "missing-reward", "");
	emitReward("twitch", "automatic", "reward-a", "room", "live", "unfulfilled", 0, {}, true);
	emitReward("twitch", "future", "reward-a", "room", "live", "unfulfilled", -10000);
	QCoreApplication::processEvents();
	check("invalid_rewards_refused", obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
	emitReward("twitch", "valid-a", "reward-a");
	check("reward_not_inline", obs_sceneitem_visible(item));
	QCoreApplication::processEvents();
	check("twitch_reward", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
	emitReward("kick", "valid-a", "reward-b");
	QCoreApplication::processEvents();
	check("kick_reward", !obs_sceneitem_visible(other));
	obs_sceneitem_set_visible(item, true);
	QTimer::singleShot(1250, main, [=] {
		emitReward("twitch", "valid-a", "reward-a");
		QCoreApplication::processEvents();
		check("reward_duplicate_refused", obs_sceneitem_visible(item));
		emitReward("twitch", "valid-new", "reward-a");
		QCoreApplication::processEvents();
		check("fresh_reward", !obs_sceneitem_visible(item));
		finish();
	});
}
static void mediaEventProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("MEDIA_EVENT_RESTART");
	const auto streamingUrl = qEnvironmentVariable("STREAMING_MEDIA_PROBE_URL");
	const bool streaming = !streamingUrl.isEmpty();
	auto *sceneSource = restart ? obs_get_source_by_name("Media event probe scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Media event probe scene");
	auto *marker = restart ? obs_get_source_by_name("Media event marker")
				: obs_source_create("color_source_v3", "Media event marker", nullptr, nullptr);
	auto *settings = obs_data_create();
	obs_data_set_bool(settings, "is_local_file", true);
	obs_data_set_string(settings, "local_file", qPrintable(QDir::home().filePath("clip.mkv")));
	obs_data_set_bool(settings, "looping", false);
	obs_data_set_bool(settings, "restart_on_activate", false);
	obs_data_set_bool(settings, "close_when_inactive", false);
	auto *media = restart ? obs_get_source_by_name("Renamed media event source")
			      : obs_source_create(streaming ? "streaming_media_youtube" : "ffmpeg_source",
						  "Media event source", streaming ? nullptr : settings, nullptr);
	auto *unrelated = obs_source_create("ffmpeg_source", "Unrelated event source", settings, nullptr);
	obs_data_release(settings);
	auto *started = scene && marker ? (restart ? obs_scene_find_sceneitem_by_id(scene, 1) : obs_scene_add(scene, marker)) : nullptr;
	auto *ended = scene && marker ? (restart ? obs_scene_find_sceneitem_by_id(scene, 2) : obs_scene_add(scene, marker)) : nullptr;
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	const bool fixture = scene && marker && media && unrelated && started && ended && menu;
	check("media_fixture", fixture);
	if (!fixture) {
		main->close();
		return;
	}
	if (!restart)
		obs_scene_add(scene, media);
	obs_frontend_set_current_scene(obs_scene_get_source(scene));
	obs_source_media_stop(media);
	auto finish = [=] {
		obs_frontend_save();
		obs_source_release(unrelated);
		obs_source_release(media);
		obs_source_release(marker);
		if (restart)
			obs_source_release(sceneSource);
		else
			obs_scene_release(scene);
		main->close();
	};
	auto showMarkers = [=] {
		obs_sceneitem_set_visible(started, true);
		obs_sceneitem_set_visible(ended, true);
	};
	showMarkers();
	bool editorOk = restart;
	if (!restart) {
		auto target = [=](obs_sceneitem_t *item) {
			return QString("scene-item:v1:%1:%2:%3")
				.arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
				.arg(obs_sceneitem_get_id(item))
				.arg(QString::fromUtf8(obs_source_get_uuid(marker)));
		};
		QObject editContext;
		QTimer::singleShot(100, &editContext, [&] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *trigger = dialog ? dialog->findChild<QComboBox *>("chat-trigger-source") : nullptr;
			auto *sourceBox = dialog ? dialog->findChild<QComboBox *>("automation-media-source") : nullptr;
			auto *eventBox = dialog ? dialog->findChild<QComboBox *>("automation-media-event") : nullptr;
			const auto uuid = QString::fromUtf8(obs_source_get_uuid(media));
			editorOk = trigger && sourceBox && eventBox && trigger->findData("media") >= 0 &&
				   sourceBox->findData(uuid) >= 0 && sourceBox->findData(QString::fromUtf8(obs_source_get_uuid(marker))) < 0 &&
				   eventBox->findData("media-started") >= 0 && eventBox->findData("media-ended") >= 0;
			check("media_editor", editorOk);
			if (!editorOk) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto configure = [&](const char *event, obs_sceneitem_t *item) {
				trigger->setCurrentIndex(trigger->findData("media"));
				sourceBox->setCurrentIndex(sourceBox->findData(uuid));
				eventBox->setCurrentIndex(eventBox->findData(event));
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
				box->setCurrentIndex(box->findData(target(item)));
			};
			configure("media-started", started);
			dialog->findChild<QPushButton *>("chat-trigger-add")->click();
			configure("media-ended", ended);
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
		if (!editorOk) {
			finish();
			return;
		}
		obs_source_set_name(media, "Renamed media event source");
	}
	if (streaming) {
		// Real public-provider playback; no synthetic media lifecycle events.
		auto wait = [](int ms, const std::function<bool()> &predicate) {
			QElapsedTimer clock;
			clock.start();
			while (clock.elapsed() < ms) {
				QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
				if (predicate())
					return true;
				QThread::msleep(20);
			}
			return false;
		};
		auto *patch = obs_data_create();
		obs_data_set_string(patch, "url", qPrintable(streamingUrl));
		obs_data_set_bool(patch, "auto_advance", false);
		obs_data_set_bool(patch, "auto_recover", false);
		obs_source_update(media, patch);
		obs_data_release(patch);
		obs_source_media_restart(media);
		auto playing = [=] {
			return obs_source_media_get_state(media) == OBS_MEDIA_STATE_PLAYING &&
			       obs_source_media_get_time(media) > 500 && obs_source_get_width(media) > 0 &&
			       !obs_sceneitem_visible(started) && obs_sceneitem_visible(ended);
		};
		const bool first = wait(75000, playing);
		check("streaming_native_start", first);
		if (!first) {
			finish();
			return;
		}
		obs_source_media_stop(media);
		const bool stopped = wait(5000, [=] {
			return obs_source_media_get_state(media) == OBS_MEDIA_STATE_STOPPED;
		});
		wait(1300, [] { return false; });
		check("streaming_manual_stop_not_completion", stopped && obs_sceneitem_visible(ended));
		showMarkers();
		obs_source_media_restart(media);
		const bool replay = wait(75000, playing);
		check("streaming_native_restart", replay);
		const auto duration = obs_source_media_get_duration(media);
		if (!replay || duration <= 10000) {
			check("streaming_native_end", false);
			finish();
			return;
		}
		const auto nextUrl = qEnvironmentVariable("STREAMING_MEDIA_PROBE_NEXT");
		if (!nextUrl.isEmpty()) {
			auto *queue = obs_data_create();
			obs_data_set_bool(queue, "auto_advance", true);
			obs_data_set_string(queue, "queue", QJsonDocument(QJsonArray{nextUrl}).toJson(QJsonDocument::Compact).constData());
			obs_source_update(media, queue);
			obs_data_release(queue);
		}
		obs_source_media_set_time(media, duration - 8000);
		const bool sought = wait(30000, [=] {
			return obs_source_media_get_time(media) >= duration - 7500 &&
			       obs_source_media_get_state(media) == OBS_MEDIA_STATE_PLAYING;
		});
		check("streaming_near_end_playback", sought);
		if (!nextUrl.isEmpty()) {
			const bool advanced = wait(75000, [=] {
				auto *settings = obs_source_get_settings(media);
				const bool next = QString::fromUtf8(obs_data_get_string(settings, "url")) == nextUrl &&
						  QJsonDocument::fromJson(obs_data_get_string(settings, "queue")).array().isEmpty();
				obs_data_release(settings);
				return next && obs_source_media_get_state(media) == OBS_MEDIA_STATE_PLAYING &&
				       obs_source_media_get_time(media) > 500;
			});
			check("streaming_auto_advanced", advanced);
			check("streaming_auto_advance_completion", !obs_sceneitem_visible(ended));
			finish();
			return;
		}
		const bool completed = wait(30000, [=] {
			return obs_source_media_get_state(media) == OBS_MEDIA_STATE_ENDED &&
			       !obs_sceneitem_visible(ended);
		});
		check("streaming_native_end", completed);
		finish();
		return;
	}
	QTimer::singleShot(1100, main, [=] {
		showMarkers();
		// Unrelated sources and a stopped selected source must not qualify.
		obs_source_media_started(unrelated);
		obs_source_media_ended(unrelated);
		obs_source_media_ended(media);
		QTimer::singleShot(250, main, [=] {
			check("media_no_false_action", obs_sceneitem_visible(started) && obs_sceneitem_visible(ended));
			obs_source_media_restart(media);
			QTimer::singleShot(1200, main, [=] {
				check("media_actual_started", !obs_sceneitem_visible(started) && obs_sceneitem_visible(ended));
				QTimer::singleShot(3900, main, [=] {
					check("media_actual_ended", !obs_sceneitem_visible(started) && !obs_sceneitem_visible(ended));
					if (restart) {
						finish();
						return;
					}
					showMarkers();
					obs_source_media_restart(media);
					QTimer::singleShot(800, main, [=] {
						obs_source_media_stop(media);
						QTimer::singleShot(900, main, [=] {
							check("media_manual_stop_not_completion", obs_sceneitem_visible(ended));
							showMarkers();
							QTimer::singleShot(100, main, [=] {
								auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
								if (!dialog) {
									check("media_edit_suspended", false);
									return;
								}
								obs_source_media_restart(media);
								QTimer::singleShot(5200, dialog, [=] {
									check("media_edit_suspended", obs_sceneitem_visible(started) && obs_sceneitem_visible(ended));
									dialog->reject();
								});
							});
							menu->trigger();
							QCoreApplication::processEvents();
							check("media_no_catchup", obs_sceneitem_visible(started) && obs_sceneitem_visible(ended));
							finish();
						});
					});
				});
			});
		});
	});
}
static void lifecycleProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("LIFECYCLE_RESTART");
	auto *source = restart ? obs_get_source_by_name("Lifecycle probe source")
			       : obs_source_create("color_source_v3", "Lifecycle probe source", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Lifecycle probe scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Lifecycle probe scene");
	auto *item = scene && source
			     ? (restart ? obs_scene_find_sceneitem_by_id(scene, 1) : obs_scene_add(scene, source))
			     : nullptr;
	auto *other = scene && source
			      ? (restart ? obs_scene_find_sceneitem_by_id(scene, 2) : obs_scene_add(scene, source))
			      : nullptr;
	check("lifecycle_fixture", item && other);
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	if (!item || !other || !menu) {
		main->close();
		return;
	}
	obs_sceneitem_set_visible(item, true);
	obs_sceneitem_set_visible(other, true);
	if (!restart) {
		auto target = [=](obs_sceneitem_t *i) {
			return QString("scene-item:v1:%1:%2:%3")
				.arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
				.arg(obs_sceneitem_get_id(i))
				.arg(QString::fromUtf8(obs_source_get_uuid(source)));
		};
		QTimer::singleShot(100, main, [=] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *trigger = dialog ? dialog->findChild<QComboBox *>("chat-trigger-source") : nullptr;
			auto *event = dialog ? dialog->findChild<QComboBox *>("chat-trigger-lifecycle-event") : nullptr;
			const bool found = trigger && event && trigger->findData("lifecycle") >= 0 &&
					   event->findData("recording-started") >= 0 &&
					   event->findData("recording-stopped") >= 0;
			check("lifecycle_editor", found);
			if (!found) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto configure = [&](const char *name, obs_sceneitem_t *i) {
				trigger->setCurrentIndex(trigger->findData("lifecycle"));
				event->setCurrentIndex(event->findData(name));
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
				box->setCurrentIndex(box->findData(target(i)));
			};
			configure("recording-started", item);
			dialog->findChild<QPushButton *>("chat-trigger-add")->click();
			configure("recording-stopped", other);
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
	}
	check("lifecycle_no_initial_action", obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
	auto finish = [=] {
		obs_frontend_save();
		if (restart)
			obs_source_release(sceneSource);
		else
			obs_scene_release(scene);
		obs_source_release(source);
		main->close();
	};
	// Record locally in the disposable OBS home; never start a network stream.
	obs_frontend_recording_start();
	QTimer::singleShot(3000, main, [=] {
		check("recording_active", obs_frontend_recording_active());
		check("recording_started_action", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		obs_frontend_recording_stop();
		QTimer::singleShot(3000, main, [=] {
			check("recording_inactive", !obs_frontend_recording_active());
			check("recording_stopped_action",
			      !obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
			if (!restart) {
				obs_sceneitem_set_visible(item, true);
				obs_sceneitem_set_visible(other, true);
				QTimer::singleShot(100, main, [=] {
					auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
					if (!dialog) {
						check("lifecycle_edit_start", false);
						return;
					}
					obs_frontend_recording_start();
					QTimer::singleShot(2500, dialog, [=] {
						check("lifecycle_edit_start", obs_frontend_recording_active() &&
										      obs_sceneitem_visible(item) &&
										      obs_sceneitem_visible(other));
						obs_frontend_recording_stop();
						QTimer::singleShot(2500, dialog, [=] {
							check("lifecycle_edit_stop",
							      !obs_frontend_recording_active() &&
								      obs_sceneitem_visible(item) &&
								      obs_sceneitem_visible(other));
							dialog->reject();
						});
					});
				});
				menu->trigger();
				QCoreApplication::processEvents();
				check("lifecycle_no_catchup",
				      obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
			}
			finish();
		});
	});
}
static void sequenceTailProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("TAIL_RESTART");
	const bool recovery = qEnvironmentVariableIsSet("RECOVERY_PROBE");
	auto *source = restart ? obs_get_source_by_name("Tail target")
			       : obs_source_create("color_source_v3", "Tail target", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Tail scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Tail scene");
	auto *item = scene && source
			     ? (restart ? obs_scene_find_sceneitem_by_id(scene, 1) : obs_scene_add(scene, source))
			     : nullptr;
	auto *other = scene && source
			      ? (restart ? obs_scene_find_sceneitem_by_id(scene, 2) : obs_scene_add(scene, source))
			      : nullptr;
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("tail_fixture", item && other && menu);
	if (!item || !other || !menu) {
		main->close();
		return;
	}
	auto target = [=](obs_sceneitem_t *i) {
		return QString("scene-item:v1:%1:%2:%3")
			.arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
			.arg(obs_sceneitem_get_id(i))
			.arg(QString::fromUtf8(obs_source_get_uuid(source)));
	};
	auto *filter = restart ? obs_source_get_filter_by_name(source, "Completion filter")
			       : obs_source_create_private("color_filter_v2", "Completion filter", nullptr);
	check("tail_checked_filter_fixture", filter != nullptr);
	if (!filter) {
		main->close();
		return;
	}
	if (!restart)
		obs_source_filter_add(source, filter);
	auto finish = [=] {
		obs_source_release(filter);
		obs_frontend_save();
		if (restart)
			obs_source_release(sceneSource);
		else
			obs_scene_release(scene);
		obs_source_release(source);
		main->close();
	};
	obs_sceneitem_set_visible(item, true);
	obs_sceneitem_set_visible(other, true);
	if (restart) {
		emitChat("tail-restart", "room", "123", "live", "!tail");
		QTimer::singleShot(400, main, [=] {
			check("tail_restart_wait", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
			QTimer::singleShot(1400, main, [=] {
				check("tail_restart_complete",
				      !obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
				obs_sceneitem_set_visible(item, true);
				obs_sceneitem_set_visible(other, true);
				const auto path = QDir::home().filePath("tail-sequence.json");
				QFile originalFile(path);
				const auto original = originalFile.open(QIODevice::ReadOnly) ? originalFile.readAll()
											     : QByteArray{};
				originalFile.close();
				auto *late = obs_scene_add(scene, source);
				QFile changed(path);
				const QJsonArray cues{
					QJsonObject{{"id", "first"}, {"time", 0}, {"type", 5}, {"data", target(item)}},
					QJsonObject{{"id", "late"}, {"time", 850}, {"type", 5}, {"data", target(late)}}};
				check("tail_failed_cue_fixture",
				      late && !original.isEmpty() &&
					      changed.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
					      changed.write(QJsonDocument(QJsonObject{{"events", cues},
										      {"settings",
										       QJsonObject{{"loop", false},
												   {"endTime", 1.2}}}})
								    .toJson()) > 0);
				changed.close();
				emitChat("tail-failed-cue", "room", "123", "live", "!tail");
				QTimer::singleShot(350, main, [=] {
					check("tail_failed_cue_started",
					      !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
					obs_sceneitem_remove(late);
					QTimer::singleShot(1400, main, [=] {
						check("tail_failed_cue_suppressed", obs_sceneitem_visible(other));
						if (recovery)
							check("recovery_failure_only",
							      obs_sceneitem_visible(item) &&
								      obs_sceneitem_visible(other));
						QFile restore(path);
						check("tail_restore_document",
						      restore.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
							      restore.write(original) == original.size());
						restore.close();
						obs_sceneitem_set_visible(item, true);
						obs_sceneitem_set_visible(other, true);
						emitChat("tail-removed-midplay", "room", "123", "live", "!tail");
						QTimer::singleShot(400, main, [=] {
							check("tail_stale_started", !obs_sceneitem_visible(item));
							obs_sceneitem_remove(other);
							auto *replacement = obs_scene_add(scene, source);
							check("tail_replacement_fixture", replacement != nullptr);
							QTimer::singleShot(1400, main, [=] {
								check("tail_stale_replacement_untouched",
								      replacement &&
									      obs_sceneitem_visible(replacement));
								obs_sceneitem_set_visible(item, true);
								emitChat("tail-removed-before-start", "room", "123",
									 "live", "!tail");
								QTimer::singleShot(400, main, [=] {
									check("tail_stale_preflight",
									      obs_sceneitem_visible(item));
									finish();
								});
							});
						});
					});
				});
			});
		});
		return;
	}
	const auto path = QDir::home().filePath("tail-sequence.json");
	QFile file(path);
	const auto ramp = QString::fromUtf8(QJsonDocument(QJsonObject{{"version", 2},
								      {"sourceUuid", target(other)},
								      {"filterUuid", ""},
								      {"domain", "transform"},
								      {"key", "rotation"},
								      {"type", "float"},
								      {"value", 0},
								      {"endValue", 60},
								      {"easing", "linear"}})
						    .toJson(QJsonDocument::Compact));
	const auto width = QString::fromUtf8(
		QJsonDocument(QJsonObject{{"version", 1},
					  {"sourceUuid", QString::fromUtf8(obs_source_get_uuid(source))},
					  {"filterUuid", ""},
					  {"domain", ""},
					  {"key", "width"},
					  {"type", "int"},
					  {"value", 640}})
			.toJson(QJsonDocument::Compact));
	const auto filterKey = QString("filter:v1:%1:%2")
				       .arg(QString::fromUtf8(obs_source_get_uuid(source)),
					    QString::fromUtf8(obs_source_get_uuid(filter)));
	const QJsonArray events{
		QJsonObject{{"id", "first"},
			    {"time", 0},
			    {"type", 5},
			    {"data", target(item)},
			    {"hasDuration", true},
			    {"duration", 1000},
			    {"endAction", "hide"}},
		QJsonObject{{"id", "rotation"},
			    {"time", 0},
			    {"type", 14},
			    {"data", ramp},
			    {"hasDuration", true},
			    {"duration", 800}},
		QJsonObject{{"id", "width"}, {"time", 100}, {"type", 14}, {"data", width}},
		QJsonObject{{"id", "filter"},
			    {"time", 100},
			    {"type", 6},
			    {"data", filterKey},
			    {"hasDuration", true},
			    {"duration", 700},
			    {"endAction", "disable"}},
		QJsonObject{{"id", "muted"}, {"time", 1100}, {"type", 4}, {"data", target(item)}, {"muted", true}}};
	check("tail_document",
	      file.open(QIODevice::WriteOnly) &&
		      file.write(
			      QJsonDocument(QJsonObject{{"events", events},
							{"settings", QJsonObject{{"loop", false}, {"endTime", 1.2}}}})
				      .toJson()) > 0);
	file.close();
	const auto nextPath = QDir::home().filePath("tail-next.json");
	QFile nextFile(nextPath);
	const QJsonArray nextEvents{QJsonObject{{"id", "show-first"},
						{"time", 0},
						{"type", 4},
						{"data", target(item)},
						{"color", "#ffffff"}},
				    QJsonObject{{"id", "show-second"},
						{"time", 800},
						{"type", 4},
						{"data", target(other)},
						{"color", "#ffffff"}}};
	check("tail_queue_document",
	      nextFile.open(QIODevice::WriteOnly) &&
		      nextFile.write(
			      QJsonDocument(QJsonObject{{"events", nextEvents},
							{"settings", QJsonObject{{"loop", false}, {"endTime", 1.1}}}})
				      .toJson()) > 0);
	nextFile.close();
	QTimer::singleShot(100, main, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
		auto *count = dialog ? dialog->findChild<QSpinBox *>("automation-then-count") : nullptr;
		if (!kind || !count) {
			check("tail_editor", false);
			if (dialog)
				dialog->reject();
			return;
		}
		kind->setCurrentIndex(kind->findData("timeline"));
		QCoreApplication::processEvents();
		check("tail_editor", count->isVisible());
		if (!count->isVisible()) {
			dialog->reject();
			return;
		}
		dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
		dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
		dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
		dialog->findChild<QLineEdit *>("chat-trigger-command")->setText("!tail");
		dialog->findChild<QLineEdit *>("chat-trigger-sequence")->setText(path);
		auto *queue = dialog->findChild<QComboBox *>("chat-trigger-queue");
		queue->setCurrentIndex(queue->findData("fifo"));
		count->setValue(1);
		auto *t = dialog->findChild<QComboBox *>("automation-then-1-target");
		t->setCurrentIndex(t->findData(target(other)));
		if (recovery) {
			auto *failureCount = dialog->findChild<QSpinBox *>("automation-failure-count");
			check("recovery_editor", failureCount && failureCount->isVisible());
			if (!failureCount) {
				dialog->reject();
				return;
			}
			failureCount->setValue(1);
			auto *failureTarget = dialog->findChild<QComboBox *>("automation-failure-1-target");
			failureTarget->setCurrentIndex(failureTarget->findData(target(item)));
			auto *failureVisible = dialog->findChild<QComboBox *>("automation-failure-1-visible");
			failureVisible->setCurrentIndex(failureVisible->findData(true));
		}

		dialog->findChild<QPushButton *>("chat-trigger-add")->click();
		dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
		dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
		dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
		dialog->findChild<QLineEdit *>("chat-trigger-command")->setText("!next");
		kind->setCurrentIndex(kind->findData("timeline"));
		dialog->findChild<QLineEdit *>("chat-trigger-sequence")->setText(nextPath);
		queue->setCurrentIndex(queue->findData("fifo"));
		dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	emitChat("tail-first", "room", "123", "live", "!tail");
	QTimer::singleShot(400, main, [=] {
		check("tail_not_early", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		QTimer::singleShot(1400, main, [=] {
			check("tail_after_finish", !obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
			obs_transform_info completed{};
			obs_sceneitem_get_info2(other, &completed);
			auto *settings = obs_source_get_settings(source);
			check("tail_checked_parameter_results",
			      qAbs(completed.rot - 60) < 0.01 && obs_data_get_int(settings, "width") == 640);
			obs_data_release(settings);
			check("tail_checked_filter_ending", !obs_source_enabled(filter));
			obs_sceneitem_set_visible(item, true);
			obs_sceneitem_set_visible(other, true);
			emitChat("tail-cancel", "room", "123", "live", "!tail");
			QTimer::singleShot(300, main, [=] {
				check("tail_cancel_started",
				      !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
				QTimer::singleShot(100, main, [] {
					if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
						dialog->reject();
				});
				menu->trigger();
				QTimer::singleShot(1400, main, [=] {
					check("tail_cancelled", obs_sceneitem_visible(other));
					if (recovery)
						check("recovery_cancel_suppressed", !obs_sceneitem_visible(item));
					obs_sceneitem_set_visible(item, true);
					emitChat("tail-rerun", "room", "123", "live", "!tail");
					QTimer::singleShot(400, main, [=] {
						QTimer::singleShot(1400, main, [=] {
							check("tail_runs_again", !obs_sceneitem_visible(item) &&
											 !obs_sceneitem_visible(other));
							obs_sceneitem_set_visible(item, true);
							obs_sceneitem_set_visible(other, true);
							emitChat("tail-queue-first", "room", "123", "live", "!tail");
							QTimer::singleShot(300, main, [=] {
								emitChat("tail-queue-second", "room", "123", "live",
									 "!next");
								QCoreApplication::processEvents();
								check("tail_queue_waits",
								      !obs_sceneitem_visible(item) &&
									      obs_sceneitem_visible(other));
							});
							QTimer::singleShot(1550, main, [=] {
								check("tail_before_next",
								      obs_sceneitem_visible(item) &&
									      !obs_sceneitem_visible(other));
							});
							QTimer::singleShot(2700, main, [=] {
								check("tail_queue_finished",
								      obs_sceneitem_visible(item) &&
									      obs_sceneitem_visible(other));
								finish();
							});
						});
					});
				});
			});
		});
	});
}
static void actionChainProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("CHAIN_RESTART");
	auto *source = restart ? obs_get_source_by_name("Chain target")
			       : obs_source_create("color_source_v3", "Chain target", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Chain scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Chain scene");
	auto *item = scene && source
			     ? (restart ? obs_scene_find_sceneitem_by_id(scene, 1) : obs_scene_add(scene, source))
			     : nullptr;
	auto *other = scene && source
			      ? (restart ? obs_scene_find_sceneitem_by_id(scene, 2) : obs_scene_add(scene, source))
			      : nullptr;
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("chain_fixture", item && other && menu);
	if (!item || !other || !menu) {
		main->close();
		return;
	}
	auto target = [=](obs_sceneitem_t *i) {
		return QString("scene-item:v1:%1:%2:%3")
			.arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
			.arg(obs_sceneitem_get_id(i))
			.arg(QString::fromUtf8(obs_source_get_uuid(source)));
	};
	auto finish = [=] {
		obs_frontend_save();
		if (restart)
			obs_source_release(sceneSource);
		else
			obs_scene_release(scene);
		obs_source_release(source);
		main->close();
	};
	obs_sceneitem_set_visible(item, true);
	obs_sceneitem_set_visible(other, true);
	if (restart) {
		emitChat("chain-restart", "room", "123", "live", "!chain");
		QCoreApplication::processEvents();
		check("chain_persisted", !obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(other, true);
		obs_sceneitem_remove(item);
		emitChat("chain-stale-target", "room", "123", "live", "!missingtarget");
		QCoreApplication::processEvents();
		check("chain_stale_tail_refused", obs_sceneitem_visible(other));
		finish();
		return;
	}
	QTimer::singleShot(100, main, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *count = dialog ? dialog->findChild<QSpinBox *>("automation-then-count") : nullptr;
		const bool found = count && count->maximum() >= 3;
		check("chain_editor", found);
		if (!found) {
			if (dialog)
				dialog->reject();
			return;
		}
		auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
		auto *kind = dialog->findChild<QComboBox *>("chat-trigger-kind");
		auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
		auto configure = [&](const char *cmd) {
			dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
			dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
			dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
			dialog->findChild<QLineEdit *>("chat-trigger-command")->setText(cmd);
		};
		auto step = [&](const char *prefix, int n, const char *type, const QString &id, const char *op,
				int amount) {
			QString key = QString("automation-%1-%2-").arg(prefix).arg(n);
			auto *k = dialog->findChild<QComboBox *>(key + "kind");
			k->setCurrentIndex(k->findData(type));
			if (QString(type) == "counter") {
				dialog->findChild<QLineEdit *>(key + "name")->setText(id);
				auto *o = dialog->findChild<QComboBox *>(key + "op");
				o->setCurrentIndex(o->findData(op));
				dialog->findChild<QSpinBox *>(key + "value")->setValue(amount);
			} else {
				auto *t = dialog->findChild<QComboBox *>(key + "target");
				t->setCurrentIndex(t->findData(id));
			}
		};
		configure("!chain");
		box->setCurrentIndex(box->findData(target(item)));
		count->setValue(3);
		step("then", 1, "counter", "score", "set", 5);
		step("then", 2, "counter", "score", "add", 3);
		step("then", 3, "visibility", target(other), "", 0);
		QCoreApplication::processEvents();
		check("chain_fields", dialog->findChild<QComboBox *>("automation-then-3-target")->isVisible());
		check("chain_screenshot", dialog->grab().save(QDir::home().filePath("automation-chain.png")));
		add->click();
		configure("!verify");
		box->setCurrentIndex(box->findData(target(item)));
		auto *op = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
		op->setCurrentIndex(op->findData("=="));
		dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("score");
		dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(8);
		add->click();
		configure("!overflow");
		box->setCurrentIndex(box->findData(target(item)));
		count->setValue(1);
		step("then", 1, "counter", "score", "add", 1000000000);
		add->click();
		configure("!falsechain");
		box->setCurrentIndex(box->findData(target(item)));
		op->setCurrentIndex(op->findData("=="));
		dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("score");
		dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(99);
		auto *alt = dialog->findChild<QComboBox *>("automation-else-kind");
		alt->setCurrentIndex(alt->findData("visibility"));
		auto *altTarget = dialog->findChild<QComboBox *>("automation-else-target");
		altTarget->setCurrentIndex(altTarget->findData(target(other)));
		dialog->findChild<QSpinBox *>("automation-else-then-count")->setValue(1);
		step("else-then", 1, "visibility", target(item), "", 0);
		add->click();
		configure("!missingtarget");
		box->setCurrentIndex(box->findData(target(other)));
		count->setValue(1);
		step("then", 1, "visibility", target(item), "", 0);
		dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	emitChat("chain-one", "room", "123", "live", "!chain");
	QCoreApplication::processEvents();
	check("chain_both_hidden", !obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
	obs_sceneitem_set_visible(item, true);
	obs_sceneitem_set_visible(other, true);
	emitChat("chain-verify", "room", "123", "live", "!verify");
	QCoreApplication::processEvents();
	check("chain_counter_order", !obs_sceneitem_visible(item));
	obs_sceneitem_set_visible(item, true);
	emitChat("chain-overflow", "room", "123", "live", "!overflow");
	QCoreApplication::processEvents();
	check("chain_preflight_refusal", obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
	emitChat("chain-false", "room", "123", "live", "!falsechain");
	QCoreApplication::processEvents();
	check("chain_false_branch", !obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
	finish();
}
static void branchProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("BRANCH_RESTART");
	auto *source = restart ? obs_get_source_by_name("Branch target")
			       : obs_source_create("color_source_v3", "Branch target", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Branch scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Branch scene");
	auto *item = scene && source
			     ? (restart ? obs_scene_find_sceneitem_by_id(scene, 1) : obs_scene_add(scene, source))
			     : nullptr;
	auto *other = scene && source
			      ? (restart ? obs_scene_find_sceneitem_by_id(scene, 2) : obs_scene_add(scene, source))
			      : nullptr;
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("branch_fixture", item && other && menu);
	if (!item || !other || !menu) {
		main->close();
		return;
	}
	auto finish = [=] {
		obs_frontend_save();
		if (restart)
			obs_source_release(sceneSource);
		else
			obs_scene_release(scene);
		obs_source_release(source);
		main->close();
	};
	auto target = [=](obs_sceneitem_t *i) {
		return QString("scene-item:v1:%1:%2:%3")
			.arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
			.arg(obs_sceneitem_get_id(i))
			.arg(QString::fromUtf8(obs_source_get_uuid(source)));
	};
	obs_sceneitem_set_visible(item, true);
	obs_sceneitem_set_visible(other, true);
	if (restart) {
		emitChat("restart-branch", "room", "123", "live", "!branch");
		QCoreApplication::processEvents();
		check("branch_persisted", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(item, true);
		emitChat("restart-compound", "room", "123", "live", "!compoundall");
		QCoreApplication::processEvents();
		check("compound_persisted", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		finish();
		return;
	}
	const auto seqPath = QDir::home().filePath("branch-sequence.json");
	const auto blockerPath = QDir::home().filePath("branch-blocker.json");
	auto writeSequence = [&](const QString &path, const QString &id, int type, double end) {
		QFile file(path);
		const QJsonArray events{
			QJsonObject{{"id", "only"}, {"time", 0}, {"type", type}, {"data", id}, {"color", "#ffffff"}}};
		return file.open(QIODevice::WriteOnly) &&
		       file.write(
			       QJsonDocument(QJsonObject{{"events", events},
							 {"settings", QJsonObject{{"loop", false}, {"endTime", end}}}})
				       .toJson()) > 0;
	};
	check("branch_sequence_fixtures",
	      writeSequence(seqPath, target(other), 5, 0.6) && writeSequence(blockerPath, target(item), 4, 1.8));
	QTimer::singleShot(100, main, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *otherwise = dialog ? dialog->findChild<QComboBox *>("automation-else-kind") : nullptr;
		auto *elseTarget = dialog ? dialog->findChild<QComboBox *>("automation-else-target") : nullptr;
		auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
		auto *op = dialog ? dialog->findChild<QComboBox *>("chat-trigger-condition-op") : nullptr;
		const bool found = otherwise && elseTarget && kind && op && otherwise->findData("visibility") >= 0;
		check("branch_editor", found);
		if (!found) {
			if (dialog)
				dialog->reject();
			return;
		}
		auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
		auto configure = [&](const char *cmd) {
			dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
			dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
			dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
			dialog->findChild<QLineEdit *>("chat-trigger-command")->setText(cmd);
		};
		configure("!branch");
		dialog->findChild<QComboBox *>("chat-trigger-target")
			->setCurrentIndex(
				dialog->findChild<QComboBox *>("chat-trigger-target")->findData(target(item)));
		op->setCurrentIndex(op->findData(">="));
		dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("points");
		dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(2);
		otherwise->setCurrentIndex(otherwise->findData("visibility"));
		elseTarget->setCurrentIndex(elseTarget->findData(target(other)));
		QCoreApplication::processEvents();
		check("branch_controls_visible", otherwise->isVisible() && elseTarget->isVisible());
		check("branch_screenshot", dialog->grab().save(QDir::home().filePath("automation-branches.png")));
		add->click();
		configure("!count");
		kind->setCurrentIndex(kind->findData("counter"));
		dialog->findChild<QLineEdit *>("chat-trigger-variable")->setText("points");
		auto *operation = dialog->findChild<QComboBox *>("chat-trigger-variable-op");
		operation->setCurrentIndex(operation->findData("add"));
		dialog->findChild<QSpinBox *>("chat-trigger-variable-value")->setValue(1);
		auto configureGated = [&](const char *cmd, const char *var, int value) {
			add->click();
			configure(cmd);
			kind->setCurrentIndex(kind->findData("visibility"));
			auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
			box->setCurrentIndex(box->findData(target(item)));
			op->setCurrentIndex(op->findData(">="));
			dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText(var);
			dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(value);
		};
		configureGated("!branchseq", "points", 2);
		otherwise->setCurrentIndex(otherwise->findData("timeline"));
		dialog->findChild<QLineEdit *>("automation-else-path")->setText(seqPath);
		auto *queue = dialog->findChild<QComboBox *>("automation-else-queue");
		queue->setCurrentIndex(queue->findData("fifo"));
		configureGated("!branchcount", "points", 2);
		otherwise->setCurrentIndex(otherwise->findData("counter"));
		dialog->findChild<QLineEdit *>("automation-else-variable")->setText("alternate");
		dialog->findChild<QSpinBox *>("automation-else-amount")->setValue(7);
		auto configureCompound = [&](const char *cmd, const char *modeName, const char *secondName,
					     int firstValue) {
			configureGated(cmd, "points", firstValue);
			auto *count = dialog->findChild<QSpinBox *>("automation-condition-count");
			auto *mode = dialog->findChild<QComboBox *>("automation-condition-mode");
			count->setValue(2);
			mode->setCurrentIndex(mode->findData(modeName));
			dialog->findChild<QLineEdit *>("automation-condition-name-2")->setText(secondName);
			auto *op2 = dialog->findChild<QComboBox *>("automation-condition-op-2");
			op2->setCurrentIndex(op2->findData(">="));
			dialog->findChild<QSpinBox *>("automation-condition-value-2")->setValue(7);
			otherwise->setCurrentIndex(otherwise->findData("visibility"));
			elseTarget->setCurrentIndex(elseTarget->findData(target(other)));
		};
		configureCompound("!compoundall", "all", "alternate", 2);
		dialog->resize(1060, 820);
		QCoreApplication::processEvents();
		QCoreApplication::processEvents();

		check("compound_editor",
		      dialog->findChild<QLineEdit *>("automation-condition-name-2")->isVisible() &&
			      dialog->findChild<QComboBox *>("automation-condition-mode")->isVisible());
		check("compound_row_rendered",
		      !dialog->findChild<QLineEdit *>("automation-condition-name-2")->visibleRegion().isEmpty() &&
			      !dialog->findChild<QSpinBox *>("automation-condition-value-2")->visibleRegion().isEmpty());
		check("compound_screenshot", dialog->grab().save(QDir::home().filePath("automation-compound.png")));
		configureCompound("!compoundany", "any", "alternate", 3);
		configureCompound("!compoundmissing", "any", "absent", 1);
		configureGated("!verifyalt", "alternate", 7);
		auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
		box->setCurrentIndex(box->findData(target(other)));
		add->click();
		configure("!blocker");
		kind->setCurrentIndex(kind->findData("timeline"));
		dialog->findChild<QLineEdit *>("chat-trigger-sequence")->setText(blockerPath);
		dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	emitChat("missing-branch", "room", "123", "live", "!branch");
	QCoreApplication::processEvents();
	check("branch_missing_skips_both", obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
	emitChat("count-one", "room", "123", "live", "!count");
	QCoreApplication::processEvents();
	QTimer::singleShot(1200, main, [=] {
		emitChat("false-branch", "room", "123", "live", "!branch");
		QCoreApplication::processEvents();
		check("branch_false_only", obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(other, true);
		emitChat("false-count", "room", "123", "live", "!branchcount");
		QCoreApplication::processEvents();
		emitChat("verify-count", "room", "123", "live", "!verifyalt");
		QCoreApplication::processEvents();
		check("branch_false_counter", obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(other, true);
		emitChat("compound-false", "room", "123", "live", "!compoundall");
		QCoreApplication::processEvents();
		check("compound_all_false_branch", obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(other, true);
		emitChat("compound-any", "room", "123", "live", "!compoundany");
		QCoreApplication::processEvents();
		check("compound_any_true_branch", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(item, true);
		emitChat("compound-missing", "room", "123", "live", "!compoundmissing");
		QCoreApplication::processEvents();
		check("compound_missing_skips", obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(other, true);
		emitChat("false-sequence", "room", "123", "live", "!branchseq");
		QCoreApplication::processEvents();
		QTimer::singleShot(800, main, [=] {
			check("branch_false_sequence", obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
			obs_sceneitem_set_visible(other, true);
			emitChat("blocker", "room", "123", "live", "!blocker");
			QCoreApplication::processEvents();
			QTimer::singleShot(350, main, [=] {
				emitChat("queued-false", "room", "123", "live", "!branchseq");
				QCoreApplication::processEvents();
				emitChat("count-two", "room", "123", "live", "!count");
				QCoreApplication::processEvents();
				QTimer::singleShot(2100, main, [=] {
					check("branch_queue_no_reroute",
					      obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
					emitChat("true-branch", "room", "123", "live", "!branch");
					QCoreApplication::processEvents();
					check("branch_true_only",
					      !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
					obs_sceneitem_set_visible(item, true);
					emitChat("compound-true", "room", "123", "live", "!compoundall");
					QCoreApplication::processEvents();
					check("compound_all_true_branch",
					      !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
					finish();
				});
			});
		});
	});
}
static void workflowEditorProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *scene = obs_scene_create("Workflow editor probe");
	auto *source = obs_source_create("color_source_v3", "Workflow editor target", nullptr, nullptr);
	auto *item = scene && source ? obs_scene_add(scene, source) : nullptr;
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("workflow_fixture", item && menu);
	if (!item || !menu) {
		main->close();
		return;
	}
	auto target = QString("scene-item:v1:%1:%2:%3")
			      .arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
			      .arg(obs_sceneitem_get_id(item))
			      .arg(QString::fromUtf8(obs_source_get_uuid(source)));
	QTimer::singleShot(100, main, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *triggerNode = dialog ? dialog->findChild<QWidget *>("automation-trigger-node") : nullptr;
		auto *conditionNode = dialog ? dialog->findChild<QWidget *>("automation-condition-node") : nullptr;
		auto *actionNode = dialog ? dialog->findChild<QWidget *>("automation-action-node") : nullptr;
		auto *trigger = dialog ? dialog->findChild<QComboBox *>("chat-trigger-source") : nullptr;
		auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
		auto *op = dialog ? dialog->findChild<QComboBox *>("chat-trigger-condition-op") : nullptr;
		auto *cmd = dialog ? dialog->findChild<QLineEdit *>("chat-trigger-command") : nullptr;
		auto *timer = dialog ? dialog->findChild<QSpinBox *>("chat-trigger-timer-seconds") : nullptr;
		auto *path = dialog ? dialog->findChild<QLineEdit *>("chat-trigger-sequence") : nullptr;
		auto *targetBox = dialog ? dialog->findChild<QComboBox *>("chat-trigger-target") : nullptr;
		auto *conditionName = dialog ? dialog->findChild<QLineEdit *>("chat-trigger-condition-name") : nullptr;
		auto *variable = dialog ? dialog->findChild<QLineEdit *>("chat-trigger-variable") : nullptr;
		const bool found = triggerNode && conditionNode && actionNode && trigger && kind && op && cmd &&
				   timer && path && targetBox && conditionName && variable;
		check("workflow_nodes", found);
		if (!found) {
			if (dialog)
				dialog->reject();
			return;
		}
		check("workflow_containment", triggerNode->isAncestorOf(trigger) && conditionNode->isAncestorOf(op) &&
						      actionNode->isAncestorOf(kind));
		auto *inspect = dialog->findChild<QPushButton *>("automation-variable-inspect");
		auto *snapshot = dialog->findChild<QPlainTextEdit *>("automation-variable-snapshot");
		bool emptyInspector = inspect && snapshot && snapshot->isReadOnly() && snapshot->isHidden();
		if (emptyInspector) {
			inspect->click();
			emptyInspector = snapshot->isVisible() && snapshot->toPlainText() == "No stored variables.";
			inspect->click();
			emptyInspector &= snapshot->isHidden();
		}
		check("workflow_default_fields_and_empty_inspector",
		      cmd->isVisible() && !timer->isVisible() && targetBox->isVisible() &&
			      !path->isVisible() && !variable->isVisible() && !conditionName->isVisible() &&
			      emptyInspector);
		trigger->setCurrentIndex(trigger->findData("timer"));
		kind->setCurrentIndex(kind->findData("timeline"));
		op->setCurrentIndex(op->findData(">="));
		QCoreApplication::processEvents();
		check("workflow_context_fields", !cmd->isVisible() && timer->isVisible() && !targetBox->isVisible() &&
							 path->isVisible() && conditionName->isVisible());
		kind->setCurrentIndex(kind->findData("counter"));
		QCoreApplication::processEvents();
		check("workflow_counter_fields",
		      variable->isVisible() && !path->isVisible() && !targetBox->isVisible());
		trigger->setCurrentIndex(trigger->findData("chat"));
		kind->setCurrentIndex(kind->findData("visibility"));
		op->setCurrentIndex(op->findData(""));
		dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
		dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
		dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
		cmd->setText("!hide");
		targetBox->setCurrentIndex(targetBox->findData(target));
		QCoreApplication::processEvents();
		check("workflow_wide_layout",
		      triggerNode->mapTo(dialog, QPoint()).x() < conditionNode->mapTo(dialog, QPoint()).x() &&
			      conditionNode->mapTo(dialog, QPoint()).x() < actionNode->mapTo(dialog, QPoint()).x() &&
			      !cmd->visibleRegion().isEmpty());
		auto *selector = dialog->findChild<QComboBox *>("chat-trigger-rules");
		check("workflow_chat_rows_restored",
		      dialog->findChild<QComboBox *>("chat-trigger-platform")->isVisible() &&
			      dialog->findChild<QLineEdit *>("chat-trigger-channel")->isVisible());
		check("workflow_live_rule_label", selector && selector->currentText().contains("!hide") &&
							  selector->currentText().contains("room"));
		check("workflow_screenshot", dialog->grab().save(QDir::home().filePath("workflow-editor.png")));
		dialog->resize(620, 530);
		QCoreApplication::processEvents();
		check("workflow_narrow_layout",
		      triggerNode->mapTo(dialog, QPoint()).y() < conditionNode->mapTo(dialog, QPoint()).y() &&
			      conditionNode->mapTo(dialog, QPoint()).y() < actionNode->mapTo(dialog, QPoint()).y());
		check("workflow_narrow_screenshot",
		      dialog->grab().save(QDir::home().filePath("workflow-editor-narrow.png")));
		dialog->resize(1060, 560);
		QCoreApplication::processEvents();
		check("workflow_wide_restored",
		      triggerNode->mapTo(dialog, QPoint()).x() < conditionNode->mapTo(dialog, QPoint()).x() &&
			      conditionNode->mapTo(dialog, QPoint()).x() < actionNode->mapTo(dialog, QPoint()).x());
		dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	emitChat("workflow-save");
	QCoreApplication::processEvents();
	check("workflow_saved_action", !obs_sceneitem_visible(item));
	obs_scene_release(scene);
	obs_source_release(source);
	main->close();
}
static void timerProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("TIMER_RESTART");
	auto *source = restart ? obs_get_source_by_name("Timer probe source")
			       : obs_source_create("color_source_v3", "Timer probe source", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Timer probe scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Timer probe scene");
	auto *item = scene && source
			     ? (restart ? obs_scene_find_sceneitem_by_id(scene, 1) : obs_scene_add(scene, source))
			     : nullptr;
	check("timer_fixture", item != nullptr);
	if (!item) {
		main->close();
		return;
	}
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	if (!menu) {
		check("timer_menu", false);
		main->close();
		return;
	}
	const auto target = QString("scene-item:v1:%1:%2:%3")
				    .arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
				    .arg(obs_sceneitem_get_id(item))
				    .arg(QString::fromUtf8(obs_source_get_uuid(source)));
	auto finish = [=] {
		obs_frontend_save();
		if (restart)
			obs_source_release(sceneSource);
		else
			obs_scene_release(scene);
		obs_source_release(source);
		main->close();
	};
	if (restart) {
		obs_sceneitem_set_visible(item, true);
		QTimer::singleShot(2600, main, [=] {
			check("timer_rule_persisted", !obs_sceneitem_visible(item));
			finish();
		});
		return;
	}
	QTimer::singleShot(100, main, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *trigger = dialog ? dialog->findChild<QComboBox *>("chat-trigger-source") : nullptr;
		auto *name = dialog ? dialog->findChild<QLineEdit *>("chat-trigger-timer-name") : nullptr;
		auto *seconds = dialog ? dialog->findChild<QSpinBox *>("chat-trigger-timer-seconds") : nullptr;
		bool found = trigger && name && seconds && trigger->findData("timer") >= 0;
		check("timer_editor", found);
		if (!found) {
			if (dialog)
				dialog->reject();
			return;
		}
		trigger->setCurrentIndex(trigger->findData("timer"));
		name->setText("visibility_timer");
		seconds->setValue(2);
		dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
		auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
		box->setCurrentIndex(box->findData(target));
		dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	check("timer_not_inline", obs_sceneitem_visible(item));
	QTimer::singleShot(2600, main, [=] {
		check("timer_fired", !obs_sceneitem_visible(item));
		obs_sceneitem_set_visible(item, true);
		QTimer::singleShot(2200, main, [=] {
			check("timer_repeated", !obs_sceneitem_visible(item));
			obs_sceneitem_set_visible(item, true);
			QTimer::singleShot(100, main, [=] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				if (!dialog)
					return;
				QTimer::singleShot(2300, dialog, [=] {
					check("timer_paused_editing", obs_sceneitem_visible(item));
					dialog->reject();
				});
			});
			menu->trigger();
			check("timer_no_catchup", obs_sceneitem_visible(item));
			QTimer::singleShot(2600, main, [=] {
				check("timer_resumed", !obs_sceneitem_visible(item));
				finish();
			});
		});
	});
}
static void probe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	if (qEnvironmentVariableIsSet("CHAT_TRIGGER_RESTART")) {
		auto *sceneSource = obs_get_source_by_name("Chat trigger probe");
		auto *scene = sceneSource ? obs_scene_from_source(sceneSource) : nullptr;
		auto *item = scene ? obs_scene_find_sceneitem_by_id(scene, 1) : nullptr;
		auto *other = scene ? obs_scene_find_sceneitem_by_id(scene, 2) : nullptr;
		check("restart_fixtures", item && other);
		if (item && other) {
			obs_sceneitem_set_visible(item, true);
			obs_sceneitem_set_visible(other, true);
			if (qEnvironmentVariableIsSet("CHAT_TRIGGER_UNKNOWN_SCHEMA")) {
				emitChat("unknown-format", "room", "123", "live", "!changed");
				QCoreApplication::processEvents();
				check("unknown_schema_no_action",
				      obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
				obs_frontend_save();
				obs_source_release(sceneSource);
				main->close();
				return;
			}
			if (qEnvironmentVariableIsSet("CHAT_TRIGGER_EDIT_ID")) {
				auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
				bool loaded = false;
				QObject context;
				QTimer::singleShot(100, &context, [&] {
					auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
					auto *command = dialog ? dialog->findChild<QLineEdit *>("chat-trigger-command")
							       : nullptr;
					loaded = command && command->text() == "!hide";
					if (!loaded) {
						if (dialog)
							dialog->reject();
						return;
					}
					command->setText("!changed");
					QTimer::singleShot(1500, dialog, [dialog] { dialog->reject(); });
					dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
				});
				if (menu)
					menu->trigger();
				check("flat_editor_loaded", loaded);
				emitChat("flat-edited", "room", "123", "live", "!changed");
				QCoreApplication::processEvents();
				check("flat_editor_rule_changed",
				      !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
				obs_frontend_save();
				obs_source_release(sceneSource);
				main->close();
				return;
			}
			emitChat("restart");
			QCoreApplication::processEvents();
			check("restart_saved_rule", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
			if (!qEnvironmentVariableIsSet("CHAT_TRIGGER_LEGACY")) {
				pressAutomation(1);
				QCoreApplication::processEvents();
				QCoreApplication::processEvents();
				check("hotkey_rule_persisted", !obs_sceneitem_visible(other));
				obs_sceneitem_set_visible(other, true);
				emitChat("gate-after-restart", "room", "123", "live", "!gate");
				QCoreApplication::processEvents();
				check("counter_persisted", !obs_sceneitem_visible(other));
				obs_sceneitem_set_visible(other, true);
				emitChat("restart-second", "room", "123", "live", "!other");
				QCoreApplication::processEvents();
				check("restart_second_rule", !obs_sceneitem_visible(other));
				obs_sceneitem_set_visible(item, true);
				obs_sceneitem_set_visible(other, true);
				emitChat("restart-sequence", "room", "123", "live", "!sequence");
				QTimer::singleShot(250, main, [=] {
					check("queue_first_running",
					      !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
					pressAutomation(2);
					QTimer::singleShot(500, main, [=] {
						check("queue_not_parallel",
						      !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
					});
				});
				QTimer::singleShot(1400, main, [=] {
					check("queue_second_started",
					      obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
					// The original sequence rule has the default drop policy.
					emitChat("busy-default-drop", "room", "123", "live", "!sequence");
				});
				QTimer::singleShot(2500, main, [=] {
					check("queue_second_finished",
					      obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
					QTimer::singleShot(300, main, [=] {
						check("busy_default_dropped",
						      obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
						QFile originalFile(QDir::home().filePath("queued.json"));
						const auto original = originalFile.open(QIODevice::ReadOnly)
									      ? originalFile.readAll()
									      : QByteArray{};
						originalFile.close();
						emitChat("invalid-queue-first", "room", "123", "live", "!sequence");
						QTimer::singleShot(250, main, [=] {
							emitChat("invalid-queue-second", "room", "123", "live",
								 "!queued");
							QCoreApplication::processEvents();
							QFile file(QDir::home().filePath("queued.json"));
							check("queue_changed_fixture",
							      file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
								      file.write("invalid timeline document") > 0);
							file.close();
						});
						QTimer::singleShot(2500, main, [=] {
							check("queue_revalidated_at_start",
							      !obs_sceneitem_visible(item) &&
								      !obs_sceneitem_visible(other));
							QFile restore(QDir::home().filePath("queued.json"));
							check("condition_queue_fixture",
							      !original.isEmpty() &&
								      restore.open(QIODevice::WriteOnly |
										   QIODevice::Truncate) &&
								      restore.write(original) == original.size());
							restore.close();
							obs_sceneitem_set_visible(item, true);
							obs_sceneitem_set_visible(other, true);
							emitChat("condition-queue-first", "room", "123", "live",
								 "!sequence");
							QTimer::singleShot(250, main, [=] {
								emitChat("condition-queue-second", "room", "123",
									 "live", "!queued");
								QCoreApplication::processEvents();
								emitChat("change-while-waiting", "room", "123", "live",
									 "!count");
								QCoreApplication::processEvents();
							});
							QTimer::singleShot(2500, main, [=] {
								check("condition_rechecked_at_start",
								      !obs_sceneitem_visible(item) &&
									      !obs_sceneitem_visible(other));
								obs_source_release(sceneSource);
								main->close();
							});
						});
					});
				});
				return;
			} else {
				emitChat("legacy-other", "room", "123", "live", "!other");
				QCoreApplication::processEvents();
				check("legacy_only_one_rule", obs_sceneitem_visible(other));
				obs_frontend_save();
			}
		}
		if (sceneSource)
			obs_source_release(sceneSource);
		main->close();
		return;
	}
	auto *scene = obs_scene_create("Chat trigger probe");
	auto *source = obs_source_create("color_source_v3", "Chat target", nullptr, nullptr);
	auto *item = scene && source ? obs_scene_add(scene, source) : nullptr;
	auto *other = scene && source ? obs_scene_add(scene, source) : nullptr;
	check("fixtures", item && other);
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("menu", menu != nullptr);
	if (!menu || !item || !other) {
		if (scene)
			obs_scene_release(scene);
		if (source)
			obs_source_release(source);
		main->close();
		return;
	}
	emitChat("before-enable");
	QCoreApplication::processEvents();
	check("disabled_default", obs_sceneitem_visible(item));
	const QString target = QString("scene-item:v1:%1:%2:%3")
				       .arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
				       .arg(obs_sceneitem_get_id(item))
				       .arg(QString::fromUtf8(obs_source_get_uuid(source)));
	const QString otherTarget = QString("scene-item:v1:%1:%2:%3")
					    .arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
					    .arg(obs_sceneitem_get_id(other))
					    .arg(QString::fromUtf8(obs_source_get_uuid(source)));
	QTimer::singleShot(100, main, [target, otherTarget] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!dialog) {
			check("editor", false);
			return;
		}
		auto *enabled = dialog->findChild<QCheckBox *>("chat-trigger-enabled");
		auto *channel = dialog->findChild<QLineEdit *>("chat-trigger-channel");
		auto *user = dialog->findChild<QLineEdit *>("chat-trigger-user");
		auto *command = dialog->findChild<QLineEdit *>("chat-trigger-command");
		auto *targetBox = dialog->findChild<QComboBox *>("chat-trigger-target");
		auto *buttons = dialog->findChild<QDialogButtonBox *>();
		bool found = enabled && channel && user && command && targetBox && buttons &&
			     targetBox->findData(target) >= 0;
		check("editor", found);
		if (!found) {
			dialog->reject();
			return;
		}
		enabled->setChecked(true);
		channel->setText("room");
		user->setText("123");
		command->setText("!hide");
		targetBox->setCurrentIndex(targetBox->findData(target));
		auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
		check("multi_editor", add != nullptr);
		if (add) {
			add->click();
			enabled->setChecked(true);
			channel->setText("room");
			user->setText("123");
			command->setText("!other");
			targetBox->setCurrentIndex(targetBox->findData(otherTarget));
		}
		auto *kind = dialog->findChild<QComboBox *>("chat-trigger-kind");
		auto *name = dialog->findChild<QLineEdit *>("chat-trigger-variable");
		auto *operation = dialog->findChild<QComboBox *>("chat-trigger-variable-op");
		auto *amount = dialog->findChild<QSpinBox *>("chat-trigger-variable-value");
		auto *condition = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
		auto *conditionName = dialog->findChild<QLineEdit *>("chat-trigger-condition-name");
		auto *threshold = dialog->findChild<QSpinBox *>("chat-trigger-condition-value");
		const bool variableEditor = add && kind && name && operation && amount && condition && conditionName &&
					    threshold && kind->findData("counter") >= 0 &&
					    operation->findData("add") >= 0 && condition->findData(">=") >= 0;
		check("variable_editor", variableEditor);
		if (variableEditor) {
			auto configure = [&](const QString &cmd) {
				add->click();
				enabled->setChecked(true);
				channel->setText("room");
				user->setText("123");
				command->setText(cmd);
			};
			configure("!count");
			kind->setCurrentIndex(kind->findData("counter"));
			name->setText("points");
			operation->setCurrentIndex(operation->findData("add"));
			amount->setValue(2);
			configure("!gate");
			kind->setCurrentIndex(kind->findData("visibility"));
			targetBox->setCurrentIndex(targetBox->findData(otherTarget));
			condition->setCurrentIndex(condition->findData(">="));
			conditionName->setText("points");
			threshold->setValue(2);
		}
		auto *trigger = dialog->findChild<QComboBox *>("chat-trigger-source");
		auto *slot = dialog->findChild<QComboBox *>("chat-trigger-hotkey-slot");
		const bool hotkeyEditor = trigger && slot && trigger->findData("hotkey") >= 0 && slot->findData(1) >= 0;
		check("hotkey_editor", hotkeyEditor);
		if (hotkeyEditor) {
			add->click();
			enabled->setChecked(true);
			trigger->setCurrentIndex(trigger->findData("hotkey"));
			slot->setCurrentIndex(slot->findData(1));
			targetBox->setCurrentIndex(targetBox->findData(otherTarget));
		}
		buttons->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	check("hotkey_registered", automationHotkey(1) != OBS_INVALID_HOTKEY_ID);
	pressAutomation(8);
	QCoreApplication::processEvents();
	check("unbound_hotkey_refused", obs_sceneitem_visible(other));
	pressAutomation(1);
	check("hotkey_not_inline", obs_sceneitem_visible(other));
	QCoreApplication::processEvents();
	QCoreApplication::processEvents();
	check("hotkey_visibility", !obs_sceneitem_visible(other));
	obs_sceneitem_set_visible(other, true);
	emitChat("missing-variable", "room", "123", "live", "!gate");
	QCoreApplication::processEvents();
	check("missing_condition_refused", obs_sceneitem_visible(other));
	emitChat("increment", "room", "123", "live", "!count");
	QCoreApplication::processEvents();
	emitChat("wrong-channel", "elsewhere");
	emitChat("wrong-user", "room", "999");
	emitChat("replay", "room", "123", "replay");
	emitChat("wrong-command", "room", "123", "live", "!hide other");
	QCoreApplication::processEvents();
	check("nonmatching_refused", obs_sceneitem_visible(item));
	emitChat("good");
	check("queued_not_inline", obs_sceneitem_visible(item));
	QCoreApplication::processEvents();
	check("live_action", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
	emitChat("second-command", "room", "123", "live", "!other");
	QCoreApplication::processEvents();
	check("independent_cooldown", !obs_sceneitem_visible(other));
	obs_sceneitem_set_visible(other, true);
	obs_sceneitem_set_visible(item, true);
	QTimer::singleShot(1250, main, [=] {
		emitChat("gate-after-increment", "room", "123", "live", "!gate");
		QCoreApplication::processEvents();
		check("counter_condition_applied", !obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(other, true);
		emitChat("good");
		QCoreApplication::processEvents();
		check("duplicate_refused", obs_sceneitem_visible(item));
		emitChat("fresh");
		QCoreApplication::processEvents();
		check("fresh_action", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
		obs_sceneitem_set_visible(item, true);
		emitChat("cooldown");
		QCoreApplication::processEvents();
		check("cooldown_refused", obs_sceneitem_visible(item));
		QTimer::singleShot(1250, main, [=] {
			emitChat("pending-before-edit");
			pressAutomation(1);
			bool storedInspector = false;
			QTimer::singleShot(100, main, [&storedInspector] {
				if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
					auto *inspect = dialog->findChild<QPushButton *>("automation-variable-inspect");
					auto *snapshot = dialog->findChild<QPlainTextEdit *>("automation-variable-snapshot");
					if (inspect && snapshot) {
						inspect->click();
						storedInspector = snapshot->isVisible() && snapshot->isReadOnly() &&
								  snapshot->toPlainText() == "points = 2";
					}
					emitChat("during-edit");
					pressAutomation(1);
					dialog->reject();
				}
			});
			menu->trigger();
			QCoreApplication::processEvents();
			check("editing_cancels_pending_and_shows_stored_variable",
			      obs_sceneitem_visible(item) && storedInspector &&
				      inspectAutomationTrace(main, {"No matching rule: 3", "Duplicate event: 1",
				                                   "Non-live event: 1", "Rule cooldown: 1", "Action applied:"}));
			QCoreApplication::processEvents();
			check("hotkey_editing_cancels_pending", obs_sceneitem_visible(other));
			const auto id = automationHotkey(1);
			if (id != OBS_INVALID_HOTKEY_ID)
				obs_hotkey_trigger_routed_callback(id, false);
			QCoreApplication::processEvents();
			QCoreApplication::processEvents();
			check("hotkey_release_ignored", obs_sceneitem_visible(other));
			pressAutomation(1);
			QCoreApplication::processEvents();
			QCoreApplication::processEvents();
			check("hotkey_after_edit", !obs_sceneitem_visible(other));
			obs_sceneitem_set_visible(other, true);
			emitChat("after-edit");
			QCoreApplication::processEvents();
			check("cancel_keeps_rule", !obs_sceneitem_visible(item));
			obs_sceneitem_set_visible(item, true);
			const QString path = QDir::home().filePath("sequence.json");
			QFile file(path);
			const QJsonArray events{QJsonObject{{"id", "first"},
							    {"time", 0},
							    {"type", 5},
							    {"data", target},
							    {"color", "#ffffff"}},
						QJsonObject{{"id", "second"},
							    {"time", 800},
							    {"type", 5},
							    {"data", otherTarget},
							    {"color", "#ffffff"}}};
			check("sequence_fixture",
			      file.open(QIODevice::WriteOnly) &&
				      file.write(QJsonDocument(QJsonObject{{"events", events},
									   {"settings", QJsonObject{{"loop", false},
												    {"endTime", 1.1}}}})
							 .toJson()) > 0);
			file.close();
			const QString queuedPath = QDir::home().filePath("queued.json");
			auto queuedEvents = events;
			for (int i = 0; i < queuedEvents.size(); ++i) {
				auto cue = queuedEvents.at(i).toObject();
				cue["type"] = 4;
				queuedEvents.replace(i, cue);
			}
			QFile queuedFile(queuedPath);
			check("queue_fixture",
			      queuedFile.open(QIODevice::WriteOnly) &&
				      queuedFile.write(
					      QJsonDocument(QJsonObject{{"events", queuedEvents},
									{"settings", QJsonObject{{"loop", false},
												 {"endTime", 1.1}}}})
						      .toJson()) > 0);
			queuedFile.close();
			QTimer::singleShot(100, main, [=] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				if (!dialog) {
					check("sequence_editor", false);
					return;
				}
				auto *kind = dialog->findChild<QComboBox *>("chat-trigger-kind");
				auto *pathEdit = dialog->findChild<QLineEdit *>("chat-trigger-sequence");
				auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
				const bool found = kind && pathEdit && add && kind->findData("timeline") >= 0;
				check("sequence_editor", found);
				if (!found) {
					dialog->reject();
					return;
				}
				add->click();
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
				dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
				dialog->findChild<QLineEdit *>("chat-trigger-command")->setText("!sequence");
				kind->setCurrentIndex(kind->findData("timeline"));
				pathEdit->setText(path);
				auto *queue = dialog->findChild<QComboBox *>("chat-trigger-queue");
				check("queue_editor", queue && queue->findData("fifo") >= 0);
				if (queue && queue->findData("fifo") >= 0) {
					add->click();
					dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
					dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
					dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
					dialog->findChild<QLineEdit *>("chat-trigger-command")->setText("!queued");
					kind->setCurrentIndex(kind->findData("timeline"));
					pathEdit->setText(queuedPath);
					queue->setCurrentIndex(queue->findData("fifo"));
					auto *op = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
					if (op) {
						op->setCurrentIndex(op->findData("=="));
						dialog->findChild<QLineEdit *>("chat-trigger-condition-name")
							->setText("points");
						dialog->findChild<QSpinBox *>("chat-trigger-condition-value")
							->setValue(2);
					}
				}
				auto *trigger = dialog->findChild<QComboBox *>("chat-trigger-source");
				auto *slot = dialog->findChild<QComboBox *>("chat-trigger-hotkey-slot");
				if (trigger && slot) {
					add->click();
					dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
					trigger->setCurrentIndex(trigger->findData("hotkey"));
					slot->setCurrentIndex(slot->findData(2));
					kind->setCurrentIndex(kind->findData("timeline"));
					pathEdit->setText(queuedPath);
					queue->setCurrentIndex(queue->findData("fifo"));
				}
				dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
			});
			menu->trigger();
			// Edit the approved local file after saving the rule. The new cue
			// must be accepted by the same unattended admission path.
			auto extended = events;
			const auto parameter = QString::fromUtf8(QJsonDocument(QJsonObject{{"version", 1},
											   {"sourceUuid", target},
											   {"filterUuid", ""},
											   {"domain", "transform"},
											   {"key", "rotation"},
											   {"type", "float"},
											   {"value", 90}})
									 .toJson(QJsonDocument::Compact));
			extended.append(QJsonObject{{"id", "rotate"},
						    {"time", 0},
						    {"type", 14},
						    {"data", parameter},
						    {"color", "#ffffff"}});
			const auto width = QString::fromUtf8(
				QJsonDocument(
					QJsonObject{{"version", 1},
						    {"sourceUuid", QString::fromUtf8(obs_source_get_uuid(source))},
						    {"filterUuid", ""},
						    {"domain", ""},
						    {"key", "width"},
						    {"type", "int"},
						    {"value", 640}})
					.toJson(QJsonDocument::Compact));
			extended.append(QJsonObject{{"id", "width"},
						    {"time", 0},
						    {"type", 14},
						    {"data", width},
						    {"color", "#ffffff"}});
			auto *filter = obs_source_create_private("color_filter_v2", "Sequence filter", nullptr);
			auto *media = obs_source_create("ffmpeg_source", "Sequence audio", nullptr, nullptr);
			check("ramp_fixtures", filter && media);
			if (!filter || !media) {
				if (filter)
					obs_source_release(filter);
				if (media)
					obs_source_release(media);
				main->close();
				return;
			}
			obs_source_filter_add(source, filter);
			obs_scene_add(scene, media);
			auto addParameter = [&](const QString &id, const QString &sourceId, const QString &filterId,
						const QString &domain, const QString &key, double start, double end,
						bool ramp) {
				QJsonObject binding{{"version", ramp ? 2 : 1},
						    {"sourceUuid", sourceId},
						    {"filterUuid", filterId},
						    {"domain", domain},
						    {"key", key},
						    {"type", "float"},
						    {"value", start}};
				QJsonObject cue{{"id", id}, {"time", 0}, {"type", 14}, {"color", "#ffffff"}};
				if (ramp) {
					binding["endValue"] = end;
					binding["easing"] = "linear";
					cue["hasDuration"] = true;
					cue["duration"] = 800;
				}
				cue["data"] = QString::fromUtf8(QJsonDocument(binding).toJson(QJsonDocument::Compact));
				extended.append(cue);
			};
			addParameter("position-ramp", otherTarget, "", "transform", "position-x", 0, 400, true);
			addParameter("volume-ramp", QString::fromUtf8(obs_source_get_uuid(media)), "", "mixer",
				     "timeline:mixer:volume", 10, 80, true);
			addParameter("contrast", QString::fromUtf8(obs_source_get_uuid(source)),
				     QString::fromUtf8(obs_source_get_uuid(filter)), "", "contrast", 0.25, 0, false);
			extended.append(
				QJsonObject{{"id", "filter-off"},
					    {"time", 800},
					    {"type", 7},
					    {"data", QString("filter:v1:%1:%2")
							     .arg(QString::fromUtf8(obs_source_get_uuid(source)),
								  QString::fromUtf8(obs_source_get_uuid(filter)))},
					    {"color", "#ffffff"}});
			auto faderPosition = [media] {
				auto *fader = obs_fader_create(OBS_FADER_LOG);
				obs_fader_set_mul(fader, obs_source_get_volume(media));
				const double result = obs_fader_get_deflection(fader) * 100;
				obs_fader_destroy(fader);
				return result;
			};
			QFile extendedFile(path);
			check("parameter_fixture",
			      extendedFile.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
				      extendedFile.write(
					      QJsonDocument(QJsonObject{{"events", extended},
									{"settings", QJsonObject{{"loop", false},
												 {"endTime", 1.1}}}})
						      .toJson()) > 0);
			extendedFile.close();
			emitChat("sequence-run", "room", "123", "live", "!sequence");
			QTimer::singleShot(250, main, [=] {
				check("sequence_first", !obs_sceneitem_visible(item) && obs_sceneitem_visible(other));
				obs_transform_info first{}, second{};
				obs_sceneitem_get_info2(item, &first);
				obs_sceneitem_get_info2(other, &second);
				check("sequence_rotation", first.rot == 90 && second.rot == 0);
				check("ramp_midpoint", second.pos.x > 0 && second.pos.x < 400);
				check("mixer_midpoint", faderPosition() > 10 && faderPosition() < 80);
				auto *filterSettings = obs_source_get_settings(filter);
				check("filter_point",
				      qAbs(obs_data_get_double(filterSettings, "contrast") - 0.25) < 0.0001);
				obs_data_release(filterSettings);
				auto *settings = obs_source_get_settings(source);
				check("sequence_width", obs_data_get_int(settings, "width") == 640);
				obs_data_release(settings);
				QTimer::singleShot(900, main, [=] {
					check("sequence_second",
					      !obs_sceneitem_visible(item) && !obs_sceneitem_visible(other));
					obs_sceneitem_set_visible(item, true);
					obs_sceneitem_set_visible(other, true);
					obs_transform_info completed{};
					obs_sceneitem_get_info2(other, &completed);
					check("ramp_endpoint", qAbs(completed.pos.x - 400) < 0.01);
					check("mixer_endpoint", qAbs(faderPosition() - 80) < 0.02);
					check("filter_disabled", !obs_source_enabled(filter));
					emitChat("sequence-cancel", "room", "123", "live", "!sequence");
					emitChat("cancel-queued", "room", "123", "live", "!queued");
					QTimer::singleShot(250, main, [=] {
						QTimer::singleShot(100, main, [] {
							if (auto *dialog = qobject_cast<QDialog *>(
								    QApplication::activeModalWidget()))
								dialog->reject();
						});
						menu->trigger();
						obs_transform_info stopped{};
						obs_sceneitem_get_info2(other, &stopped);
						const double stoppedFader = faderPosition();
						QTimer::singleShot(900, main, [=] {
							obs_transform_info after{};
							obs_sceneitem_get_info2(other, &after);
							check("ramp_cancelled", stopped.pos.x > 0 &&
											stopped.pos.x < 400 &&
											stopped.pos.x == after.pos.x);
							check("mixer_cancelled",
							      stoppedFader > 10 && stoppedFader < 80 &&
								      qAbs(faderPosition() - stoppedFader) < 0.001);
							check("sequence_cancelled",
							      !obs_sceneitem_visible(item) &&
								      obs_sceneitem_visible(other));
							obs_sceneitem_set_visible(item, true);
							// An edited file must be validated again before admission.
							const auto writeSequence = [&](bool loop, QJsonArray cues) {
								QFile out(path);
								return out.open(QIODevice::WriteOnly |
										QIODevice::Truncate) &&
								       out.write(
									       QJsonDocument(
										       QJsonObject{
											       {"events", cues},
											       {"settings",
												QJsonObject{{"loop",
													     loop},
													    {"endTime",
													     1.1}}}})
										       .toJson()) > 0;
							};
							check("loop_fixture", writeSequence(true, events));
							emitChat("loop-refused", "room", "123", "live", "!sequence");
							QTimer::singleShot(1300, main, [=] {
								check("loop_refused",
								      obs_sceneitem_visible(item) &&
									      obs_sceneitem_visible(other));
								const auto write = [&](const QJsonArray &cues) {
									QFile file(path);
									return file.open(QIODevice::WriteOnly |
											 QIODevice::Truncate) &&
									       file.write(
										       QJsonDocument(
											       QJsonObject{
												       {"events", cues},
												       {"settings",
													QJsonObject{
														{"loop",
														 false},
														{"endTime",
														 1.1}}}})
											       .toJson()) > 0;
								};
								auto invalid = events;
								auto first = invalid.at(0).toObject();
								first["data"] = "Chat target";
								invalid.replace(0, first);
								check("name_fixture", write(invalid));
								emitChat("name-refused", "room", "123", "live",
									 "!sequence");
								QTimer::singleShot(1300, main, [=] {
									check("name_refused",
									      obs_sceneitem_visible(item) &&
										      obs_sceneitem_visible(other));
									auto bad = extended;
									auto cue = bad.at(2).toObject();
									auto data =
										QJsonDocument::fromJson(
											cue["data"].toString().toUtf8())
											.object();
									data["value"] = 99999;
									cue["data"] = QString::fromUtf8(
										QJsonDocument(data).toJson(
											QJsonDocument::Compact));
									bad.replace(2, cue);
									QFile badFile(path);
									check("range_fixture",
									      badFile.open(QIODevice::WriteOnly |
											   QIODevice::Truncate) &&
										      badFile.write(
											      QJsonDocument(
												      QJsonObject{
													      {"events",
													       bad},
													      {"settings",
													       QJsonObject{
														       {"loop",
															false},
														       {"endTime",
															1.1}}}})
												      .toJson()) > 0);
									badFile.close();
									emitChat("range-refused", "room", "123", "live",
										 "!sequence");
									QTimer::singleShot(1300, main, [=] {
										check("range_refused",
										      obs_sceneitem_visible(item) &&
											      obs_sceneitem_visible(
												      other));
										auto badRamp = extended;
										auto rampCue = badRamp.at(4).toObject();
										auto rampData =
											QJsonDocument::fromJson(
												rampCue["data"]
													.toString()
													.toUtf8())
												.object();
										rampData["endValue"] = 99999;
										rampCue["data"] = QString::fromUtf8(
											QJsonDocument(rampData).toJson(
												QJsonDocument::Compact));
										badRamp.replace(4, rampCue);
										QFile badRampFile(path);
										check("ramp_range_fixture",
										      badRampFile.open(
											      QIODevice::WriteOnly |
											      QIODevice::Truncate) &&
											      badRampFile.write(
												      QJsonDocument(
													      QJsonObject{
														      {"events",
														       badRamp},
														      {"settings",
														       QJsonObject{
															       {"loop",
																false},
															       {"endTime",
																1.1}}}})
													      .toJson()) >
												      0);
										badRampFile.close();
										emitChat("ramp-range-refused", "room",
											 "123", "live", "!sequence");
										QTimer::singleShot(1300, main, [=] {
											check("ramp_range_refused",
											      obs_sceneitem_visible(
												      item) &&
												      obs_sceneitem_visible(
													      other));
											QFile restore(path);
											check("restore_fixture",
											      restore.open(
												      QIODevice::WriteOnly |
												      QIODevice::
													      Truncate) &&
												      restore.write(
													      QJsonDocument(
														      QJsonObject{
															      {"events",
															       extended},
															      {"settings",
															       QJsonObject{
																       {"loop",
																	false},
																       {"endTime",
																	1.1}}}})
														      .toJson()) >
													      0);
											restore.close();
											obs_frontend_save();
											obs_source_release(filter);
											obs_source_release(media);
											obs_scene_release(scene);
											obs_source_release(source);
											main->close();
										});
									});
								});
							});
						});
					});
				});
			});
		});
	});
}
static void streamerbotProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	auto *source = obs_source_create("color_source_v3", "Streamer.bot probe source", nullptr, nullptr);
	auto *scene = obs_scene_create("Streamer.bot probe scene");
	auto *item = scene && source ? obs_scene_add(scene, source) : nullptr;
	check("streamerbot_fixture", item && menu);
	if (!item || !menu) {
		if (scene) obs_scene_release(scene);
		if (source) obs_source_release(source);
		main->close();
		return;
	}
	obs_sceneitem_set_visible(item, true);
	const auto target = QString("scene-item:v1:%1:%2:%3")
		.arg(QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene))))
		.arg(obs_sceneitem_get_id(item))
		.arg(QString::fromUtf8(obs_source_get_uuid(source)));
	QTimer::singleShot(100, main, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		check("streamerbot_editor", dialog != nullptr);
		if (!dialog) return;
		dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
		dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
		dialog->findChild<QLineEdit *>("chat-trigger-command")->setText("!hide");
		dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
		auto *box = dialog->findChild<QComboBox *>("chat-trigger-target");
		box->setCurrentIndex(box->findData(target));
		dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
	});
	menu->trigger();
	const QDir dir(qEnvironmentVariable("STREAMERBOT_PROBE_DIR"));
	auto mark = [&](const QString &name) {
		QFile file(dir.filePath(name));
		return file.open(QIODevice::WriteOnly) && file.write("1") == 1;
	};
	auto wait = [&](const std::function<bool()> &condition, int timeout = 5000) {
		QElapsedTimer timer;
		timer.start();
		while (!condition() && timer.elapsed() < timeout) {
			QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
			QThread::msleep(10);
		}
		return condition();
	};
	auto settle = [&](int duration) {
		QElapsedTimer timer;
		timer.start();
		wait([&] { return timer.elapsed() >= duration; }, duration + 100);
	};
	emitChat("native-should-not-dispatch", "room", "123", "live", "!hide");
	settle(150);
	check("streamerbot_native_reserved", obs_sceneitem_visible(item));
	check("streamerbot_invalid_sent", mark("invalid-request") && wait([&] { return dir.exists("invalid-sent"); }));
	settle(200);
	check("streamerbot_invalid_refused", obs_sceneitem_visible(item));
	check("streamerbot_live_dispatched", mark("valid-request") && wait([&] { return !obs_sceneitem_visible(item); }));
	obs_sceneitem_set_visible(item, true);
	settle(1200);
	check("streamerbot_duplicate_sent", mark("duplicate-request") && wait([&] { return dir.exists("duplicate-sent"); }));
	settle(200);
	check("streamerbot_duplicate_refused", obs_sceneitem_visible(item));
	check("streamerbot_fresh_dispatched", mark("fresh-request") && wait([&] { return !obs_sceneitem_visible(item); }));
	obs_scene_release(scene);
	obs_source_release(source);
	main->close();
}

static void filterActionProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("FILTER_ACTION_RESTART");
	auto *source = restart ? obs_get_source_by_name("Filter automation target")
			       : obs_source_create("color_source_v3", "Filter automation target", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Filter automation scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Filter automation scene");
	if (!restart && scene && source)
		obs_scene_add(scene, source);
	auto getFilter = [&](const char *name) {
		auto *filter = !source   ? nullptr
			       : restart ? obs_source_get_filter_by_name(source, name)
					 : obs_source_create_private("color_filter_v2", name, nullptr);
		if (filter && !restart)
			obs_source_filter_add(source, filter);
		return filter;
	};
	auto *first = getFilter("Automation first");
	auto *second = getFilter("Automation second");
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("filter_action_fixture", source && scene && first && second && menu);
	if (!source || !scene || !first || !second || !menu) {
		main->close();
		return;
	}
	auto key = [source](obs_source_t *filter) {
		return QString("filter:v1:%1:%2")
			.arg(QString::fromUtf8(obs_source_get_uuid(source)),
			     QString::fromUtf8(obs_source_get_uuid(filter)));
	};
	if (!restart) {
		QTimer::singleShot(100, main, [=] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
			auto *target = dialog ? dialog->findChild<QComboBox *>("chat-trigger-target") : nullptr;
			auto *thenKind = dialog ? dialog->findChild<QComboBox *>("automation-then-1-kind") : nullptr;
			auto *thenTarget = dialog ? dialog->findChild<QComboBox *>("automation-then-1-target")
						  : nullptr;
			const bool found = kind && target && thenKind && thenTarget && kind->findData("filter") >= 0 &&
					   thenKind->findData("filter") >= 0 && target->findData(key(first)) >= 0 &&
					   thenTarget->findData(key(second)) >= 0;
			check("filter_action_editor", found);
			if (!found) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto configure = [&](const char *cmd) {
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
				dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
				dialog->findChild<QLineEdit *>("chat-trigger-command")->setText(cmd);
			};
			auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
			configure("!direct");
			kind->setCurrentIndex(kind->findData("filter"));
			target->setCurrentIndex(target->findData(key(first)));
			dialog->findChild<QSpinBox *>("automation-then-count")->setValue(1);
			thenKind->setCurrentIndex(thenKind->findData("filter"));
			thenTarget->setCurrentIndex(thenTarget->findData(key(second)));
			add->click();
			configure("!set");
			kind->setCurrentIndex(kind->findData("counter"));
			dialog->findChild<QLineEdit *>("chat-trigger-variable")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-variable-value")->setValue(0);
			add->click();
			configure("!branch");
			kind->setCurrentIndex(kind->findData("filter"));
			target->setCurrentIndex(target->findData(key(first)));
			auto *op = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
			op->setCurrentIndex(op->findData(">="));
			dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(1);
			auto *otherwise = dialog->findChild<QComboBox *>("automation-else-kind");
			otherwise->setCurrentIndex(otherwise->findData("filter"));
			auto *otherTarget = dialog->findChild<QComboBox *>("automation-else-target");
			otherTarget->setCurrentIndex(otherTarget->findData(key(second)));
			dialog->findChild<QComboBox *>("automation-else-visible")->setCurrentIndex(1);
			QTimer::singleShot(1500, dialog, [dialog] { dialog->reject(); });
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
	}
	obs_source_set_enabled(first, true);
	obs_source_set_enabled(second, true);
	emitChat("filter-direct", "room", "123", "live", "!direct");
	QCoreApplication::processEvents();
	check("filter_primary_and_followup", !obs_source_enabled(first) && !obs_source_enabled(second));
	emitChat("filter-set", "room", "123", "live", "!set");
	QCoreApplication::processEvents();
	emitChat("filter-branch", "room", "123", "live", "!branch");
	QCoreApplication::processEvents();
	check("filter_alternate_exact", !obs_source_enabled(first) && obs_source_enabled(second));
	if (restart) {
		// Removing the second target must refuse the entire chain before
		// touching its still-available first target.
		QEventLoop cooldown;
		QTimer::singleShot(1100, &cooldown, &QEventLoop::quit);
		cooldown.exec();
		obs_source_filter_remove(source, second);
		obs_source_set_enabled(first, true);
		emitChat("filter-stale", "room", "123", "live", "!direct");
		QCoreApplication::processEvents();
		check("filter_stale_chain_refused", obs_source_enabled(first));
	}
	obs_frontend_save();
	obs_source_release(first);
	obs_source_release(second);
	if (restart)
		obs_source_release(sceneSource);
	else
		obs_scene_release(scene);
	obs_source_release(source);
	main->close();
}

static void parameterActionProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("PARAMETER_ACTION_RESTART");
	auto *source = restart ? obs_get_source_by_name("Parameter automation target")
			       : obs_source_create("color_source_v3", "Parameter automation target", nullptr, nullptr);
	auto *sceneSource = restart ? obs_get_source_by_name("Parameter automation scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Parameter automation scene");
	if (!restart && scene && source)
		obs_scene_add(scene, source);
	auto getFilter = [&](const char *name) {
		auto *filter = !source   ? nullptr
			       : restart ? obs_source_get_filter_by_name(source, name)
					 : obs_source_create_private("color_filter_v2", name, nullptr);
		if (filter && !restart)
			obs_source_filter_add(source, filter);
		return filter;
	};
	auto *first = getFilter("Parameter first");
	auto *second = getFilter("Parameter second");
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("parameter_action_fixture", source && scene && first && second && menu);
	if (!source || !scene || !first || !second || !menu) {
		main->close();
		return;
	}
	auto read = [](obs_source_t *filter) {
		auto *settings = obs_source_get_settings(filter);
		const auto result = obs_data_get_double(settings, "contrast");
		obs_data_release(settings);
		return result;
	};
	auto set = [](obs_source_t *filter, double value) {
		auto *settings = obs_data_create();
		obs_data_set_double(settings, "contrast", value);
		obs_source_update(filter, settings);
		obs_data_release(settings);
	};
	auto near = [](double x, double y) {
		return std::abs(x - y) < 0.011;
	};
	if (!restart) {
		QTimer::singleShot(100, main, [=] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
			auto *thenKind = dialog ? dialog->findChild<QComboBox *>("automation-then-1-kind") : nullptr;
			const bool found = kind && thenKind && kind->findData("parameter") >= 0 &&
					   thenKind->findData("parameter") >= 0;
			check("parameter_action_editor", found);
			if (!found) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto define = [&](const char *buttonName, const QString &filter, double value) {
				auto *button = dialog->findChild<QPushButton *>(buttonName);
				if (!button)
					return false;
				bool ok = false;
				QObject context;
				QTimer::singleShot(100, &context, [&] {
					auto *picker = qobject_cast<QDialog *>(QApplication::activeModalWidget());
					auto *target = picker ? picker->findChild<QComboBox *>("macro-parameter-target")
							      : nullptr;
					auto *property =
						picker ? picker->findChild<QComboBox *>("macro-parameter-property")
						       : nullptr;
					auto *spin =
						picker ? picker->findChild<QDoubleSpinBox *>("parameter-defined-value")
						       : nullptr;
					if (target && property && spin) {
						for (int i = 0; i < target->count(); ++i)
							if (target->itemText(i).contains(filter)) {
								target->setCurrentIndex(i);
								break;
							}
						for (int i = 0; i < property->count(); ++i)
							if (property->itemText(i).contains("contrast",
											   Qt::CaseInsensitive)) {
								property->setCurrentIndex(i);
								spin->setValue(value);
								ok = near(spin->value(), value);
								break;
							}
					}
					if (picker && picker != dialog) {
						if (ok)
							picker->findChild<QDialogButtonBox *>()
								->button(QDialogButtonBox::Ok)
								->click();
						else
							picker->reject();
					}
				});
				button->click();
				return ok;
			};
			auto configure = [&](const char *cmd) {
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
				dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
				dialog->findChild<QLineEdit *>("chat-trigger-command")->setText(cmd);
			};
			auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
			configure("!direct");
			kind->setCurrentIndex(kind->findData("parameter"));
			dialog->findChild<QSpinBox *>("automation-then-count")->setValue(1);
			thenKind->setCurrentIndex(thenKind->findData("parameter"));
			const bool primary = define("automation-parameter", "Parameter first", .25);
			const bool follow = define("automation-then-1-parameter", "Parameter second", .5);
			add->click();
			configure("!set");
			kind->setCurrentIndex(kind->findData("counter"));
			dialog->findChild<QLineEdit *>("chat-trigger-variable")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-variable-value")->setValue(0);
			add->click();
			configure("!branch");
			kind->setCurrentIndex(kind->findData("parameter"));
			const bool branch = define("automation-parameter", "Parameter first", .75);
			auto *op = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
			op->setCurrentIndex(op->findData(">="));
			dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(1);
			auto *otherwise = dialog->findChild<QComboBox *>("automation-else-kind");
			otherwise->setCurrentIndex(otherwise->findData("parameter"));
			const bool alternate = define("automation-else-parameter", "Parameter second", -.25);
			check("parameter_action_picker", primary && follow && branch && alternate);
			QTimer::singleShot(1500, dialog, [dialog] { dialog->reject(); });
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
	}
	set(first, 0);
	set(second, 0);
	emitChat("parameter-direct", "room", "123", "live", "!direct");
	QCoreApplication::processEvents();
	check("parameter_primary_and_followup", near(read(first), .25) && near(read(second), .5));
	emitChat("parameter-set", "room", "123", "live", "!set");
	QCoreApplication::processEvents();
	emitChat("parameter-branch", "room", "123", "live", "!branch");
	QCoreApplication::processEvents();
	check("parameter_alternate_exact", near(read(first), .25) && near(read(second), -.25));
	if (restart) {
		QEventLoop cooldown;
		QTimer::singleShot(1100, &cooldown, &QEventLoop::quit);
		cooldown.exec();
		obs_source_filter_remove(source, second);
		set(first, 0);
		emitChat("parameter-stale", "room", "123", "live", "!direct");
		QCoreApplication::processEvents();
		check("parameter_stale_chain_refused", near(read(first), 0));
	}
	obs_frontend_save();
	obs_source_release(first);
	obs_source_release(second);
	if (restart)
		obs_source_release(sceneSource);
	else
		obs_scene_release(scene);
	obs_source_release(source);
	main->close();
}

static void sceneActionProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("SCENE_ACTION_RESTART");
	auto get = [restart](const char *name) {
		return restart ? obs_get_source_by_name(name) : obs_scene_get_source(obs_scene_create(name));
	};
	auto *first = get("Automation scene first");
	auto *second = get(restart ? "Automation scene renamed" : "Automation scene second");
	auto *third = get("Automation scene third");
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	QCoreApplication::processEvents();
	check("scene_action_fixture", first && second && third && menu);
	if (!first || !second || !third || !menu) {
		main->close();
		return;
	}
	auto key = [](obs_source_t *scene) {
		return QString("scene:v1:") + QString::fromUtf8(obs_source_get_uuid(scene));
	};
	auto isCurrent = [](obs_source_t *scene) {
		auto *current = obs_frontend_get_current_scene();
		const bool match = current == scene;
		if (current)
			obs_source_release(current);
		return match;
	};
	if (!restart) {
		QTimer::singleShot(100, main, [=] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
			auto *target = dialog ? dialog->findChild<QComboBox *>("chat-trigger-target") : nullptr;
			auto *thenKind = dialog ? dialog->findChild<QComboBox *>("automation-then-1-kind") : nullptr;
			auto *thenTarget = dialog ? dialog->findChild<QComboBox *>("automation-then-1-target")
						  : nullptr;
			const bool found = kind && target && thenKind && thenTarget && kind->findData("scene") >= 0 &&
					   thenKind->findData("scene") >= 0 && target->findData(key(second)) >= 0 &&
					   thenTarget->findData(key(third)) >= 0;
			check("scene_action_editor", found);
			if (!found) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto configure = [&](const char *cmd) {
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
				dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
				dialog->findChild<QLineEdit *>("chat-trigger-command")->setText(cmd);
			};
			auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
			configure("!direct");
			kind->setCurrentIndex(kind->findData("scene"));
			target->setCurrentIndex(target->findData(key(second)));
			add->click();
			configure("!chain");
			kind->setCurrentIndex(kind->findData("counter"));
			dialog->findChild<QLineEdit *>("chat-trigger-variable")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-variable-value")->setValue(0);
			dialog->findChild<QSpinBox *>("automation-then-count")->setValue(1);
			thenKind->setCurrentIndex(thenKind->findData("scene"));
			thenTarget->setCurrentIndex(thenTarget->findData(key(third)));
			add->click();
			configure("!branch");
			kind->setCurrentIndex(kind->findData("scene"));
			target->setCurrentIndex(target->findData(key(third)));
			auto *op = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
			op->setCurrentIndex(op->findData(">="));
			dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(1);
			auto *otherwise = dialog->findChild<QComboBox *>("automation-else-kind");
			otherwise->setCurrentIndex(otherwise->findData("scene"));
			auto *otherTarget = dialog->findChild<QComboBox *>("automation-else-target");
			otherTarget->setCurrentIndex(otherTarget->findData(key(first)));
			QTimer::singleShot(1500, dialog, [dialog] { dialog->reject(); });
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
		obs_source_set_name(second, "Automation scene renamed");
	}
	auto settle = [] {
		QEventLoop loop;
		QTimer::singleShot(500, &loop, &QEventLoop::quit);
		loop.exec();
	};
	obs_frontend_set_current_scene(first);
	settle();
	emitChat("scene-direct", "room", "123", "live", "!direct");
	settle();
	check("scene_primary_renamed", isCurrent(second));
	emitChat("scene-chain", "room", "123", "live", "!chain");
	settle();
	check("scene_followup", isCurrent(third));
	emitChat("scene-branch", "room", "123", "live", "!branch");
	settle();
	check("scene_alternate", isCurrent(first));
	if (restart) {
		// The same display name must not substitute for the removed UUID.
		obs_source_remove(second);
		auto *replacement = obs_scene_create("Automation scene renamed");
		settle();
		emitChat("scene-stale", "room", "123", "live", "!direct");
		settle();
		check("scene_removed_refused", isCurrent(first));
		if (replacement)
			obs_scene_release(replacement);
	}
	obs_frontend_save();
	obs_source_release(first);
	obs_source_release(second);
	obs_source_release(third);
	main->close();
}

static void mediaActionProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("MEDIA_ACTION_RESTART");
	auto *sceneSource = restart ? obs_get_source_by_name("Automation media scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Automation media scene");
	auto *settings = obs_data_create();
	obs_data_set_bool(settings, "is_local_file", true);
	obs_data_set_string(settings, "local_file", qPrintable(QDir::home().filePath("clip.mkv")));
	obs_data_set_bool(settings, "looping", false);
	obs_data_set_bool(settings, "restart_on_activate", false);
	obs_data_set_bool(settings, "close_when_inactive", false);
	auto *media = restart ? obs_get_source_by_name("Automation media renamed")
			      : obs_source_create("ffmpeg_source", "Automation media original", settings, nullptr);
	obs_data_release(settings);
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	check("media_action_fixture", scene && media && menu);
	if (!scene || !media || !menu) {
		main->close();
		return;
	}
	if (!restart)
		obs_scene_add(scene, media);
	obs_frontend_set_current_scene(obs_scene_get_source(scene));
	obs_source_media_stop(media);
	auto wait = [](int ms, const std::function<bool()> &predicate) {
		QElapsedTimer clock;
		clock.start();
		while (clock.elapsed() < ms) {
			QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
			if (predicate())
				return true;
			QThread::msleep(20);
		}
		return predicate();
	};
	auto state = [media](obs_media_state expected) {
		return obs_source_media_get_state(media) == expected;
	};
	const auto key = QString("media:v1:") + QString::fromUtf8(obs_source_get_uuid(media));
	if (!restart) {
		QTimer::singleShot(100, main, [=] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
			auto *target = dialog ? dialog->findChild<QComboBox *>("chat-trigger-target") : nullptr;
			auto *operation = dialog ? dialog->findChild<QComboBox *>("automation-media-action-operation")
						 : nullptr;
			auto *thenKind = dialog ? dialog->findChild<QComboBox *>("automation-then-1-kind") : nullptr;
			const bool found = kind && target && operation && thenKind && kind->findData("media") >= 0 &&
					   target->findData(key) >= 0 && thenKind->findData("media") >= 0;
			check("media_action_editor", found);
			if (!found) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto configure = [&](const char *cmd, const char *op) {
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
				dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
				dialog->findChild<QLineEdit *>("chat-trigger-command")->setText(cmd);
				kind->setCurrentIndex(kind->findData("media"));
				target->setCurrentIndex(target->findData(key));
				operation->setCurrentIndex(operation->findData(op));
			};
			auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
			configure("!restart", "restart");
			add->click();
			configure("!pause", "pause");
			dialog->findChild<QSpinBox *>("automation-then-count")->setValue(1);
			thenKind->setCurrentIndex(thenKind->findData("counter"));
			dialog->findChild<QLineEdit *>("automation-then-1-name")->setText("points");
			dialog->findChild<QSpinBox *>("automation-then-1-value")->setValue(1);
			add->click();
			configure("!resume", "resume");
			add->click();
			configure("!seek", "stop");
			auto *op = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
			op->setCurrentIndex(op->findData(">="));
			dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(2);
			auto *otherwise = dialog->findChild<QComboBox *>("automation-else-kind");
			otherwise->setCurrentIndex(otherwise->findData("media"));
			auto *otherTarget = dialog->findChild<QComboBox *>("automation-else-target");
			otherTarget->setCurrentIndex(otherTarget->findData(key));
			auto *otherOp = dialog->findChild<QComboBox *>("automation-else-media-action-operation");
			otherOp->setCurrentIndex(otherOp->findData("seek"));
			dialog->findChild<QDoubleSpinBox *>("automation-else-media-action-position")->setValue(6.0);
			add->click();
			configure("!stop", "stop");
			QTimer::singleShot(1500, dialog, [dialog] { dialog->reject(); });
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
		obs_source_set_name(media, "Automation media renamed");
	}
	wait(400, [] { return false; }); // Let the initial asynchronous stop settle.
	auto fire = [](const char *id, const char *command) {
		emitChat(id, "room", "123", "live", command);
	};
	fire("media-action-restart", "!restart");
	check("media_action_playing", wait(3000, [&] {
		      return state(OBS_MEDIA_STATE_PLAYING) && obs_source_media_get_time(media) > 500 &&
			     obs_source_media_get_time(media) < 3000;
	      }));
	fire("media-action-pause", "!pause");
	const bool paused = wait(2000, [&] { return state(OBS_MEDIA_STATE_PAUSED); });
	blog(LOG_INFO, "Media pause probe observed state %d", int(obs_source_media_get_state(media)));
	check("media_action_paused", paused);
	fire("media-action-resume", "!resume");
	check("media_action_resumed", wait(2000, [&] { return state(OBS_MEDIA_STATE_PLAYING); }));
	fire("media-action-seek", "!seek");
	const bool sought =
		wait(3000, [&] { return state(OBS_MEDIA_STATE_PLAYING) && obs_source_media_get_time(media) >= 5800; });
	blog(LOG_INFO, "Media seek probe observed position %lld ms, duration %lld ms",
	     (long long)obs_source_media_get_time(media), (long long)obs_source_media_get_duration(media));
	check("media_action_seek_alternate", sought);
	fire("media-action-stop", "!stop");
	check("media_action_stopped", wait(2000, [&] { return state(OBS_MEDIA_STATE_STOPPED); }));
	obs_frontend_save();
	obs_source_release(media);
	if (restart)
		obs_source_release(sceneSource);
	else
		obs_scene_release(scene);
	main->close();
}

static void morphActionProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	const bool restart = qEnvironmentVariableIsSet("MORPH_ACTION_RESTART");
	auto create = [restart](const char *type, const char *name, const char *uuid) {
		if (restart)
			return obs_get_source_by_name(name);
		auto *data = obs_data_create();
		obs_data_set_string(data, "id", type);
		obs_data_set_string(data, "name", name);
		obs_data_set_string(data, "uuid", uuid);
		auto *source = obs_load_source(data);
		obs_data_release(data);
		return source;
	};
	auto *source = create("color_source_v3", "Morph automation target", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
	auto *sceneSource = restart ? obs_get_source_by_name("Morph automation scene") : nullptr;
	auto *scene = restart ? (sceneSource ? obs_scene_from_source(sceneSource) : nullptr)
			      : obs_scene_create("Morph automation scene");
	auto filter = [&](const char *name, const char *uuid) {
		if (!source)
			return static_cast<obs_source_t *>(nullptr);
		if (restart)
			return obs_source_get_filter_by_name(source, name);
		auto *f = create("color_filter_v2", name, uuid);
		if (f)
			obs_source_filter_add(source, f);
		return f;
	};
	auto *first = filter("Morph first", "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");
	auto *second = filter("Morph second", "cccccccc-cccc-cccc-cccc-cccccccccccc");
	auto *menu = main->findChild<QAction *>("timeline-chat-triggers");
	auto *morphMenu = main->findChild<QAction *>("timeline-production-morph");
	check("morph_action_fixture", source && scene && first && second && menu && morphMenu);
	if (!source || !scene || !first || !second || !menu || !morphMenu) {
		main->close();
		return;
	}
	if (!restart)
		obs_scene_add(scene, source);
	obs_frontend_set_current_scene(obs_scene_get_source(scene));
	auto wait = [](int ms) {
		QEventLoop loop;
		QTimer::singleShot(ms, &loop, &QEventLoop::quit);
		loop.exec();
	};
	auto set = [](obs_source_t *f, double v) {
		auto *data = obs_data_create();
		obs_data_set_double(data, "contrast", v);
		obs_source_update(f, data);
		obs_data_release(data);
	};
	auto read = [](obs_source_t *f) {
		auto *data = obs_source_get_settings(f);
		const auto v = obs_data_get_double(data, "contrast");
		obs_data_release(data);
		return v;
	};
	auto endpoint = [&](double a, double b) {
		return std::abs(read(first) - a) < .011 && std::abs(read(second) - b) < .011;
	};
	const QString key = "morph:v1:instrument";
	if (!restart) {
		auto capture = [&](const char *slot) {
			bool ok = false;
			QObject context;
			QTimer::singleShot(100, &context, [&] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				auto *button = dialog ? dialog->findChild<QPushButton *>(slot) : nullptr;
				ok = button && button->isEnabled();
				if (ok)
					button->click();
				if (dialog)
					dialog->reject();
			});
			morphMenu->trigger();
			return ok;
		};
		set(first, .5);
		set(second, .25);
		wait(200);
		const bool a = capture("morph-capture-a");
		set(first, -.5);
		set(second, -.25);
		wait(200);
		const bool b = capture("morph-capture-b");
		check("morph_action_looks", a && b);
		QTimer::singleShot(100, main, [=] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			auto *kind = dialog ? dialog->findChild<QComboBox *>("chat-trigger-kind") : nullptr;
			auto *target = dialog ? dialog->findChild<QComboBox *>("chat-trigger-target") : nullptr;
			auto *thenKind = dialog ? dialog->findChild<QComboBox *>("automation-then-1-kind") : nullptr;
			const bool ok = kind && target && thenKind && kind->findData("morph") >= 0 &&
					target->findData(key) >= 0 && thenKind->findData("morph") >= 0;
			check("morph_action_editor", ok);
			if (!ok) {
				if (dialog)
					dialog->reject();
				return;
			}
			auto configure = [&](const char *cmd) {
				dialog->findChild<QCheckBox *>("chat-trigger-enabled")->setChecked(true);
				dialog->findChild<QLineEdit *>("chat-trigger-channel")->setText("room");
				dialog->findChild<QLineEdit *>("chat-trigger-user")->setText("123");
				dialog->findChild<QLineEdit *>("chat-trigger-command")->setText(cmd);
			};
			auto *add = dialog->findChild<QPushButton *>("chat-trigger-add");
			configure("!a");
			kind->setCurrentIndex(kind->findData("morph"));
			target->setCurrentIndex(target->findData(key));
			dialog->findChild<QSpinBox *>("automation-morph-duration")->setValue(800);
			add->click();
			configure("!b");
			kind->setCurrentIndex(kind->findData("counter"));
			dialog->findChild<QLineEdit *>("chat-trigger-variable")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-variable-value")->setValue(1);
			dialog->findChild<QSpinBox *>("automation-then-count")->setValue(1);
			thenKind->setCurrentIndex(thenKind->findData("morph"));
			auto *thenTarget = dialog->findChild<QComboBox *>("automation-then-1-target");
			thenTarget->setCurrentIndex(thenTarget->findData(key));
			auto *thenLook = dialog->findChild<QComboBox *>("automation-then-1-morph-look");
			thenLook->setCurrentIndex(thenLook->findData("b"));
			dialog->findChild<QSpinBox *>("automation-then-1-morph-duration")->setValue(600);
			add->click();
			configure("!branch");
			kind->setCurrentIndex(kind->findData("morph"));
			auto *primaryLook = dialog->findChild<QComboBox *>("automation-morph-look");
			primaryLook->setCurrentIndex(primaryLook->findData("b"));
			target->setCurrentIndex(target->findData(key));
			auto *op = dialog->findChild<QComboBox *>("chat-trigger-condition-op");
			op->setCurrentIndex(op->findData(">="));
			dialog->findChild<QLineEdit *>("chat-trigger-condition-name")->setText("points");
			dialog->findChild<QSpinBox *>("chat-trigger-condition-value")->setValue(2);
			auto *otherwise = dialog->findChild<QComboBox *>("automation-else-kind");
			otherwise->setCurrentIndex(otherwise->findData("morph"));
			auto *otherTarget = dialog->findChild<QComboBox *>("automation-else-target");
			otherTarget->setCurrentIndex(otherTarget->findData(key));
			dialog->findChild<QSpinBox *>("automation-else-morph-duration")->setValue(600);
			QTimer::singleShot(1500, dialog, [dialog] { dialog->reject(); });
			dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
		});
		menu->trigger();
	}
	set(first, -.5);
	set(second, -.25);
	wait(200);
	auto fire = [](const char *id, const char *cmd) {
		emitChat(id, "room", "123", "live", cmd);
	};
	fire("morph-a", "!a");
	wait(300);
	check("morph_action_intermediate", read(first) > -.5 && read(first) < .5);
	auto *module = obs_get_module("timeline");
	using Call = bool (*)(const char *, size_t, char *, size_t);
	auto call = module ? reinterpret_cast<Call>(os_dlsym(obs_get_module_lib(module), "timeline_native_action_v1"))
			   : nullptr;
	char *raw = obs_frontend_get_current_scene_collection();
	QJsonObject request{{"action", "morph.recall"},
			    {"collection", QString::fromUtf8(raw ? raw : "")},
			    {"target", key},
			    {"look", "b"},
			    {"durationMs", 600},
			    {"easing", "linear"}};
	bfree(raw);
	auto invoke = [&](const QJsonObject &r) {
		const auto bytes = QJsonDocument(r).toJson(QJsonDocument::Compact);
		char result[4096]{};
		return call && call(bytes.constData(), bytes.size(), result, sizeof result)
			       ? QJsonDocument::fromJson(result).object()
			       : QJsonObject{};
	};
	auto invalid = request;
	invalid["target"] = "morph:v1:missing";
	check("morph_action_other_target_refused", invoke(invalid)["error"] == "morph-unavailable-or-busy");
	synapse::MorphProgressV1 oldFrame{}, nextFrame{}, repeatedFrame{};
	const bool oldRead = synapse::read_morph_v1(oldFrame);
	const double beforeA = read(first), beforeB = read(second);
	const auto reversed = invoke(request);
	check("morph_action_retarget_submitted", reversed["ok"].toBool() && reversed["value"] == "submitted");
	check("morph_action_retarget_no_jump", endpoint(beforeA, beforeB));
	check("morph_action_retarget_new_session", oldRead && synapse::read_morph_v1(nextFrame) &&
		nextFrame.session != oldFrame.session && nextFrame.state == synapse::MorphRunning &&
		nextFrame.progress == 0);
	wait(220);
	const auto repeated = invoke(request);
	check("morph_action_repeat_no_restart", repeated["ok"].toBool() &&
		synapse::read_morph_v1(repeatedFrame) && repeatedFrame.session == nextFrame.session &&
		repeatedFrame.progress > 0);
	check("morph_action_retarget_intermediate", read(first) < beforeA && read(first) > -.5);
	wait(550);
	check("morph_action_retarget_endpoint", endpoint(-.5, -.25));
	fire("morph-primary-again", "!a");
	wait(950);
	check("morph_action_primary", endpoint(.5, .25));
	fire("morph-b", "!b");
	wait(850);
	check("morph_action_followup", endpoint(-.5, -.25));
	fire("morph-branch", "!branch");
	wait(850);
	check("morph_action_alternate", endpoint(.5, .25));
	auto *button = main->findChild<QPushButton *>("macro-morph-b");
	if (button)
		button->click();
	wait(850);
	check("morph_action_manual_widget", button && endpoint(-.5, -.25));
	auto *buttonA = main->findChild<QPushButton *>("macro-morph-a");
	if (buttonA)
		buttonA->click();
	wait(240);
	const auto widgetA = read(first), widgetB = read(second);
	if (button)
		button->click();
	check("morph_action_widget_retarget_no_jump", buttonA && button && widgetA > -.5 && widgetA < .5 &&
		endpoint(widgetA, widgetB));
	wait(800);
	check("morph_action_widget_retarget_endpoint", endpoint(-.5, -.25));
	auto direct = request;
	direct["look"] = "a";
	const auto admitted = invoke(direct);
	wait(850);
	check("morph_action_native_recall",
	      admitted["ok"].toBool() && admitted["value"] == "submitted" && endpoint(.5, .25));
	obs_source_filter_remove(source, second);
	check("morph_action_missing_refused",
	      invoke(request)["error"] == "morph-unavailable-or-busy" && std::abs(read(first) - .5) < .011);
	obs_source_filter_add(source, second);
	obs_frontend_save();
	obs_source_release(first);
	obs_source_release(second);
	obs_source_release(source);
	if (restart)
		obs_source_release(sceneSource);
	else
		obs_scene_release(scene);
	main->close();
}

static void rhythmPersistenceProbe()
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	QAction *menu = nullptr;
	for (auto *action : main->findChildren<QAction *>())
		if (action->text() == "Timeline Rhythm Triggers") {
			menu = action;
			break;
		}
	check("rhythm_menu", menu != nullptr);
	if (menu && qEnvironmentVariableIsSet("RHYTHM_EDIT")) {
		QTimer::singleShot(100, main, [] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			check("rhythm_editor", dialog != nullptr);
			if (!dialog)
				return;
			auto *buttons = dialog->findChild<QDialogButtonBox *>();
			if (qEnvironmentVariableIsSet("RHYTHM_REPLACE"))
				buttons->button(QDialogButtonBox::Save)->click();
			else
				dialog->reject();
		});
		menu->trigger();
	}
	obs_frontend_save();
	main->close();
}
static bool frontendExited = false;
static void frontend(enum obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_EXIT)
		frontendExited = true;
	if (e == OBS_FRONTEND_EVENT_FINISHED_LOADING)
		QTimer::singleShot(1800, qApp,
				   qEnvironmentVariableIsSet("MORPH_ACTION_PROBE")         ? morphActionProbe
				   : qEnvironmentVariableIsSet("MEDIA_ACTION_PROBE")       ? mediaActionProbe
				   : qEnvironmentVariableIsSet("SCENE_ACTION_PROBE")       ? sceneActionProbe
				   : qEnvironmentVariableIsSet("PARAMETER_ACTION_PROBE")   ? parameterActionProbe
				   : qEnvironmentVariableIsSet("FILTER_ACTION_PROBE")      ? filterActionProbe
				   : qEnvironmentVariableIsSet("STREAMERBOT_PROBE")        ? streamerbotProbe
				   : qEnvironmentVariableIsSet("RHYTHM_PERSISTENCE_PROBE") ? rhythmPersistenceProbe
				   : qEnvironmentVariableIsSet("TAIL_PROBE")               ? sequenceTailProbe
				   : qEnvironmentVariableIsSet("CHAIN_PROBE")              ? actionChainProbe
				   : qEnvironmentVariableIsSet("BRANCH_PROBE")             ? branchProbe
				   : qEnvironmentVariableIsSet("WORKFLOW_EDITOR_PROBE")    ? workflowEditorProbe
				   : qEnvironmentVariableIsSet("MEDIA_EVENT_PROBE")        ? mediaEventProbe
				   : qEnvironmentVariableIsSet("LIFECYCLE_PROBE")          ? lifecycleProbe
				   : qEnvironmentVariableIsSet("VIEWER_COUNTER_PROBE")     ? viewerCounterProbe
				   : qEnvironmentVariableIsSet("REWARD_PROBE")             ? rewardProbe
				   : qEnvironmentVariableIsSet("TIMER_PROBE")              ? timerProbe
											   : probe);
}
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
	if (!frontendExited)
		obs_frontend_remove_event_callback(frontend, nullptr);
}
