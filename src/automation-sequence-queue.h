#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QString>
#include <functional>

class HeadlessTimeline;

// GUI-thread-only, session-scoped queue. Producers supply a locally configured
// path and scope; no event payload is interpreted as executable work.
class AutomationSequenceQueue final : public QObject {
public:
	enum class Admission { Refused, Started, Queued };
	using ScopeCheck = std::function<bool(const QString &)>;
	explicit AutomationSequenceQueue(ScopeCheck canRun);
	~AutomationSequenceQueue() override;

	Admission submit(const QString &path, const QString &scope, bool allowQueue,
			 std::function<bool()> condition = {}, std::function<void(bool)> finished = {});
	void cancel();

private:
	struct Request {
		QString path;
		QString scope;
		qint64 expires;
		std::function<bool()> condition;
		std::function<void(bool)> finished;
	};
	bool start(const Request &request);
	void drain(quint64 generation);
	void pruneExpired();
	ScopeCheck canRun_;
	QElapsedTimer clock_;
	QPointer<HeadlessTimeline> active_;
	QQueue<Request> waiting_;
	quint64 generation_ = 0;
};
