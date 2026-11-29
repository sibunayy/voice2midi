// Checks the debug take recorder: record a sung tone, save, read the files back.
#include "DebugRecorder.h"
#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}
struct Sink final : v2m::EventSink {
    DebugRecorder* rec = nullptr;
    int notes = 0;
    void add(const v2m::MidiEvent& e) override {
        rec->onEvent(e);
        if (e.type == v2m::MidiEvent::NoteOn) ++notes;
    }
};
}

int main() {
    const double fs = 48000.0;
    v2m::VoiceEngine engine;
    v2m::EngineParams p;
    p.changeMs = 42.0f;
    engine.setParams(p);
    engine.prepare(fs);
    DebugRecorder rec;
    rec.prepare(fs);
    engine.setObserver(&rec);
    Sink sink; sink.rec = &rec;

    // 40 s: silence, then A3 (220 Hz) with harmonics. Only the last 30 s stay.
    std::vector<float> block(256);
    long long n = 0;
    const long long totalN = (long long) (40.0 * fs);
    while (n < totalN) {
        for (auto& x : block) {
            const double t = (double) n++ / fs;
            const bool on = std::fmod(t, 2.0) > 0.5;
            x = on ? (float) (0.2 * std::sin(2.0 * juce::MathConstants<double>::pi * 220 * t) + 0.1 * std::sin(2.0 * juce::MathConstants<double>::pi * 440 * t)) : 0.0f;
        }
        if (rec.beginChunk()) {
            engine.process(block.data(), (int) block.size(), sink);
            rec.endChunk(block.data(), (int) block.size());
        }
    }
    check(sink.notes >= 19, "engine plays notes while recording");
    check(std::abs(rec.recordedSeconds() - 30.0) < 0.01, "recorder keeps 30 s");

    auto dir = juce::File::createTempFile("v2m-takes");
    const auto wav = rec.save(dir, p);
    check(wav.existsAsFile(), "WAV file written");
    juce::WavAudioFormat fmt;
    std::unique_ptr<juce::AudioFormatReader> r(fmt.createReaderFor(new juce::FileInputStream(wav), true));
    check(r != nullptr && std::abs((double) r->lengthInSamples / r->sampleRate - 30.0) < 0.01, "WAV is 30 s long");
    check(r != nullptr && r->usesFloatingPointData && r->numChannels == 1, "WAV is mono float");

    const auto base = wav.getFileNameWithoutExtension();
    const auto params = dir.getChildFile(base + "-params.txt").loadFileAsString();
    v2m::EngineParams back;
    v2m::paramsFromText(back, params.toStdString());
    check(std::abs(back.changeMs - 42.0f) < 1e-4f, "params file round trip");

    juce::StringArray hops, midi;
    hops.addLines(dir.getChildFile(base + "-hops.csv").loadFileAsString());
    midi.addLines(dir.getChildFile(base + "-midi.csv").loadFileAsString());
    const int expectHops = (int) (30.0 * fs / v2m::VoiceEngine::hopSize);
    check(std::abs(hops.size() - 1 - expectHops) <= 2, "hop log covers 30 s");
    int ons = 0;
    for (auto& l : midi) if (l.contains(",on,")) ++ons;
    check(ons >= 14 && ons <= 16, "MIDI log holds the notes of the last 30 s");
    check(midi.size() > 1 && midi[1].upToFirstOccurrenceOf(",", false, false).getDoubleValue() >= 0.0, "MIDI times are relative to the take");
    dir.deleteRecursively();
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
