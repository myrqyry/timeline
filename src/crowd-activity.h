#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QHash>
#include <QRegularExpression>
#include <algorithm>

// Session-local evidence, never a chat transport or a command parser.
class CrowdActivity {
public:
	static constexpr qint64 windowMs = 8000;
	CrowdActivity(QString platform, QString channel) : platform_(std::move(platform)), channel_(std::move(channel))
	{
	}
	bool observe(const QJsonObject &event, qint64 wall, qint64 mono)
	{
		prune(mono);
		const auto timestamp = event["timestamp"];
		if (event["origin"] != "live" || event["platform"] != platform_ || event["channelName"] != channel_ ||
		    !timestamp.isDouble() || timestamp.toDouble() < double(wall) - windowMs ||
		    timestamp.toDouble() > double(wall) + 1000)
			return false;
		const auto kind = event["type"].toString();
		const auto data = event["data"].toObject();
		const auto actor = event["user"].toObject();
		if (kind == "system" && (data["kind"] == "chat-clear" || data["kind"] == "overlay-clear")) {
			people_.clear();
			// Preserve message deduplication across a moderation clear.
			return true;
		}
		if (kind == "message-delete") {
			const auto id = data["messageId"].toString();
			if (!identifier(id, 256))
				return false;
			if (!remember(id, mono))
				return false;
			for (auto it = people_.begin(); it != people_.end();)
				it = it->message == id ? people_.erase(it) : ++it;
			return true;
		}
		if (kind == "user-timeout" || kind == "user-ban") {
			const auto login = actor["username"].toString().toLower();
			const auto user = actor["id"].toString();
			if (actor["platform"] != platform_ || (!identifier(login, 100) && !identifier(user, 128)))
				return false;
			for (auto it = people_.begin(); it != people_.end();)
				it = (!user.isEmpty() && it.key() == user) || (!login.isEmpty() && it->login == login)
					     ? people_.erase(it)
					     : ++it;
			return true;
		}
		if (kind != "message" || mono < blockedUntil_)
			return false;
		const auto id = event["id"].toString();
		const auto message = event["message"].toObject();
		const auto user = message["user"].toObject();
		const auto uid = user["id"].toString();
		if (!identifier(id, 256) || !identifier(uid, 128) || message["id"] != id ||
		    message["platform"] != platform_ || message["channelName"] != channel_ ||
		    user["platform"] != platform_ || actor["platform"] != platform_ || actor["id"] != uid ||
		    seen_.contains(id))
			return false;
		const auto fragments = message["fragments"].toArray();
		bool emote = false;
		for (int i = 0; i < std::min<int>(64, fragments.size()); ++i) {
			const auto part = fragments[i].toObject();
			const auto art = part["emote"].toObject();
			if (part["type"] == "emote" && identifier(art["id"].toString(), 256) &&
			    identifier(art["provider"].toString(), 32)) {
				emote = true;
				break;
			}
		}
		if (!emote || !remember(id, mono))
			return false;
		if (!people_.contains(uid) && people_.size() >= 256)
			return false;
		people_.insert(uid, {id, user["username"].toString().left(100).toLower(), mono});
		return true;
	}
	int count(qint64 mono)
	{
		prune(mono);
		return people_.size();
	}
	static double level(int count, int full)
	{
		return count < 2 ? 0 : std::clamp(double(count) / std::max(2, full), 0.0, 1.0);
	}
	static double smooth(double current, double target)
	{
		return current + (target - current) * (target > current ? .25 : .125);
	}

private:
	struct Entry {
		QString message, login;
		qint64 at;
	};
	QString platform_, channel_;
	QHash<QString, Entry> people_;
	QHash<QString, qint64> seen_;
	qint64 blockedUntil_ = 0;
	static bool identifier(const QString &id, int limit)
	{
		return !id.isEmpty() && id.size() <= limit && !id.contains(QChar::Null);
	}
	bool remember(const QString &id, qint64 now)
	{
		if (seen_.contains(id))
			return true;
		if (seen_.size() >= 2048) {
			// Do not evict a live tombstone and let a flood replay it.
			people_.clear();
			blockedUntil_ = now + windowMs;
			return false;
		}
		seen_.insert(id, now);
		return true;
	}
	void prune(qint64 now)
	{
		for (auto it = people_.begin(); it != people_.end();)
			it = now - it->at >= windowMs ? people_.erase(it) : ++it;
		for (auto it = seen_.begin(); it != seen_.end();)
			it = now - it.value() >= windowMs * 2 ? seen_.erase(it) : ++it;
	}
};
