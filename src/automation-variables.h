#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <cmath>
#include <algorithm>
#include <QStringList>
#include <QList>
#include <QSet>
#include <optional>

// Collection-local integer variables, deliberately bounded. Missing values
// never satisfy conditions, including !=. Add initializes a missing name to 0.
class AutomationVariables {
public:
	static constexpr int limit = 1000000000;
	static constexpr int capacity = 128;
	static bool validName(const QString &name)
	{
		static const QRegularExpression pattern("^[A-Za-z_][A-Za-z0-9_]{0,63}$");
		return pattern.match(name).hasMatch();
	}
	static bool validNumber(const QJsonValue &value)
	{
		const double n = value.toDouble();
		return value.isDouble() && std::isfinite(n) && n >= -limit && n <= limit && std::floor(n) == n;
	}
	static bool validComparison(const QJsonObject &condition)
	{
		const auto op = condition["op"].toString();
		return condition.size() == 3 && validName(condition["name"].toString()) &&
		       validNumber(condition["value"]) &&
		       (op == "==" || op == "!=" || op == ">=" || op == "<=" || op == ">" || op == "<");
	}
	static constexpr int maxTerms = 4;
	static bool validCondition(const QJsonObject &condition)
	{
		if (!condition.contains("terms"))
			return validComparison(condition);
		const auto terms = condition["terms"].toArray();
		if (condition.size() != 2 || (condition["mode"] != "all" && condition["mode"] != "any") ||
		    terms.size() < 2 || terms.size() > maxTerms)
			return false;
		for (const QJsonValue term : terms)
			if (!term.isObject() || !validComparison(term.toObject()))
				return false;
		return true;
	}
	std::optional<bool> evaluate(const QJsonObject &condition) const
	{
		if (!validCondition(condition) || !valid_)
			return std::nullopt;
		if (condition.contains("terms")) {
			const bool all = condition["mode"] == "all";
			bool result = all;
			for (const QJsonValue term : condition["terms"].toArray()) {
				const auto value = evaluate(term.toObject());
				// Deliberately fail closed even if another term determines the result.
				if (!value.has_value())
					return std::nullopt;
				result = all ? result && *value : result || *value;
			}
			return result;
		}
		const auto v = values_.value(condition["name"].toString());
		if (!validNumber(v))
			return std::nullopt;
		const auto n = v.toInt(), t = condition["value"].toInt();
		const auto op = condition["op"].toString();
		if (op == "==")
			return n == t;
		if (op == "!=")
			return n != t;
		if (op == ">=")
			return n >= t;
		if (op == "<=")
			return n <= t;
		if (op == ">")
			return n > t;
		return n < t;
	}
	bool matches(const QJsonObject &condition) const { return evaluate(condition).value_or(false); }
	bool update(const QString &name, const QString &op, const QJsonValue &value)
	{
		if (!valid_ || !validName(name) || !validNumber(value) || (op != "set" && op != "add") ||
		    (!values_.contains(name) && values_.size() >= capacity))
			return false;
		const qint64 next = qint64(value.toInt()) + (op == "add" ? values_.value(name).toInt() : 0);
		if (next < -limit || next > limit)
			return false;
		values_.insert(name, int(next));
		return true;
	}
	void load(const QByteArray &bytes)
	{
		values_ = {};
		invalid_.clear();
		valid_ = true;
		if (bytes.isEmpty())
			return;
		const auto doc = bytes.size() <= 32768 ? QJsonDocument::fromJson(bytes) : QJsonDocument{};
		const auto root = doc.object();
		const auto values = root["values"].toObject();
		if (root["version"] != 1 || !root["values"].isObject() || values.size() > capacity)
			valid_ = false;
		for (auto it = values.begin(); valid_ && it != values.end(); ++it)
			valid_ = validName(it.key()) && validNumber(it.value());
		if (valid_)
			values_ = values;
		else
			invalid_ = bytes;
	}
	QByteArray serialize() const
	{
		return valid_ ? QJsonDocument(QJsonObject{{"version", 1}, {"values", values_}})
					.toJson(QJsonDocument::Compact)
			      : invalid_;
	}
	const QJsonObject &values() const { return values_; }
	bool valid() const { return valid_; }

private:
	QJsonObject values_;
	QByteArray invalid_;
	bool valid_ = true;
};


