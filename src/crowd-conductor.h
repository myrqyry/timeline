#pragma once
#include "crowd-activity.h"
#include "macro-strip-dock.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <memory>
class QAction;
class QDialog;

// GUI-thread consumer of the existing native Chatterino event bridge.
class CrowdConductor final : public QObject {
public:
	explicit CrowdConductor(MacroStripDock *dock);
	~CrowdConductor() override;
	bool armed() const { return bool(activity_); }

private:
	void open();
	void stop(const QString &reason);
	void receive(calldata_t *data);
	void tick();
	static void signal(void *ptr, const char *name, calldata_t *data);
	static void frontend(obs_frontend_event event, void *ptr);
	QPointer<MacroStripDock> dock_;
	QPointer<QAction> menu_;
	QPointer<QDialog> dialog_;
	QTimer timer_;
	QElapsedTimer clock_;
	std::unique_ptr<CrowdActivity> activity_;
	QJsonObject record_;
	MacroButton macro_;
	QList<MacroParameter::DefinedValue> last_;
	QString scope_, status_ = "Disarmed";
	QString platform_ = "twitch", channel_, target_;
	int full_ = 5, low_ = 0, high_ = 70;
	double envelope_ = 0;
	bool started_ = false, ready_ = false, exited_ = false, applying_ = false;
};
