#include "headless-timeline.h"
#include "obs-executor.h"
#include "timeline-serialization.h"
#include <obs-module.h>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include "scene-item-target.h"
#include "filter-target.h"
#include "macro-parameter.h"
#include <QUuid>

namespace {
bool canonicalUuid(const QString &id)
{
	return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}

bool validAutomationValue(const MacroParameter::DefinedValue &value, std::optional<double> end = {})
{
	const auto &binding = value.binding;
	if (binding.key.size() > 256 || binding.key.contains(QChar::Null) || binding.sourceUuid.contains(QChar::Null))
		return false;
	if (binding.domain == "transform") {
		if (!binding.filterUuid.isEmpty() || binding.sourceUuid.size() > 256)
			return false;
	} else {
		if (!canonicalUuid(binding.sourceUuid) ||
		    (!binding.filterUuid.isEmpty() && !canonicalUuid(binding.filterUuid)))
			return false;
		OBSSourceAutoRelease parent(obs_get_source_by_uuid(binding.sourceUuid.toUtf8().constData()));
		if (!parent || obs_obj_is_private(parent) || obs_source_removed(parent))
			return false;
	}
	const auto spec = MacroParameter::describe(binding);
	if (!spec)
		return false;
	if (binding.type == MacroParameterType::Text)
		return value.value.toString().toUtf8().size() <= 512 && !value.value.toString().contains(QChar::Null);
	const double number = value.value.toDouble();
	return std::isfinite(number) && number >= spec->min && number <= spec->max &&
	       (!end || (std::isfinite(*end) && *end >= spec->min && *end <= spec->max));
}
} // namespace
HeadlessTimeline::HeadlessTimeline(QObject *parent) : QObject(parent)
{
	blog(LOG_INFO, "[Timeline] HeadlessTimeline created");
	model = new TimelineModel(this);
	scheduler = new TimelineScheduler(model, this);
	executor = new ObsExecutor(this);

	// Connect scheduler to executor
	connect(scheduler, &TimelineScheduler::eventStarted, this, [this](const TimelineEvent &evt) {
		if (automation && evt.type == TimelineEventType::SetParameterValue) {
			if (evt.hasDuration) {
				// The scheduler owns the ramp clock and emits progress even
				// when a late tick spans the whole cue.
				return;
			}
			if (const auto value = MacroParameter::decodeValue(evt.data.toString());
			    value && validAutomationValue(*value)) {
				executor->executeEventStart(evt);
			} else {
				blog(LOG_WARNING, "[Timeline] Automation parameter refused by live schema");
			}
			return;
		}
		executor->executeEventStart(evt);
	});
	connect(scheduler, &TimelineScheduler::eventEnded, executor, &ObsExecutor::executeEventEnd);
	connect(scheduler, &TimelineScheduler::parameterProgress, this,
		[this](const TimelineEvent &evt, double progress) {
			if (!automation) {
				executor->executeParameterProgress(evt, progress);
				return;
			}
			if (refusedRamps.contains(evt.id))
				return;
			const auto ramp = MacroParameter::decodeRamp(evt.data.toString());
			if (!ramp || !validAutomationValue(ramp->start, ramp->end)) {
				refusedRamps.insert(evt.id);
				blog(LOG_WARNING,
				     "[Timeline] Automation ramp stopped: live schema unavailable or changed");
				return;
			}
			if (!MacroParameter::write(ramp->start.binding, MacroParameter::rampValue(*ramp, progress),
						   progress > 0.0 && progress < 1.0)) {
				refusedRamps.insert(evt.id);
				blog(LOG_WARNING, "[Timeline] Automation ramp stopped: write refused");
			}
		});

	// Connect scheduler finished to our finished signal
	connect(scheduler, &TimelineScheduler::finished, this, &HeadlessTimeline::finished);
}

HeadlessTimeline::~HeadlessTimeline()
{
	blog(LOG_INFO, "[Timeline] HeadlessTimeline destroyed (path: %s)", currentPath.toUtf8().constData());
	// Ensure we clean up any nested timelines we may have spawned
	stop();
}

void HeadlessTimeline::setAncestorPaths(const QStringList &paths)
{
	executor->setAncestorPaths(paths);
}

void HeadlessTimeline::setObsWebSocketVendor(void *vendor)
{
	executor->setObsWebSocketVendor(vendor);
}

bool HeadlessTimeline::loadFromFile(const QString &filePath)
{
	QJsonDocument doc;
	QString error;
	if (!TimelineSerialization::loadFromFile(filePath, doc, &error)) {
		blog(LOG_WARNING, "[Timeline] Headless timeline load failed: %s", qPrintable(error));
		return false;
	}
	automation = false;
	return loadDocument(doc, filePath);
}

