#pragma once
// Debug take recorder. Keeps the last 30 s of input audio, the per-hop analysis and the
// MIDI events in memory. "Save debug take" writes them to files:
//   <name>.wav         mono input (before Input Gain), 32-bit float
//   <name>-params.txt  the engine settings (name=value), for tools/v2m_offline
//   <name>-hops.csv    pitch, confidence, level, gate and note decision per hop
//   <name>-midi.csv    note-on, note-off and pitch-bend events
// The audio thread only writes into memory reserved in prepare(). No allocation, no locks.
#include "dsp/EngineParamsIO.h"
#include "dsp/VoiceEngine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <thread>
#include <vector>

class DebugRecorder final : public v2m::HopObserver {
public:
    static constexpr double seconds = 30.0;

    void prepare(double sampleRate) {
        frozen.store(true);
        waitForAudioThread();
        rate = sampleRate > 0 ? sampleRate : 48000.0;
        audio.assign((size_t) (seconds * rate) + 1, 0.0f);
        hops.assign((size_t) (seconds * rate / v2m::VoiceEngine::hopSize) + 16, {});
        events.assign(16384, {});
        total.store(0); hopCount.store(0); eventCount.store(0);
        frozen.store(false);
    }

    // Audio thread: call before engine.process() for each chunk.
    bool beginChunk() {
        if (frozen.load(std::memory_order_acquire) || audio.empty()) return false;
        busy.store(true, std::memory_order_release);
        if (frozen.load(std::memory_order_acquire)) { busy.store(false); return false; }
        chunkStart = total.load(std::memory_order_relaxed);
        active = true;
        return true;
    }
    // Audio thread: call after engine.process() with the same mono samples.
    void endChunk(const float* mono, int n) {
        if (!active) return;
        const size_t cap = audio.size();
        long long t = chunkStart;
        for (int i = 0; i < n; ++i, ++t) audio[(size_t) (t % (long long) cap)] = mono[i];
        total.store(t, std::memory_order_release);
        active = false;
        busy.store(false, std::memory_order_release);
    }

    void onHop(const v2m::HopInfo& h) override {
        if (!active) return;
        const long long k = hopCount.load(std::memory_order_relaxed);
        hops[(size_t) (k % (long long) hops.size())] = { chunkStart + h.sampleOffset, h };
        hopCount.store(k + 1, std::memory_order_release);
    }
    void onEvent(const v2m::MidiEvent& e) {
        if (!active) return;
        const long long k = eventCount.load(std::memory_order_relaxed);
        events[(size_t) (k % (long long) events.size())] = { chunkStart + e.sampleOffset, e };
        eventCount.store(k + 1, std::memory_order_release);
    }

    // Message thread. Writes the files into dir. Returns the WAV file, or {} on failure.
    juce::File save(const juce::File& dir, const v2m::EngineParams& params) {
        frozen.store(true);
        waitForAudioThread();
        const long long end = total.load();
        const long long n = std::min<long long>(end, (long long) audio.size());
        const long long start = end - n;
        juce::AudioBuffer<float> buf(1, (int) std::max<long long>(1, n));
        buf.clear();
        for (long long i = 0; i < n; ++i) buf.setSample(0, (int) i, audio[(size_t) ((start + i) % (long long) audio.size())]);

        juce::String hopRows = "time_s,freq_hz,confidence,level_db,gate,onset,voiced,sung,held\n";
        const long long hc = hopCount.load();
        for (long long k = std::max(0LL, hc - (long long) hops.size()); k < hc; ++k) {
            const auto& r = hops[(size_t) (k % (long long) hops.size())];
            if (r.time < start) continue;
            hopRows << juce::String((double) (r.time - start) / rate, 6) << "," << juce::String(r.h.frequency, 2) << ","
                    << juce::String(r.h.confidence, 3) << "," << juce::String(r.h.levelDb, 1) << ","
                    << (int) r.h.gateOpen << "," << (int) r.h.onset << "," << (int) r.h.voiced << ","
                    << juce::String(r.h.sung, 3) << "," << r.h.held << "\n";
        }
        juce::String midiRows = "time_s,type,channel,note,velocity,bend\n";
        const long long ec = eventCount.load();
        for (long long k = std::max(0LL, ec - (long long) events.size()); k < ec; ++k) {
            const auto& r = events[(size_t) (k % (long long) events.size())];
            if (r.time < start) continue;
            const char* type = r.e.type == v2m::MidiEvent::NoteOn ? "on" : r.e.type == v2m::MidiEvent::NoteOff ? "off" : "bend";
            midiRows << juce::String((double) (r.time - start) / rate, 6) << "," << type << "," << r.e.channel << ","
                     << r.e.note << "," << r.e.velocity << "," << r.e.bend << "\n";
        }
        frozen.store(false);

        if (!dir.createDirectory()) return {};
        const auto name = "take-" + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S");
        const auto wav = dir.getChildFile(name + ".wav");
        {
            juce::WavAudioFormat format;
            auto file = std::make_unique<juce::FileOutputStream>(wav);
            if (!file->openedOk()) return {};
            std::unique_ptr<juce::OutputStream> stream = std::move(file);
            auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions {}
                                                             .withSampleRate(rate)
                                                             .withNumChannels(1)
                                                             .withBitsPerSample(32)
                                                             .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
            if (writer == nullptr) return {};
            writer->writeFromAudioSampleBuffer(buf, 0, buf.getNumSamples());
        }
        juce::String header = "# Voice2Midi debug take\n# sampleRate=" + juce::String(rate) + "\n";
        dir.getChildFile(name + "-params.txt").replaceWithText(header + juce::String(v2m::paramsToText(params)));
        dir.getChildFile(name + "-hops.csv").replaceWithText(hopRows);
        dir.getChildFile(name + "-midi.csv").replaceWithText(midiRows);
        return wav;
    }

    double recordedSeconds() const { return std::min(seconds, (double) total.load() / rate); }

private:
    void waitForAudioThread() {
        // The audio thread holds "busy" for one chunk at most (a few ms).
        for (int i = 0; i < 2000 && busy.load(std::memory_order_acquire); ++i)
            std::this_thread::sleep_for(std::chrono::microseconds(100));
    }

    struct HopRow { long long time = 0; v2m::HopInfo h; };
    struct EventRow { long long time = 0; v2m::MidiEvent e; };
    double rate = 48000.0;
    std::vector<float> audio;
    std::vector<HopRow> hops;
    std::vector<EventRow> events;
    std::atomic<long long> total { 0 }, hopCount { 0 }, eventCount { 0 };
    std::atomic<bool> frozen { true }, busy { false };
    long long chunkStart = 0;
    bool active = false;
};
