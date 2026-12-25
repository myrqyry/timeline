#include "browser-link.h"
#include <obs-frontend-api.h>
#include <QAction>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

BrowserLink::BrowserLink(MusicReader music) : music_(std::move(music))
{
	menu_ = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("Synapse Browser Link"));
	if (menu_) {
		menu_->setObjectName("timeline-synapse-browser-link");
		menu_->setEnabled(false);
		connect(menu_, &QAction::triggered, this, [this] { open(); });
	}
	timer_.setInterval(33);
	connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
}
BrowserLink::~BrowserLink()
{
	setReady(false);
	if (menu_)
		delete menu_.data();
}
void BrowserLink::setReady(bool ready)
{
	ready_ = ready;
	if (menu_)
		menu_->setEnabled(ready);
	if (!ready) {
		timer_.stop();
		targets_.clear();
		if (dialog_)
			dialog_->reject();
		return;
	}
	refresh();
	timer_.start();
}
void BrowserLink::refresh()
{
	targets_.clear();
	obs_enum_sources(
		[](void *ctx, obs_source_t *source) {
			auto &targets = *static_cast<QStringList *>(ctx);
			if (synapse::browserSignalLinked(source))
				targets.append(QString::fromUtf8(obs_source_get_uuid(source)));
			return targets.size() < 32;
		},
		&targets_);
	scan_.restart();
	const int interval = targets_.isEmpty() ? 1000 : 33;
	if (timer_.interval() != interval)
		timer_.setInterval(interval);
}
void BrowserLink::tick()
{
	if (!ready_)
		return;
	if (!scan_.isValid() || scan_.elapsed() >= 1000)
		refresh();
	if (targets_.isEmpty())
		return;
	synapse::AudienceEnvelopeV1 a{};
	synapse_music_intent_v1 m{};
	synapse::read_audience_v1(a);
	if (!music_ || !music_(m))
		m = {};
	const auto payload = synapse::browserSignalPayload(a, m, os_gettime_ns(), QDateTime::currentMSecsSinceEpoch());
	for (const auto &id : targets_) {
		OBSSourceAutoRelease source(obs_get_source_by_uuid(id.toUtf8().constData()));
		if (source && obs_source_showing(source))
			synapse::dispatchBrowserSignal(source, payload);
	}
}
void BrowserLink::open()
{
	if (!ready_)
		return;
	if (dialog_) {
		dialog_->raise();
		dialog_->activateWindow();
		return;
	}
	QDialog dialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
	dialog_ = &dialog;
	dialog.setWindowTitle("Synapse Browser Link");
	dialog.resize(480, 390);
	auto *layout = new QVBoxLayout(&dialog);
	auto *hint = new QLabel(
		"Select the Browser Sources that should react to Timeline's audience and music signals. "
		"No port, token or separate service. Select only trusted overlay pages. Only the selected pages receive read-only visual levels. "
		"Changing a source URL or local file requires linking it again.");
	hint->setWordWrap(true);
	layout->addWidget(hint);
	auto *list = new QListWidget(&dialog);
	list->setObjectName("synapseBrowserSources");
	obs_enum_sources(
		[](void *ctx, obs_source_t *source) {
			auto *list = static_cast<QListWidget *>(ctx);
			const auto identity = synapse::browserSignalIdentity(source);
			if (!identity.isEmpty()) {
				auto *item = new QListWidgetItem(QString::fromUtf8(obs_source_get_name(source)), list);
				item->setData(Qt::UserRole, QString::fromUtf8(obs_source_get_uuid(source)));
				item->setData(Qt::UserRole + 1, identity);
				item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
				item->setCheckState(synapse::browserSignalLinked(source) ? Qt::Checked : Qt::Unchecked);
			}
			return list->count() < 128;
		},
		list);
	list->sortItems();
	layout->addWidget(list);
	if (!list->count()) {
		auto *none = new QLabel(
			"No Browser Sources found. Add your Overlay Kit or Hitumote URL as an OBS Browser Source first.");
		none->setWordWrap(true);
		layout->addWidget(none);
	}
	auto *status = new QLabel(&dialog);
	status->setWordWrap(true);
	auto updateStatus = [this, status] {
		synapse::AudienceEnvelopeV1 a{};
		synapse_music_intent_v1 m{};
		const bool audience = synapse::read_audience_v1(a);
		const bool music = music_ && music_(m) && synapse_music_intent_valid(&m, os_gettime_ns());
		status->setText(QString("Audience: %1 · Music: %2\nLinked pages reconnect automatically when shown. "
					"OBS dispatch is not a browser acknowledgment.")
					.arg(audience ? "available" : "arm Crowd Conductor",
					     music ? "available" : "load music intent"));
	};
	QTimer statusTimer;
	statusTimer.setInterval(500);
	connect(&statusTimer, &QTimer::timeout, &dialog, updateStatus);
	updateStatus();
	statusTimer.start();
	layout->addWidget(status);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
	layout->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
		int checked = 0;
		for (int i = 0; i < list->count(); ++i)
			checked += list->item(i)->checkState() == Qt::Checked;
		if (checked > 32) {
			statusTimer.stop();
			status->setText("Select at most 32 Browser Sources.");
			return;
		}
		// Validate the complete selection before applying. A replaced source
		// may no longer represent the page the operator saw.
		for (int i = 0; i < list->count(); ++i) {
			auto *item = list->item(i);
			OBSSourceAutoRelease source(
				obs_get_source_by_uuid(item->data(Qt::UserRole).toString().toUtf8().constData()));
			if (synapse::browserSignalIdentity(source) != item->data(Qt::UserRole + 1).toString()) {
				statusTimer.stop();
				status->setText("A Browser Source changed. Close and reopen the link dialog.");
				return;
			}
		}
		for (int i = 0; i < list->count(); ++i) {
			auto *item = list->item(i);
			OBSSourceAutoRelease source(
				obs_get_source_by_uuid(item->data(Qt::UserRole).toString().toUtf8().constData()));
			synapse::setBrowserSignalLink(source, item->data(Qt::UserRole + 1).toString(),
						      item->checkState() == Qt::Checked);
		}
		refresh();
		obs_frontend_save();
		dialog.accept();
	});
	dialog.exec();
	dialog_.clear();
}
