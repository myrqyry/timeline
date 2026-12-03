#include "automation-sequence-queue.h"
#include "headless-timeline.h"
#include <QTimer>
#include <obs-module.h>

namespace {
constexpr int maxWaiting = 8;
constexpr qint64 maxWaitMs = 30000;
} // namespace
AutomationSequenceQueue::AutomationSequenceQueue(ScopeCheck canRun) : canRun_(std::move(canRun))
{
	clock_.start();
}

AutomationSequenceQueue::~AutomationSequenceQueue()
{
	cancel();
}

void AutomationSequenceQueue::cancel()
{
	++generation_;
	waiting_.clear();
	if (active_) {
		auto *player = active_.data();
		active_.clear();
		player->stop();
		player->deleteLater();
	}
}

void AutomationSequenceQueue::pruneExpired()
{
	while (!waiting_.isEmpty() && waiting_.head().expires <= clock_.elapsed()) {
		waiting_.dequeue();
		blog(LOG_INFO, "[Timeline] Automation sequence expired while waiting");
	}
}

AutomationSequenceQueue::Admission AutomationSequenceQueue::submit(const QString &path, const QString &scope,
								   bool allowQueue, std::function<bool()> condition,
								   std::function<void(bool)> finished)
{
	if (scope.isEmpty() || !canRun_(scope))
		return Admission::Refused;
	pruneExpired();
	const Request request{path, scope, clock_.elapsed() + maxWaitMs, std::move(condition), std::move(finished)};
	if (active_ || !waiting_.isEmpty()) {
		if (!allowQueue || waiting_.size() >= maxWaiting)
			return Admission::Refused;
		waiting_.enqueue(request);
		return Admission::Queued;
	}
	return start(request) ? Admission::Started : Admission::Refused;
}

bool AutomationSequenceQueue::start(const Request &request)
{
	if (!canRun_(request.scope) || request.expires <= clock_.elapsed() ||
	    (request.condition && !request.condition()))
		return false;
	auto *player = new HeadlessTimeline(this);
	// Validate at actual start, not when a request entered the queue.
	if (!player->loadAutomationFile(request.path)) {
		player->deleteLater();
		return false;
	}
	active_ = player;
	const auto generation = generation_;
	connect(player, &HeadlessTimeline::finished, this, [this, player, generation, request] {
		if (generation != generation_ || active_ != player)
			return;
		// Keep the active slot reserved until the completion continuation
		// has run. Cancellation can invalidate even this deferred handoff.
		QTimer::singleShot(0, this, [this, player, generation, request] {
			if (generation != generation_ || active_ != player)
				return;
			blog(LOG_INFO, "[Timeline] Automation sequence playback finished");
			const bool successful = player->automationSucceeded();
			if (!successful)
				blog(LOG_WARNING,
				     "[Timeline] Automation sequence incomplete; success continuation suppressed");
			if (request.finished && canRun_(request.scope))
				request.finished(successful);
			if (generation != generation_ || active_ != player)
				return;
			active_.clear();
			player->deleteLater();
			drain(generation);
		});
	});
	player->start();
	return true;
}

void AutomationSequenceQueue::drain(quint64 generation)
{
	if (generation != generation_ || active_)
		return;
	pruneExpired();
	while (!waiting_.isEmpty()) {
		const auto request = waiting_.dequeue();
		if (start(request)) {
			blog(LOG_INFO, "[Timeline] Queued automation sequence started");
			return;
		}
		blog(LOG_WARNING, "[Timeline] Queued automation sequence refused at start");
	}
}
