// Offline runner: plays a WAV file through the Voice2Midi engine, as the plugin does live.
// Use it to replay a debug take, or to score the engine on a labelled data set.
//
//   v2m_offline input.wav [--params take.txt] [--set name=value ...]
//               [--block 128] [--notes notes.csv] [--hops hops.csv]
//
// notes.csv: onset_s,offset_s,note,velocity,channel  (one row per note)
// hops.csv : time_s,freq_hz,confidence,level_db,gate,onset,voiced,sung,held
#include "EngineParamsIO.h"
#include "VoiceEngine.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

bool readWav(const std::string& path, std::vector<float>& mono, double& rate) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto u16 = [&](size_t o) { return (uint32_t) (uint8_t) d[o] | ((uint32_t) (uint8_t) d[o + 1] << 8); };
    auto u32 = [&](size_t o) { return u16(o) | (u16(o + 2) << 16); };
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0) return false;
    int format = 0, channels = 0, bits = 0;
    size_t pos = 12, dataPos = 0, dataLen = 0;
    while (pos + 8 <= d.size()) {
        const uint32_t len = u32(pos + 4);
        if (std::memcmp(d.data() + pos, "fmt ", 4) == 0) {
            format = (int) u16(pos + 8);
            channels = (int) u16(pos + 10);
            rate = (double) u32(pos + 12);
            bits = (int) u16(pos + 22);
            if (format == 0xFFFE && len >= 26) format = (int) u16(pos + 32); // WAVE_FORMAT_EXTENSIBLE
        } else if (std::memcmp(d.data() + pos, "data", 4) == 0) {
            dataPos = pos + 8;
            dataLen = std::min<size_t>(len, d.size() - dataPos);
        }
        pos += 8 + len + (len & 1);
    }
    if (dataPos == 0 || channels <= 0 || (format != 1 && format != 3)) return false;
    const int bytes = bits / 8;
    const size_t frames = dataLen / (size_t) (bytes * channels);
    mono.assign(frames, 0.0f);
    for (size_t i = 0; i < frames; ++i) {
        double sum = 0.0;
        for (int c = 0; c < channels; ++c) {
            const size_t o = dataPos + (i * (size_t) channels + (size_t) c) * (size_t) bytes;
            double v = 0.0;
            if (format == 3 && bits == 32) { float x; std::memcpy(&x, d.data() + o, 4); v = x; }
            else if (format == 3 && bits == 64) { double x; std::memcpy(&x, d.data() + o, 8); v = x; }
            else if (bits == 16) v = (int16_t) u16(o) / 32768.0;
            else if (bits == 24) { int32_t x = (int32_t) (u16(o) | ((uint32_t) (uint8_t) d[o + 2] << 16)); if (x & 0x800000) x -= 0x1000000; v = x / 8388608.0; }
            else if (bits == 32) v = (int32_t) u32(o) / 2147483648.0;
            else if (bits == 8) v = ((uint8_t) d[o] - 128) / 128.0;
            sum += v;
        }
        mono[i] = (float) (sum / channels);
    }
    return true;
}

struct NoteTracker final : v2m::EventSink {
    double rate = 48000.0;
    long long blockStart = 0;
    struct Open { double onset; int velocity; };
    std::map<std::pair<int, int>, Open> open;
    std::ostringstream rows;
    int count = 0;
    void add(const v2m::MidiEvent& e) override {
        const double t = (double) (blockStart + e.sampleOffset) / rate;
        const auto k = std::make_pair(e.channel, e.note);
        if (e.type == v2m::MidiEvent::NoteOn) {
            if (open.count(k)) close(k, t);
            open[k] = { t, e.velocity };
        } else if (e.type == v2m::MidiEvent::NoteOff) {
            if (open.count(k)) close(k, t);
        }
    }
    void close(const std::pair<int, int>& k, double t) {
        const Open o = open[k];
        open.erase(k);
        char buf[128];
        std::snprintf(buf, sizeof buf, "%.6f,%.6f,%d,%d,%d\n", o.onset, t, k.second, o.velocity, k.first);
        rows << buf;
        ++count;
    }
};

struct HopWriter final : v2m::HopObserver {
    double rate = 48000.0;
    long long blockStart = 0;
    std::ostringstream rows;
    void onHop(const v2m::HopInfo& h) override {
        char buf[200];
        std::snprintf(buf, sizeof buf, "%.6f,%.2f,%.3f,%.1f,%d,%d,%d,%.3f,%d\n",
                      (double) (blockStart + h.sampleOffset) / rate, h.frequency, h.confidence, h.levelDb,
                      (int) h.gateOpen, (int) h.onset, (int) h.voiced, h.sung, h.held);
        rows << buf;
    }
};

std::string readFile(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: v2m_offline input.wav [--params file] [--set name=value] [--block N]"
                     " [--notes out.csv] [--hops out.csv] [--print-params]\n";
        return 2;
    }
    std::string input = argv[1], notesPath, hopsPath;
    int block = 128;
    bool printParams = false;
    v2m::EngineParams params;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--params") v2m::paramsFromText(params, readFile(next()));
        else if (a == "--set") {
            const std::string kv = next();
            const auto eq = kv.find('=');
            if (eq == std::string::npos || !v2m::setParam(params, kv.substr(0, eq), kv.substr(eq + 1))) {
                std::cerr << "unknown parameter: " << kv << "\n";
                return 2;
            }
        }
        else if (a == "--block") block = std::max(1, std::atoi(next().c_str()));
        else if (a == "--notes") notesPath = next();
        else if (a == "--hops") hopsPath = next();
        else if (a == "--print-params") printParams = true;
        else { std::cerr << "unknown option: " << a << "\n"; return 2; }
    }

    std::vector<float> audio;
    double rate = 0.0;
    if (!readWav(input, audio, rate)) { std::cerr << "cannot read WAV: " << input << "\n"; return 1; }
    if (printParams) std::cout << v2m::paramsToText(params);

    v2m::VoiceEngine engine;
    engine.setParams(params);
    engine.prepare(rate);
    NoteTracker notes; notes.rate = rate;
    HopWriter hops; hops.rate = rate;
    if (!hopsPath.empty()) engine.setObserver(&hops);

    const auto t0 = std::chrono::steady_clock::now();
    for (size_t start = 0; start < audio.size(); start += (size_t) block) {
        const int n = (int) std::min<size_t>((size_t) block, audio.size() - start);
        notes.blockStart = hops.blockStart = (long long) start;
        engine.process(audio.data() + start, n, notes);
    }
    notes.blockStart = (long long) audio.size();
    engine.allNotesOff(0, notes);
    const double cpu = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    auto write = [](const std::string& path, const std::string& header, const std::string& body) {
        if (path.empty()) return;
        if (path == "-") { std::cout << header << body; return; }
        std::ofstream f(path);
        f << header << body;
    };
    write(notesPath, "onset_s,offset_s,note,velocity,channel\n", notes.rows.str());
    write(hopsPath, "time_s,freq_hz,confidence,level_db,gate,onset,voiced,sung,held\n", hops.rows.str());
    const double seconds = (double) audio.size() / rate;
    std::cerr << input << ": drift " << engine.driftCents() << " ct, " << notes.count << " notes, " << seconds << " s audio, CPU "
              << (seconds > 0 ? 100.0 * cpu / seconds : 0.0) << " % of real time\n";
    return 0;
}