// Unattended automation deliberately accepts a restricted subset of saved
// timelines. Validate and execute the same bounded snapshot, never re-read it.
bool HeadlessTimeline::readAutomationFile(const QString &filePath, QJsonDocument &doc)
{
	QFileInfo info(filePath);
	if (!info.isAbsolute() || !info.isFile() || info.size() > 262144)
		return false;
	QFile file(filePath);
	if (!file.open(QIODevice::ReadOnly))
		return false;
	const auto bytes = file.read(262145);
	if (bytes.size() > 262144 || !file.atEnd())
		return false;
	doc = QJsonDocument::fromJson(bytes);
	if (!doc.isObject())
		return false;
	const auto root = doc.object();
	const auto settings = root["settings"].toObject();
	const double end = settings["endTime"].toDouble(-1);
	if (!settings["loop"].isBool() || settings["loop"].toBool() || end <= 0 || end > 60 ||
	    !root["events"].isArray())
		return false;
	const auto events = root["events"].toArray();
	if (events.isEmpty() || events.size() > 128)
		return false;
	QSet<QString> ids;
	int rampCount = 0;
	for (const auto &entry : events) {
		const auto cue = entry.toObject();
		const auto id = cue["id"].toString();
		const double time = cue["time"].toDouble(-1);
		const auto type = static_cast<TimelineEventType>(cue["type"].toInt(-1));
		const auto target = cue["data"].toString();
		if (id.isEmpty() || ids.contains(id) || time < 0 || time >= end * 1000 ||
		    target.size() > (type == TimelineEventType::SetParameterValue ? 4096 : 256) ||
		    target.contains(QChar::Null) || (cue.contains("hasDuration") && !cue["hasDuration"].isBool()) ||
		    (cue.contains("muted") && !cue["muted"].isBool()))
			return false;
		ids.insert(id);
		if (type == TimelineEventType::SourceShow || type == TimelineEventType::SourceHide) {
			if (!SceneItemTarget::isExplicit(target) || !SceneItemTarget::exists(target))
				return false;
		} else if (type == TimelineEventType::FilterEnable || type == TimelineEventType::FilterDisable) {
			OBSSourceAutoRelease filter(FilterTarget::resolve(target));
			if (!filter)
				return false;
		} else if (type == TimelineEventType::SetParameterValue) {
			if (cue["hasDuration"].toBool()) {
				const auto ramp = MacroParameter::decodeRamp(target);
				if (++rampCount > 8 || !ramp || !validAutomationValue(ramp->start, ramp->end))
					return false;
			} else {
				const auto value = MacroParameter::decodeValue(target);
				if (!value || !validAutomationValue(*value))
					return false;
			}
		} else {
			return false;
		}
		if (cue["hasDuration"].toBool()) {
			const double duration = cue["duration"].toDouble(-1);
			if (duration <= 0 || time + duration > end * 1000 ||
			    (cue.contains("endAction") && !cue["endAction"].isString()) ||
			    !validEndingState(type, cue["endAction"].toString()))
				return false;
		}
	}
	return true;
}

bool HeadlessTimeline::loadAutomationFile(const QString &filePath)
{
	QJsonDocument doc;
	if (!readAutomationFile(filePath, doc))
		return false;
	automation = true;
	return loadDocument(doc, filePath);
}

bool HeadlessTimeline::loadDocument(const QJsonDocument &doc, const QString &filePath)
{
	TimelineDocument settings;
	QString error;
	if (!TimelineSerialization::fromJsonDocument(doc, *model, settings, &error)) {
		blog(LOG_WARNING, "[Timeline] Headless timeline load failed: %s", qPrintable(error));
		return false;
	}
	stop();
	refusedRamps.clear();
	scheduler->restart();
	currentPath = filePath;
	scheduler->setLooping(settings.loop);
	scheduler->setEndTime(settings.endTimeSeconds * 1000.0);

	// Fallback: if no non-zero endTime was set, compute one from the event data
	// to prevent infinite background ticking (legacy bare-array files, missing settings, etc.)
	if (scheduler->getEndTime() <= 0.0) {
		double maxTimeMs = 0.0;
		for (const auto &evt : model->getEvents()) {
			double evtEnd =
				evt.timeMs +
				(evt.hasDuration && evt.type != TimelineEventType::FreezeTime ? evt.durationMs : 0.0);
			if (evtEnd > maxTimeMs)
				maxTimeMs = evtEnd;
		}
		scheduler->setEndTime(maxTimeMs > 0.0 ? maxTimeMs + 100.0 : 100.0);
	}

	blog(LOG_INFO, "[Timeline] Headless timeline loaded: %s", filePath.toUtf8().constData());
	return true;
}

void HeadlessTimeline::start()
{
	if (scheduler) {
		scheduler->start();
		blog(LOG_INFO, "[Timeline] Headless timeline started: %s", currentPath.toUtf8().constData());
	}
}

void HeadlessTimeline::stop()
{
	if (scheduler) {
		scheduler->stop();
	}
	if (executor) {
		executor->cancelAll();
	}
	blog(LOG_INFO, "[Timeline] Headless timeline stopped: %s", currentPath.toUtf8().constData());
}