// Local automation-owned counters. Provider identity is authoritative;
// usernames are optional presentation metadata, never lookup keys.
class ViewerCounters {
public:
	static constexpr int capacity = 4096;
	static constexpr int maxBytes = 2 * 1024 * 1024;
	static constexpr int pendingCapacity = 128;

	static bool validIdentity(const QString &id)
	{
		static const QRegularExpression pattern(QStringLiteral("\\A[A-Za-z0-9_-]{1,128}\\z"));
		return pattern.match(id).hasMatch();
	}

	bool update(const QString &platform, const QString &channel, const QString &name, const QString &id,
		    const QString &username, const QString &op, const QJsonValue &amount)
	{
		const QString key = platform + "/" + channel + "/" + name + "/" + id;
		if (!valid_ || !validKey(key) || !AutomationVariables::validNumber(amount) ||
		    (op != "set" && op != "add") || (!entries_.contains(key) && entries_.size() >= capacity))
			return false;
		const auto old = entries_.value(key).toObject();
		const qint64 next = qint64(amount.toInt()) + (op == "add" ? old["value"].toInt() : 0);
		if (next < -AutomationVariables::limit || next > AutomationVariables::limit)
			return false;
		const auto label = validIdentity(username) ? username : old["username"].toString();
		entries_.insert(key, QJsonObject{{"value", int(next)}, {"username", label}});
		return true;
	}

	QStringList groups() const
	{
		QSet<QString> unique;
		for (auto it = entries_.constBegin(); it != entries_.constEnd(); ++it)
			unique.insert(it.key().section('/', 0, 2));
		QStringList result(unique.begin(), unique.end());
		result.sort();
		return result;
	}

	QStringList ranking(const QString &group) const
	{
		struct Row {
			QString id, username;
			int value;
		};
		QList<Row> rows;
		const auto prefix = group + "/";
		for (auto it = entries_.constBegin(); it != entries_.constEnd(); ++it) {
			if (!it.key().startsWith(prefix) || it.key().section('/', 0, 2) != group)
				continue;
			const auto entry = it.value().toObject();
			rows.append({it.key().section('/', 3, 3), entry["username"].toString(), entry["value"].toInt()});
		}
		std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
			return a.value != b.value ? a.value > b.value : a.id < b.id;
		});
		QStringList result;
		for (int i = 0; i < qMin(50, int(rows.size())); ++i) {
			const auto &row = rows.at(i);
			result.append(QString("%1 = %2")
					      .arg(row.username.isEmpty() ? row.id : row.username + " [" + row.id + "]")
					      .arg(row.value));
		}
		return result;
	}

	void load(const QByteArray &bytes)
	{
		entries_ = {};
		invalid_.clear();
		valid_ = true;
		if (bytes.isEmpty())
			return;
		const auto doc = bytes.size() <= maxBytes ? QJsonDocument::fromJson(bytes) : QJsonDocument{};
		const auto root = doc.object();
		const auto entries = root["entries"].toObject();
		valid_ = root.size() == 2 && root["version"] == 1 && root["entries"].isObject() &&
			 entries.size() <= capacity;
		for (auto it = entries.constBegin(); valid_ && it != entries.constEnd(); ++it) {
			const auto entry = it.value().toObject();
			const auto username = entry["username"];
			valid_ = validKey(it.key()) && entry.size() == 2 &&
				 AutomationVariables::validNumber(entry["value"]) && username.isString() &&
				 (username.toString().isEmpty() || validIdentity(username.toString()));
		}
		if (valid_)
			entries_ = entries;
		else
			invalid_ = bytes;
	}

	QByteArray serialize() const
	{
		return valid_ ? QJsonDocument(QJsonObject{{"version", 1}, {"entries", entries_}})
					.toJson(QJsonDocument::Compact)
			      : invalid_;
	}
	bool valid() const { return valid_; }

private:
	static bool validKey(const QString &key)
	{
		static const QRegularExpression pattern(QStringLiteral(
			"\\A(?:twitch|kick)/[a-z0-9_-]{1,100}/[A-Za-z_][A-Za-z0-9_]{0,63}/[A-Za-z0-9_-]{1,128}\\z"));
		return pattern.match(key).hasMatch();
	}
	QJsonObject entries_;
	QByteArray invalid_;
	bool valid_ = true;
};
