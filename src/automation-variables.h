#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <cmath>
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
	static bool validCondition(const QJsonObject &condition)
	{
		const auto op = condition["op"].toString();
		return validName(condition["name"].toString()) && validNumber(condition["value"]) &&
		       (op == "==" || op == "!=" || op == ">=" || op == "<=" || op == ">" || op == "<");
	}
	std::optional<bool> evaluate(const QJsonObject &condition) const
	{
		if (!validCondition(condition) || !valid_)
			return std::nullopt;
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
