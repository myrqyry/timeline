#pragma once

#include <QObject>
#include <QStringList>
#include <QJsonDocument>
#include <QSet>
#include "timeline-model.h"
#include "timeline-scheduler.h"

// Forward declaration
class ObsExecutor;

/**
 * HeadlessTimeline
 *
 * A lightweight, non-UI controller for running timelines in the background.
 * Primarily used by ObsExecutor when a TriggerTimeline event fires.
 *
 * Ownership notes:
 * - Owns its own Model, Scheduler, and Executor.
 * - Destructor calls stop() to ensure any nested timelines it spawned are cleaned up.
 * - Should normally be managed via QPointer or parent ownership in the executor.
 */
class HeadlessTimeline : public QObject {
	Q_OBJECT

public:
	explicit HeadlessTimeline(QObject *parent = nullptr);
	~HeadlessTimeline();

	// Load from file path (returns false if failed)
	bool loadFromFile(const QString &filePath);
	bool loadAutomationFile(const QString &filePath);
	static bool readAutomationFile(const QString &filePath, QJsonDocument &doc);
	bool automationSucceeded() const;
	QString getFilePath() const { return currentPath; }
	void setFilePath(const QString &path) { currentPath = path; }
	void setAncestorPaths(const QStringList &paths);
	void setObsWebSocketVendor(void *vendor);

public slots:
	// Start playback
	void start();

	// Stop playback
	void stop();

signals:
	void finished();

private:
	bool loadDocument(const QJsonDocument &doc, const QString &filePath);
	bool automation = false;
	QSet<QString> refusedRamps;
	QSet<QString> completedStarts, completedEnds;
	bool automationFailed = false;
	bool naturalEnd = false;
	void recordOutcome(const TimelineEvent &evt, bool ending, bool ok);
	QString currentPath;
	TimelineModel *model;
	TimelineScheduler *scheduler;
	ObsExecutor *executor;
};
