#include "crowd-activity.h"
#include <QCoreApplication>
#include <cstdio>
int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	CrowdActivity crowd("twitch", "room");
	int failures = 0;
	auto check = [&](const char *name, bool ok) {
		std::printf("%s=%d\n", name, ok);
		failures += !ok;
	};
	auto message = [](QString id, QString user, QString origin = "live", QString room = "room", bool emote = true,
			  qint64 stamp = 100000) {
		QJsonObject actor{{"id", user}, {"platform", "twitch"}, {"username", user}};
		return QJsonObject{
			{"type", "message"},
			{"id", id},
			{"platform", "twitch"},
			{"channelName", room},
			{"origin", origin},
			{"timestamp", stamp},
			{"user", actor},
			{"message",
			 QJsonObject{{"id", id},
				     {"platform", "twitch"},
				     {"channelName", room},
				     {"user", actor},
				     {"fragments",
				      QJsonArray{QJsonObject{{"type", emote ? "emote" : "text"},
							     {"emote",
							      QJsonObject{{"id", "e"}, {"provider", "twitch"}}}}}}}}};
	};
	auto observe = [&](QJsonObject event, qint64 mono = 0) {
		return crowd.observe(event, 100000, mono);
	};
	check("first", observe(message("1", "a")) && crowd.count(0) == 1);
	check("duplicate", !observe(message("1", "b")) && crowd.count(0) == 1);
	check("single_viewer", observe(message("2", "a")) && crowd.count(0) == 1);
	check("replay_rejected", !observe(message("3", "b", "replay")));
	check("wrong_scope", !observe(message("3", "b", "live", "elsewhere")));
	check("plain_text", !observe(message("3", "b", "live", "room", false)));
	check("stale", !observe(message("3", "b", "live", "room", true, 80000)));
	check("distinct", observe(message("3", "b"), 100) && crowd.count(100) == 2);
	check("identity_required", !observe(message("4", "")));
	QJsonObject deletion{{"type", "message-delete"}, {"platform", "twitch"},
			     {"channelName", "room"},    {"origin", "live"},
			     {"timestamp", 100000},      {"data", QJsonObject{{"messageId", "3"}}}};
	check("moderation_removes", observe(deletion, 200) && crowd.count(200) == 1);
	check("deleted_replay", !observe(message("3", "b"), 300));
	check("expiry", crowd.count(8100) == 0);
	check("saturation", CrowdActivity::level(20, 5) == 1.0 && CrowdActivity::level(1, 5) == 0.0 &&
				    CrowdActivity::level(3, 5) == 0.6);
	check("attack", CrowdActivity::smooth(0, 1) == 0.25);
	check("release", CrowdActivity::smooth(1, 0) == 0.875);
	CrowdActivity moderation("twitch", "room");
	moderation.observe(message("m1", "a"), 100000, 0);
	moderation.observe(message("m2", "b"), 100000, 0);
	QJsonObject timeout{{"type", "user-timeout"}, {"platform", "twitch"},
			    {"channelName", "room"},  {"origin", "live"},
			    {"timestamp", 100000},    {"user", QJsonObject{{"platform", "twitch"}, {"username", "a"}}}};
	check("timeout_removes", moderation.observe(timeout, 100000, 100) && moderation.count(100) == 1);
	QJsonObject clear{{"type", "system"}, {"platform", "twitch"}, {"channelName", "room"},
			  {"origin", "live"}, {"timestamp", 100000},  {"data", QJsonObject{{"kind", "chat-clear"}}}};
	check("clear_preserves_dedup", moderation.observe(clear, 100000, 200) && moderation.count(200) == 0 &&
					       !moderation.observe(message("m2", "b"), 100000, 201));
	CrowdActivity flood("twitch", "room");
	for (int i = 0; i < 2048; ++i)
		flood.observe(message(QString::number(i), "a"), 100000, 0);
	check("flood_fails_closed", !flood.observe(message("overflow", "b"), 100000, 1) && flood.count(1) == 0 &&
					    !flood.observe(message("new", "b"), 100000, 2));
	check("flood_recovers_after_expiry",
	      flood.observe(message("fresh", "b", "live", "room", true, 117000), 117000, 17000));
	return failures ? 1 : 0;
}
