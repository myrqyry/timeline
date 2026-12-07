#include "../src/music-intent-track.hpp"
#include <iostream>
#include <QFile>
#define CHECK(x) do{if(!(x)){std::cerr<<"intent failure "<<__LINE__<<std::endl;return 1;}}while(0)
int main(int argc, char **argv)
{
	MusicIntentTrack track;
	CHECK(track.load(
		R"([{"id":"a","type":"beat_pulse","timeMs":500,"strength":0.8},{"id":"b","type":"accent_hit","timeMs":600,"strength":1},{"id":"c","type":"lyric_emphasis","timeMs":700,"durationMs":500,"strength":0.5}])"));
	CHECK(track.size() == 3);
	CHECK(track.levels(500, true)[0] > .79f);
	CHECK(track.levels(625, true)[1] > .89f);
	CHECK(track.levels(900, true)[3] > .29f);
	CHECK(track.levels(500, false)[0] == 0);
	CHECK(track.levels(1500, true)[3] == 0);
	CHECK(track.levels(500, true)[0] > .79f);
	CHECK(!track.load(R"([{"id":"x","type":"beat_pulse","timeMs":500,"strength":2}])") && track.size() == 3);
	CHECK(!track.load(R"([{"id":"x","type":"not_real","timeMs":500,"strength":1}])"));
	CHECK(!track.load(
		R"([{"id":"x","type":"beat_pulse","timeMs":500,"strength":1},{"id":"x","type":"beat_pulse","timeMs":600,"strength":1}])"));
	synapse_music_intent_v1 snap{};
	snap.version = 1;
	snap.size = sizeof(snap);
	snap.timestamp_ns = 1000000000;
	snap.position_ms = 500;
	snap.levels[0] = .8f;
	CHECK(synapse_music_intent_valid(&snap, 1099999999));
	CHECK(!synapse_music_intent_valid(&snap, 1100000000));
	CHECK(!synapse_music_intent_valid(&snap, 999999999));
	snap.levels[2] = NAN;
	CHECK(!synapse_music_intent_valid(&snap, 1000000000));
	snap.levels[2] = 0;
	snap.version = 2;
	CHECK(!synapse_music_intent_valid(&snap, 1000000000));
	if (argc == 2) {
		QFile file(QString::fromLocal8Bit(argv[1]));
		CHECK(file.open(QIODevice::ReadOnly) && track.load(file.read(8 * 1024 * 1024 + 1)));
		std::cout << "AUTHORED_FILE_CUES=" << track.size() << "\n";
	}
	std::cout << "MUSIC_INTENT_PASS=1\n";
}
