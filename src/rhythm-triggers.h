#pragma once
#include "rhythm-trigger-policy.h"
#include <obs.h>
#include <obs-frontend-api.h>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <functional>
#include <cstring>
namespace mqr {
// No compile/link dependency on JKPS. Global listener supports either module
// load order; provider emits on the OBS GUI thread, actions are queued.
class RhythmTriggers final : public QObject {
public:
	using Choices = std::function<QList<QPair<QString, QString>>()>;
	using Run = std::function<bool(const QString &)>;
	RhythmTriggers(const char *key, QString title, Choices choices, Run run)
		: key_(key),
		  title_(std::move(title)),
		  choices_(std::move(choices)),
		  run_(std::move(run))
	{
		menu_ = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction(title_.toUtf8().constData()));
		if (menu_)
			connect(menu_, &QAction::triggered, this, [this] { open(); });
		obs_frontend_add_save_callback(save, this);
		obs_frontend_add_event_callback(frontend, this);
		signal_handler_connect_global(obs_get_signal_handler(), signal, this);
	}
	~RhythmTriggers() override
	{
		signal_handler_disconnect_global(obs_get_signal_handler(), signal, this);
		if (!frontendExited_) {
			obs_frontend_remove_event_callback(frontend, this);
			obs_frontend_remove_save_callback(save, this);
		}
		if (dialog_)
			dialog_->reject();
		if (menu_)
			delete menu_.data();
	}
	void open()
	{
		if (!ready_)
			return;
		if (dialog_) {
			dialog_->raise();
			dialog_->activateWindow();
			return;
		}
		QDialog dlg(static_cast<QWidget *>(obs_frontend_get_main_window()));
		dialog_ = &dlg;
		const auto generation = generation_;
		dlg.setWindowTitle(title_);
		dlg.resize(860, 420);
		auto *layout = new QVBoxLayout(&dlg);
		auto *enabled = new QCheckBox("Enable these game-state triggers");
		enabled->setChecked(enabled_);
		layout->addWidget(enabled);
		auto *hint = new QLabel(
			"Requires JKPS Rhythm Scene Director telemetry. Specific mode overrides Any mode; choose Do nothing to suppress inheritance. No actions on disconnect or repeated state. Studio Mode and editing suspend dispatch.");
		hint->setWordWrap(true);
		layout->addWidget(hint);
		auto *grid = new QTableWidget(7, 5);
		grid->setHorizontalHeaderLabels({"Any mode", "Standard", "Taiko", "Catch", "Mania"});
		grid->setVerticalHeaderLabels(
			{"Menu", "Song selection", "Gameplay", "Results", "Watching", "Editor", "Multiplayer"});
		grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
		const auto options = choices_();
		for (int state = 1; state <= 7; ++state)
			for (int mode = -1; mode <= 3; ++mode) {
				auto *box = new QComboBox;
				box->addItem(mode < 0 ? "No action" : "Inherit any-mode action", QString());
				if (mode >= 0)
					box->addItem("Do nothing (override)",
						     QString::fromLatin1(noRhythmAction.data(),
									 int(noRhythmAction.size())));
				for (const auto &pair : options)
					box->addItem(pair.second, pair.first);
				auto saved = rules_.value(ruleKey(state, mode)).toString();
				int row = box->findData(saved);
				if (row < 0 && !saved.isEmpty()) {
					box->addItem("Unavailable action", saved);
					row = box->count() - 1;
				}
				box->setCurrentIndex(qMax(0, row));
				grid->setCellWidget(state - 1, mode + 1, box);
			}
		layout->addWidget(grid);
		auto *live = new QLabel(connection_);
		live->setWordWrap(true);
		layout->addWidget(live);
		connectionLabel_ = live;
		auto *status = new QLabel(
			rejected_.isEmpty()
				? status_
				: QString("Saved rhythm triggers are invalid or unsupported. They remain disabled and preserved until you explicitly replace them."));
		status->setWordWrap(true);
		layout->addWidget(status);
		auto *preview =
			new QLabel("Select a cell to preview the effective action. No actions run while editing.");
		preview->setWordWrap(true);
		layout->addWidget(preview);
		auto refreshPreview = [&, preview] {
			int row = grid->currentRow(), col = grid->currentColumn();
			if (row < 0 || col < 0)
				return;
			auto *chosen = static_cast<QComboBox *>(grid->cellWidget(row, col));
			auto *fallback = static_cast<QComboBox *>(grid->cellWidget(row, 0));
			auto specific = chosen->currentData().toString().toStdString();
			auto general = fallback->currentData().toString().toStdString();
			auto value = resolveRhythmAction(specific, general);
			QString name = "No action";
			if (!value.empty()) {
				name = "Unavailable action";
				for (auto &pair : options)
					if (pair.first.toStdString() == value) {
						name = pair.second;
						break;
					}
			}
			preview->setText("Dry run: " + name + " — no changes made.");
		};
		connect(grid, &QTableWidget::currentCellChanged, &dlg, [&](int, int, int, int) { refreshPreview(); });
		for (int r = 0; r < 7; ++r)
			for (int c = 0; c < 5; ++c) {
				auto *box = static_cast<QComboBox *>(grid->cellWidget(r, c));
				connect(box, &QComboBox::currentIndexChanged, &dlg, [&, r, c](int) {
					grid->setCurrentCell(r, c);
					refreshPreview();
				});
			}

		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
		layout->addWidget(buttons);
		if (!rejected_.isEmpty())
			buttons->button(QDialogButtonBox::Save)->setText("Replace rejected configuration");
		connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
		if (dlg.exec() == QDialog::Accepted && ready_ && generation == generation_) {
			QJsonObject next;
			for (int state = 1; state <= 7; ++state)
				for (int mode = -1; mode <= 3; ++mode) {
					auto *box = static_cast<QComboBox *>(grid->cellWidget(state - 1, mode + 1));
					const auto value = box->currentData().toString();
					if (!value.isEmpty())
						next.insert(ruleKey(state, mode), value);
				}
			rules_ = next;
			enabled_ = enabled->isChecked();
			rejected_.clear();
			++generation_;
			obs_frontend_save();
		}
		connectionLabel_.clear();
		dialog_.clear();
	}

private:
	static QString ruleKey(int state, int mode) { return QString::number(state) + ":" + QString::number(mode); }
	static void signal(void *data, const char *name, calldata_t *call)
	{
		if (std::strcmp(name, "jkps_game_state_changed") != 0)
			return;
		auto *self = static_cast<RhythmTriggers *>(data);
		const int state = int(calldata_int(call, "state")), mode = int(calldata_int(call, "mode"));
		const bool connected = calldata_bool(call, "connected");
		// The v1 producer contract is GUI-thread only. Queued dispatch avoids
		// reentering the producer's scene-switching transaction.
		const auto generation = self->generation_;
		QMetaObject::invokeMethod(
			self,
			[self, state, mode, connected, generation] {
				if (generation != self->generation_ || !self->ready_)
					return;
				static constexpr const char *states[] = {"Unknown",  "Menu",       "Song selection",
									 "Gameplay", "Results",    "Watching",
									 "Editor",   "Multiplayer"};
				static constexpr const char *modes[] = {"Unknown mode", "Standard", "Taiko", "Catch",
									"Mania"};
				self->connection_ = connected && state >= 1 && state <= 7 && mode >= -1 && mode <= 3
							    ? QString("Telemetry connected: %1 · %2")
								      .arg(states[state], modes[mode + 1])
							    : QString("Telemetry unavailable — no actions");
				if (self->connectionLabel_)
					self->connectionLabel_->setText(self->connection_);
				if (!self->gate_.accept(state, mode, connected))
					return;
				if (!self->enabled_ || self->dialog_ || obs_frontend_preview_program_mode_active())
					return;
				auto specific = self->rules_.value(ruleKey(state, mode)).toString().toStdString();
				auto fallback = self->rules_.value(ruleKey(state, -1)).toString().toStdString();
				auto chosen = resolveRhythmAction(specific, fallback);
				if (chosen.empty())
					return;
				auto action = QString::fromUtf8(chosen.data(), int(chosen.size()));
				const bool accepted = self->run_(action);
				self->status_ = accepted ? "Dispatched: " + action : "Skipped or refused: " + action;
				blog(LOG_INFO, "[%s] %s", qPrintable(self->title_), qPrintable(self->status_));
			},
			Qt::QueuedConnection);
	}
	static void save(obs_data_t *data, bool saving, void *ptr)
	{
		auto &self = *static_cast<RhythmTriggers *>(ptr);
		if (saving) {
			const auto bytes = self.rejected_.isEmpty()
						   ? QJsonDocument(QJsonObject{{"version", 1},
									       {"enabled", self.enabled_},
									       {"rules", self.rules_}})
							     .toJson(QJsonDocument::Compact)
						   : self.rejected_;
			obs_data_set_string(data, self.key_, bytes.constData());
			return;
		}
		++self.generation_;
		self.gate_.reset();
		self.enabled_ = false;
		self.rules_ = {};
		const char *raw = obs_data_get_string(data, self.key_);
		self.rejected_ = raw ? QByteArray(raw) : QByteArray{};
		if (self.rejected_.isEmpty())
			return;
		if (self.rejected_.size() > 65536)
			return;
		QJsonParseError error;
		const auto document = QJsonDocument::fromJson(self.rejected_, &error);
		if (error.error != QJsonParseError::NoError || !document.isObject())
			return;
		const auto object = document.object();
		if (object.size() != 3 || object.value("version") != QJsonValue(1) ||
		    !object.value("enabled").isBool() || !object.value("rules").isObject())
			return;
		const auto rules = object.value("rules").toObject();
		QJsonObject validated;
		for (int state = 1; state <= 7; ++state)
			for (int mode = -1; mode <= 3; ++mode) {
				const auto key = ruleKey(state, mode);
				if (!rules.contains(key))
					continue;
				const auto value = rules.value(key);
				if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 256 ||
				    value.toString().contains(QChar::Null))
					return;
				validated.insert(key, value);
			}
		if (validated.size() != rules.size())
			return;
		self.rules_ = validated;
		self.enabled_ = object.value("enabled").toBool();
		self.rejected_.clear();
	}
	static void frontend(enum obs_frontend_event event, void *ptr)
	{
		auto &self = *static_cast<RhythmTriggers *>(ptr);
		switch (event) {
		case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
			self.ready_ = true;
			break;
		case OBS_FRONTEND_EVENT_EXIT:
			self.frontendExited_ = true;
			[[fallthrough]];
		case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
		case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
			self.ready_ = false;
			++self.generation_;
			self.gate_.reset();
			self.connection_ = "Waiting for telemetry from Rhythm Scene Director";
			if (self.dialog_)
				self.dialog_->reject();
			break;
		default:
			break;
		}
	}
	const char *key_;
	QString title_, status_ = "Waiting for game-state events";
	Choices choices_;
	Run run_;
	QPointer<QAction> menu_;
	QPointer<QDialog> dialog_;
	QPointer<QLabel> connectionLabel_;
	QString connection_ = "Waiting for telemetry from Rhythm Scene Director";
	QJsonObject rules_;
	QByteArray rejected_;
	RhythmGate gate_;
	quint64 generation_ = 0;
	bool ready_ = false, enabled_ = false, frontendExited_ = false;
};
} // namespace mqr
