#include "streamerbot-input.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <obs.h>
#include <utility>

namespace {
constexpr qsizetype maxLine = 65536;
constexpr qsizetype maxBatch = 2 * maxLine;
} // namespace

StreamerbotInput::StreamerbotInput(Receive receive) : receive_(std::move(receive))
{
	node_ = qEnvironmentVariable("TIMELINE_STREAMERBOT_NODE");
	entry_ = qEnvironmentVariable("TIMELINE_STREAMERBOT_PIPE");
	config_ = qgetenv("TIMELINE_STREAMERBOT_CONFIG");
	if (node_.isEmpty() && entry_.isEmpty() && config_.isEmpty())
		return;
	const auto config = config_.size() <= 16384 ? QJsonDocument::fromJson(config_).object() : QJsonObject{};
	const auto platform = config.contains("platform") ? config["platform"].toString() : QString("twitch");
	const auto channel = config["channelName"].toString().trimmed().toLower();
	static const QRegularExpression validChannel("^[a-z0-9_]{1,25}$");
	if ((platform != "twitch" && platform != "kick") || !validChannel.match(channel).hasMatch()) {
		blog(LOG_WARNING, "[Timeline] Invalid Streamer.bot room configuration");
		return;
	}
	platform_ = platform;
	channel_ = channel;
	const QFileInfo node(node_), entry(entry_);
	validRuntime_ = node.isAbsolute() && node.isFile() && node.isExecutable() && entry.isAbsolute() &&
			entry.isFile() && entry.isReadable();
	if (!validRuntime_)
		blog(LOG_WARNING, "[Timeline] Streamer.bot runtime unavailable; configured room reserved");
	connect(&process_, &QProcess::readyReadStandardError, this, [this] { process_.readAllStandardError(); });
	connect(&process_, &QProcess::readyReadStandardOutput, this, &StreamerbotInput::readOutput);
	connect(&process_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
		[this](int, QProcess::ExitStatus) {
			const bool restart = retiring_ && wanted_;
			connected_ = false;
			retiring_ = false;
			buffer_.clear();
			process_.readAllStandardOutput();
			if (restart)
				launch();
			else if (wanted_)
				blog(LOG_WARNING, "[Timeline] Streamer.bot automation input exited");
		});
	connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
		connected_ = false;
		if (error == QProcess::FailedToStart) {
			retiring_ = false;
			blog(LOG_WARNING, "[Timeline] Streamer.bot automation input could not start: %s", qPrintable(process_.errorString()));
		}
	});
}

StreamerbotInput::~StreamerbotInput()
{
	process_.disconnect(this);
	stop();
}

bool StreamerbotInput::matches(const QString &platform, const QString &channel) const
{
	return !platform_.isEmpty() && platform == platform_ && channel == channel_;
}

void StreamerbotInput::start()
{
	if (!validRuntime_)
		return;
	wanted_ = true;
	if (process_.state() == QProcess::NotRunning)
		launch();
}

void StreamerbotInput::launch()
{
	if (!wanted_ || process_.state() != QProcess::NotRunning)
		return;
	buffer_.clear();
	connected_ = false;
	retiring_ = false;
	auto env = QProcessEnvironment::systemEnvironment();
	env.remove("TIMELINE_STREAMERBOT_CONFIG");
	env.insert("CHATBUS_COMPANION_STREAMERBOT", QString::fromUtf8(config_));
	process_.setProcessEnvironment(env);
	process_.setProgram(node_);
	process_.setArguments({entry_});
	process_.start();
}

void StreamerbotInput::stop()
{
	wanted_ = false;
	connected_ = false;
	buffer_.clear();
	if (process_.state() != QProcess::NotRunning) {
		retiring_ = true;
		process_.kill();
	}
}

void StreamerbotInput::rejectOutput()
{
	blog(LOG_WARNING, "[Timeline] Streamer.bot automation input refused malformed or excessive output");
	stop();
}

void StreamerbotInput::readOutput()
{
	const auto bytes = process_.readAllStandardOutput();
	if (!wanted_ || retiring_)
		return;
	if (bytes.size() > maxBatch || buffer_.size() + bytes.size() > maxBatch) {
		rejectOutput();
		return;
	}
	buffer_ += bytes;
	int count = 0;
	for (;;) {
		const auto newline = buffer_.indexOf('\n');
		if (newline < 0)
			break;
		if (newline > maxLine || ++count > 64) {
			rejectOutput();
			return;
		}
		QJsonParseError error;
		const auto packet = QJsonDocument::fromJson(buffer_.left(newline), &error).object();
		buffer_.remove(0, newline + 1);
		if (error.error != QJsonParseError::NoError || packet.isEmpty()) {
			rejectOutput();
			return;
		}
		if (packet["type"] == "state") {
			connected_ = packet["state"] == "connected";
		} else if (packet["type"] == "error") {
			connected_ = false;
			blog(LOG_WARNING, "[Timeline] Streamer.bot automation feed unavailable");
		} else if (packet["type"] == "event" && connected_) {
			const auto event = packet["event"].toObject();
			if (matches(event["platform"].toString(), event["channelName"].toString()))
				receive_(event);
		}
		if (!wanted_ || retiring_)
			return;
	}
	if (buffer_.size() > maxLine)
		rejectOutput();
}
