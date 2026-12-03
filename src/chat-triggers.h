#pragma once
#include <obs-frontend-api.h>
#include <obs.h>
#include <QAction>
#include <QDialog>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonArray>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <functional>
#include "automation-sequence-queue.h"
#include "automation-variables.h"

class ChatTriggers final : public QObject {
public:
	using Run = std::function<bool(const QJsonObject &)>;
	explicit ChatTriggers(Run run);
	~ChatTriggers() override;

private:
	void open();
	void invalidate();
	void receive(calldata_t *data);
	static void signal(void *ptr, const char *name, calldata_t *data);
	static void frontend(enum obs_frontend_event event, void *ptr);
	static void save(obs_data_t *data, bool saving, void *ptr);
	static bool validRule(const QJsonObject &rule);
	Run run_;
	QPointer<QAction> menu_;
	QPointer<QDialog> dialog_;
	AutomationSequenceQueue sequences_;
	AutomationVariables variables_;
	QJsonArray rules_;
	QByteArray invalidSaved_;
	QElapsedTimer clock_;
	QQueue<QString> seenOrder_;
	QSet<QString> seen_;
	QHash<int, qint64> lastDispatch_;
	QSet<int> pending_;
	quint64 generation_ = 0;
	bool ready_ = false, loaded_ = false;
};
