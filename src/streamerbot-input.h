#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <functional>

// Local trusted child only. No listener, shell, or remotely supplied executable.
class StreamerbotInput final : public QObject {
public:
	using Receive = std::function<void(const QJsonObject &)>;
	explicit StreamerbotInput(Receive receive);
	~StreamerbotInput() override;
	bool matches(const QString &platform, const QString &channel) const;
	void start();
	void stop();

private:
	void launch();
	void readOutput();
	void rejectOutput();
	Receive receive_;
	QProcess process_;
	QByteArray config_, buffer_;
	QString node_, entry_, platform_, channel_;
	bool wanted_ = false, retiring_ = false, connected_ = false, validRuntime_ = false;
};
