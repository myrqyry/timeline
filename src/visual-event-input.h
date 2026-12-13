#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QHash>
#include <QList>
#include <QUuid>
#include <optional>
#include <cmath>

namespace VisualEventInput {
inline bool uuid(const QString &v)
{
	return !QUuid(v).isNull() && QUuid(v).toString(QUuid::WithoutBraces) == v;
}
inline std::optional<quint64> number(const QJsonValue &v)
{
	bool ok = false;
	const auto s = v.toString();
	const auto n = s.toULongLong(&ok);
	return ok && QString::number(n) == s ? std::optional<quint64>(n) : std::nullopt;
}
inline bool score(const QJsonValue &v, double min)
{
	return v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= min && v.toDouble() <= 1;
}
struct Watcher {
	QString name, state;
	bool armed = false;
};
struct Edge {
	QString epoch, id, edge;
	quint64 sequence = 0;
	int ageMs = 0;
};
struct Snapshot {
	QString epoch;
	quint64 sequence = 0;
	bool armed = false;
	QHash<QString, Watcher> watchers;
	QList<Edge> events;
};
inline std::optional<Snapshot> parse(const QJsonObject &o)
{
	if (o["version"] != 1 || o["available"] != true || !o["armed"].isBool() || !uuid(o["epoch"].toString()) ||
	    !o["watchers"].isArray() || !o["events"].isArray())
		return {};
	const auto seq = number(o["sequence"]);
	const auto rows = o["watchers"].toArray(), events = o["events"].toArray();
	if (!seq || rows.size() > 4 || events.size() > 32 || quint64(events.size()) > *seq ||
	    (*seq && events.isEmpty()))
		return {};
	Snapshot s{o["epoch"].toString(), *seq, o["armed"].toBool()};
	for (const auto row : rows) {
		const auto w = row.toObject();
		const auto id = w["id"].toString(), name = w["name"].toString(), state = w["state"].toString();
		if (!uuid(id) || s.watchers.contains(id) || !uuid(w["source_uuid"].toString()) || name.isEmpty() ||
		    name.size() > 64 || !w["armed"].isBool() || (w["mode"] != "color" && w["mode"] != "pattern") ||
		    !score(w["score"], -1) ||
		    (state != "unknown" && state != "matched" && state != "lost" && state != "disarmed") ||
		    (w["armed"].toBool() != (state != "disarmed")) || (!s.armed && w["armed"].toBool()))
			return {};
		s.watchers.insert(id, {name, state, w["armed"].toBool()});
	}
	quint64 expected = *seq - quint64(events.size());
	for (const auto row : events) {
		const auto e = row.toObject();
		const auto n = number(e["sequence"]);
		const auto id = e["watcher_id"].toString(), edge = e["edge"].toString();
		const auto age = e["age_ms"];
		if (!n || *n != ++expected || !s.watchers.contains(id) || !s.watchers.value(id).armed ||
		    (edge != "matched" && edge != "lost") || !score(e["score"], 0) || !age.isDouble() ||
		    age.toDouble() < 0 || age.toDouble() > 2147483647 || age.toDouble() != age.toInt(-1))
			return {};
		s.events.append({s.epoch, id, edge, *n, age.toInt()});
	}
	return s;
}
class Cursor {
public:
	void reset()
	{
		epoch_.clear();
		sequence_ = 0;
	}
	QList<Edge> consume(const std::optional<Snapshot> &snapshot)
	{
		if (!snapshot || !snapshot->armed) {
			reset();
			return {};
		}
		const auto &s = *snapshot;
		const auto previous = sequence_;
		const bool same = epoch_ == s.epoch;
		if (same && s.sequence < previous)
			return {};
		epoch_ = s.epoch;
		sequence_ = s.sequence;
		if (!same || s.sequence <= previous || s.events.isEmpty() || s.events.first().sequence > previous + 1)
			return {};
		QList<Edge> result;
		for (const auto &e : s.events)
			if (e.sequence > previous && e.ageMs <= 1500)
				result.append(e);
		return result;
	}

private:
	QString epoch_;
	quint64 sequence_ = 0;
};
inline bool stillCurrent(const Snapshot &s, const Edge &edge)
{
	if (!s.armed || s.epoch != edge.epoch || !s.watchers.value(edge.id).armed ||
	    s.watchers.value(edge.id).state != edge.edge)
		return false;
	for (auto it = s.events.crbegin(); it != s.events.crend(); ++it)
		if (it->id == edge.id)
			return it->sequence == edge.sequence && it->edge == edge.edge && it->ageMs <= 1500;
	return false;
}
} // namespace VisualEventInput
