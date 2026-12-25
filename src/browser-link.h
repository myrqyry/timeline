#pragma once
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include <QStringList>
#include <functional>
#include "browser-signal-v1.h"
class QAction;
class QDialog;

class BrowserLink : public QObject {
public:
	using MusicReader = std::function<bool(synapse_music_intent_v1 &)>;
	explicit BrowserLink(MusicReader music);
	~BrowserLink() override;
	void setReady(bool ready);

private:
	void refresh();
	void tick();
	void open();
	MusicReader music_;
	QTimer timer_;
	QElapsedTimer scan_;
	QStringList targets_;
	QPointer<QAction> menu_;
	QPointer<QDialog> dialog_;
	bool ready_ = false;
};
