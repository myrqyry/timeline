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
#include <QTimer>
#include <functional>
#include <atomic>
#include <array>
#include "automation-sequence-queue.h"
#include "automation-variables.h"
#include "automation-rule.h"
#include "visual-event-input.h"
#include "streamerbot-input.h"

class ProductionMorph;
class ChatTriggers final : public QObject {
public:
	using Run = std::function<bool(const QJsonObject &)>;
	explicit ChatTriggers(Run run, std::function<ProductionMorph *()> morph = {});
	~ChatTriggers() override;

private:
	void open();
	void openInspector();
	void trace(const QString &stage, quint64 count = 1);
	QString traceSnapshot() const;
	void invalidate();
	void receive(calldata_t *data);
	void receiveEvent(const QJsonObject &event, bool external);
	void dispatch(int index, const AutomationRule::Rule &rule, std::optional<VisualEventInput::Edge> visual = {});
	void visualTick();
	QTimer visualTimer_;
	VisualEventInput::Cursor visualCursor_;
	bool preflightChain(const QList<AutomationRule::Action> &chain) const;
	void applyChain(const QList<AutomationRule::Action> &chain, const QString &scope, quint64 generation);
	void suspendInputs();
	void resumeInputs();
	void armTimer();
	void timerTick();
	QTimer intervalTimer_;
	QHash<int, qint64> timerDue_;
	static void hotkey(void *ptr, obs_hotkey_id id, obs_hotkey_t *key, bool pressed);
	struct HotkeySlot {
		ChatTriggers *owner = nullptr;
		int slot = 0;
		obs_hotkey_id id = OBS_INVALID_HOTKEY_ID;
		std::atomic<bool> pending{false};
	};
	std::array<HotkeySlot, 8> hotkeys_;
	// One bounded subscription per enabled media rule. A retained handler
	// and weak source reference do not keep a removed media source alive.
	struct MediaSlot {
		ChatTriggers *owner = nullptr;
		int index = 0;
		signal_handler_t *handler = nullptr;
		obs_weak_source_t *source = nullptr;
		const char *signalName = nullptr;
		std::atomic<quint64> pendingEpoch{0};
	};
	static constexpr int maxMediaRules = 32;
	std::array<MediaSlot, maxMediaRules> mediaSlots_;
	static void mediaSignal(void *ptr, calldata_t *);
	void disconnectMedia();
	void bindMedia();
	bool mediaStateMatches(int index, const AutomationRule::Rule &rule) const;

	// Odd = suspended; even = accepting. Every transition invalidates old callbacks.
	std::atomic<quint64> hotkeyEpoch_{1};
	static void signal(void *ptr, const char *name, calldata_t *data);
	static void frontend(enum obs_frontend_event event, void *ptr);
	static void save(obs_data_t *data, bool saving, void *ptr);
	Run run_;
	std::function<ProductionMorph *()> morph_;
	StreamerbotInput streamerbot_;
	QPointer<QAction> menu_, inspectorMenu_;
	QPointer<QDialog> inspector_;
	QHash<QString, quint64> traceCounts_;
	QQueue<QString> traceRecent_;
	QPointer<QDialog> dialog_;
	AutomationSequenceQueue sequences_;
	AutomationVariables variables_;
	ViewerCounters viewerCounters_;
	struct ViewerUpdate {
		QString platform, channel, name, id, username, op;
		QJsonValue amount;
	};
	QList<ViewerUpdate> viewerPending_;
	void enqueueViewer(const AutomationRule::Rule &rule, const QJsonObject &actor);

	AutomationRule::RuleCollection rules_;
	QByteArray invalidSaved_;
	QElapsedTimer clock_;
	QQueue<QString> seenOrder_;
	QSet<QString> seen_;
	QHash<int, qint64> lastDispatch_;
	QSet<int> pending_;
	quint64 generation_ = 0;
	bool ready_ = false, loaded_ = false, frontendExited_ = false;
};
