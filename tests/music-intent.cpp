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

	// Direct imports share the production cue evaluator, never retime a sidecar.
	const auto current =
		R"({"meta":{"durationMs":10000,"bpm":150,"sampleRate":22050},"features":{"rms":{"fps":30}},"rhythmic":{"tempo":150,"beats":[0.4,0.8,1.2,1.6],"downbeats":[0.4],"onsets":[0.4,0.6]}})";
	MusicIntentTrack direct;
	CHECK(direct.loadImported(current));
	CHECK(direct.size() == 6);
	auto repaired = QJsonDocument::fromJson(current).object();
	auto repairMeta = repaired.value("meta").toObject();
	repairMeta.insert("rhythmClockRepair", QJsonObject{{"method", "legacy-512-hop-exact-fresh-match-v1"},
							   {"sourceSidecarSha256", QString(64, 'a')},
							   {"verifiedRhythmAudioSha256", QString(64, 'b')}});
	repaired.insert("meta", repairMeta);
	CHECK(direct.loadImported(QJsonDocument(repaired).toJson()) && direct.size() == 6);
	repairMeta.insert("sourceAudioSha256", QString(64, 'c'));
	repaired.insert("meta", repairMeta);
	CHECK(!direct.loadImported(QJsonDocument(repaired).toJson()) && direct.size() == 6);
	CHECK(!direct.loadImported(
		R"({"meta":{"durationMs":1000,"bpm":120},"rhythmic":{"onsets":[0.4]},"rhythmMap":[]})"));
	CHECK(direct.levels(400, true)[0] == 1);
	CHECK(direct.levels(400, true)[1] == 1);
	CHECK(direct.levels(600, true)[1] == 1);
	CHECK(direct.levels(600, false)[1] == 0);
	CHECK(direct.levels(1200, true)[0] == 1);
	CHECK(direct.levels(1200, true)[2] == 0);
	CHECK(!direct.loadImported(R"({"meta":{"durationMs":1000,"bpm":120},"rhythmic":{"beats":[1.1]}})") &&
	      direct.size() == 6);
	CHECK(!direct.loadImported(R"({"meta":{"durationMs":1000,"bpm":120},"rhythmic":{"beats":[0.5,0.4]}})"));
	CHECK(!direct.loadImported(
		R"({"meta":{"durationMs":1000,"bpm":120},"rhythmic":{"beats":[0.5]},"rhythmMap":{"beats":[0.6]}})"));
	CHECK(!direct.loadImported(R"({"meta":{"durationMs":1000,"bpm":120},"rhythmic":{"tempo":90,"beats":[0.5]}})"));
	CHECK(!direct.loadImported(R"({"meta":{"durationMs":1000,"bpm":120},"rhythmic":{"onsets":[true]}})"));
	CHECK(!direct.loadImported(
		R"({"meta":{"durationMs":1000,"bpm":120,"sourceAudioSha256":"invalid"},"rhythmic":{"onsets":[0.2]}})"));
	CHECK(!direct.loadImported(
		R"({"meta":{"durationMs":1000,"bpm":120,"rhythmClockRepair":{"method":"fake"}},"rhythmic":{"onsets":[0.2]}})"));
	CHECK(!direct.loadImported(R"({"meta":{"durationMs":1000,"bpm":120},"rhythmic":{"onsets":[]}})"));
	QJsonArray legacyBeats;
	for (int i = 1; i <= 23; ++i)
		legacyBeats.append(i * 12. * 512 / 22050);
	QJsonObject legacy{{"meta", QJsonObject{{"durationMs", 10000}, {"bpm", 150}, {"sampleRate", 22050}}},
			   {"features", QJsonObject{{"rms", QJsonObject{{"fps", 30}}}}},
			   {"rhythmic", QJsonObject{{"beats", legacyBeats},
						    {"downbeats", QJsonArray{legacyBeats.first()}},
						    {"onsets", QJsonArray{0.4, 0.8}}}}};
	CHECK(!direct.loadImported(QJsonDocument(legacy).toJson()));
	CHECK(direct.size() == 6); // Rejected old data retains last working track.
	CHECK(direct.levels(400, true)[0] == 1);
	CHECK(direct.levels(400, true)[1] == 1);
	CHECK(direct.loadImported(R"([{"id":"still-authored","type":"lyric_emphasis","timeMs":0,"strength":0.5}])"));
	CHECK(direct.size() == 1 && direct.levels(0, true)[3] == 0.5f && direct.description().isEmpty());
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
		CHECK(file.open(QIODevice::ReadOnly) && track.loadImported(file.read(droplette::MaxSidecarBytes + 1)));
		std::cout << "AUTHORED_FILE_CUES=" << track.size() << "\n";
		std::cout << "IMPORT_KIND=" << track.description().toStdString() << "\n";
	}
	std::cout << "MUSIC_INTENT_PASS=1\n";
}
