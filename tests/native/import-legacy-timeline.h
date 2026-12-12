#pragma once
#include <QApplication>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QTimer>

// Existing provider probes author a legacy file in their isolated HOME.
// Import explicitly now that the live dock uses collection-local banks.
inline bool importLegacyTimeline(QMainWindow *main)
{
	auto *menu = main->findChild<QMenu *>("timeline-bank-menu");
	if (!menu)
		return false;
	QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection);
	for (auto *action : menu->actions()) {
		if (action->objectName() != "timeline-bank-legacy" || !action->isEnabled())
			continue;
		bool confirmed = false;
		QObject context;
		QTimer::singleShot(100, &context, [&] {
			if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
				confirmed = true;
				dialog->button(QMessageBox::Yes)->click();
			}
		});
		action->trigger();
		return confirmed;
	}
	return false;
}
