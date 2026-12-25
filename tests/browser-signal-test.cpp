#include "browser-signal-v1.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>
#include <stdexcept>

static void check(bool value, const char *message)
{
	if (!value)
		throw std::runtime_error(message);
}
static int received = 0;
static QByteArray last;
static void event(void *, calldata_t *data)
{
	check(QByteArray(calldata_string(data, "eventName")) == synapse::browserSignalEvent, "fixed event name");
	last = QByteArray(calldata_string(data, "jsonString"));
	++received;
}
static void *create(obs_data_t *, obs_source_t *source)
{
	proc_handler_add(obs_source_get_proc_handler(source),
			 "void javascript_event(string eventName, string jsonString)", event, nullptr);
	return source;
}
int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	check(obs_startup("en-US", nullptr, nullptr), "libobs startup");
	obs_source_info info{};
	info.id = "browser_source";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_CUSTOM_DRAW;
	info.get_name = [](void *) {
		return "Mock browser";
	};
	info.create = create;
	info.destroy = [](void *) {
	};
	obs_register_source(&info);
	const uint64_t now = 1000000000ULL;
	synapse::AudienceEnvelopeV1 a{};
	a.timestamp_ns = now - 200000001;
	a.session = 1;
	a.level = .5f;
	a.participants = 12;
	synapse_music_intent_v1 m{};
	m.version = 1;
	m.size = sizeof(m);
	m.timestamp_ns = now - 30000001;
	m.levels[0] = .8f;
	auto payload = synapse::browserSignalPayload(a, m, now, 10000);
	auto parsed = QJsonDocument::fromJson(payload).object();
	check(parsed.value("audience").toObject().value("timestamp").toInt() == 9799,
	      "original audience age rounded up");
	check(parsed.value("music").toObject().value("timestamp").toInt() == 9969, "original music age rounded up");
	check(parsed.value("music").toObject().value("levels").toArray().size() == 8, "eight native lanes");
	a.timestamp_ns = 1;
	m.timestamp_ns = 1;
	parsed = QJsonDocument::fromJson(synapse::browserSignalPayload(a, m, now, 10000)).object();
	check(parsed.value("audience").isNull() && parsed.value("music").isNull(), "stale providers unavailable");
	{
		OBSDataAutoRelease data(obs_data_create());
		obs_data_set_string(data, "url", "https://example.test/wall#secret");
		OBSSourceAutoRelease target(obs_source_create("browser_source", "target", data, nullptr));
		OBSSourceAutoRelease decoy(obs_source_create("browser_source", "decoy", data, nullptr));
		check(target && decoy, "actual libobs sources");
		const auto hash = synapse::browserSignalIdentity(target);
		check(hash.size() == 64 && !hash.contains("secret"), "destination hashed");
		check(!synapse::dispatchBrowserSignal(target, payload), "unlinked target never receives");
		check(synapse::setBrowserSignalLink(target, hash, true), "operator link");
		check(synapse::dispatchBrowserSignal(target, payload) && received == 1 && last == payload,
		      "actual source proc");
		check(!synapse::dispatchBrowserSignal(decoy, payload) && received == 1,
		      "same URL decoy receives nothing");
		obs_source_set_name(target, "renamed");
		check(synapse::dispatchBrowserSignal(target, payload), "rename preserves link");
		OBSDataAutoRelease change(obs_data_create());
		obs_data_set_string(change, "url", "https://example.test/other");
		obs_source_update(target, change);
		check(!synapse::dispatchBrowserSignal(target, payload), "changed destination fails closed");
		const auto next = synapse::browserSignalIdentity(target);
		check(!synapse::setBrowserSignalLink(target, hash, true) &&
			      synapse::setBrowserSignalLink(target, next, true),
		      "explicit relink");
		check(synapse::setBrowserSignalLink(target, next, false) &&
			      !synapse::dispatchBrowserSignal(target, payload),
		      "unlink");
	}
	obs_wait_for_destroy_queue();
	obs_shutdown();
	std::cout << "Browser signal freshness, destination authorization and actual libobs proc PASS\n";
}
