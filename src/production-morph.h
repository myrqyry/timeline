#pragma once
#include "linked-control-targets.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <functional>

class QAction;
class QDialog;

// Session-only operator-controlled morph. All writes happen on the GUI thread.
class ProductionMorph final : public QObject {
public:
	ProductionMorph(MacroStripDock *dock, std::function<bool()> blocked);
	~ProductionMorph() override;
	QList<LinkedControl::Choice> recallChoices() const;
	bool recall(const QJsonObject &request, bool checkOnly = false);

private:
	struct Lane {
		MacroParameter::Ramp ramp;
		MacroParameter::Spec spec;
		double last;
	};
	void open();
	bool start(const LinkedControl::Choice &chosen, const QString &scope, const QString &mode, int position,
		   int duration, const QString &easing, const QString &browser, int opacity, bool checkOnly = false);
	void requestLook(const QString &target, const QString &slot, int duration, const QString &easing);
	void tick();
	void stop(const QString &reason);
	void publish(double progress, uint32_t state);
	bool browserValid() const;
	static void frontend(obs_frontend_event event, void *ptr);
	QPointer<MacroStripDock> dock_;
	QPointer<QAction> menu_;
	QPointer<QDialog> dialog_;
	std::function<bool()> blocked_;
	QTimer timer_;
	QElapsedTimer clock_;
	QList<Lane> lanes_;
	QJsonObject record_;
	QString scope_, status_ = "Idle", target_, mode_;
	int duration_ = 1500, position_ = 100;
	QString easing_ = "ease-in-out";
	bool ready_ = false, exited_ = false, applying_ = false, starting_ = false;
	quint64 generation_ = 0, session_ = 0;
	double lastProgress_ = 0;
	QString browserUuid_, browserIdentity_;
	int browserOpacity_ = 100;
};
