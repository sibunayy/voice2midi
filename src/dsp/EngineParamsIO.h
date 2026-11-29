#pragma once
// Text form of EngineParams: one "name=value" line per field.
// The plugin writes it next to a debug take. The offline runner reads it back,
// so a take replays with the same settings. Unknown names are ignored.
#include "VoiceEngine.h"
#include <cstdlib>
#include <sstream>
#include <string>

namespace v2m {

// X(name, kind): kind is F (float), I (int), B (bool), S (ScaleType), C (ChordMode), M (uint16 mask)
#define V2M_PARAM_FIELDS(X) \
    X(inputGainDb, F) X(sensitivity, F) X(advanced, B) X(gateDb, F) X(confidence, F) \
    X(lowestHz, F) X(highestHz, F) X(key, I) X(scale, S) X(customMask, M) \
    X(snapStrength, F) X(hysteresisCents, F) X(stableHops, I) X(changeMs, F) X(glideSpeed, F) X(moveSt, F) X(moveWindowMs, F) X(farSt, F) X(minNoteMs, F) \
    X(releaseMs, F) X(retrigger, B) X(attackSettleMs, F) X(settleCents, F) X(slideRate, F) \
    X(onsetDb, F) X(tuningCents, F) X(driftCompensation, B) X(driftSeconds, F) X(driftMaxSpeed, F) X(bendEnabled, B) X(bendRange, F) \
    X(bendAmount, F) X(bendSmoothMs, F) X(channel, I) X(octave, I) X(transpose, I) \
    X(dynamicVelocity, B) X(fixedVelocity, I) X(chord, C) X(inversion, I) X(openVoicing, B) X(legato, B)

namespace detail {
inline std::string fmt(float v) { std::ostringstream s; s << v; return s.str(); }
inline std::string fmt(int v) { return std::to_string(v); }
inline std::string fmt(bool v) { return v ? "1" : "0"; }
inline std::string fmt(uint16_t v) { return std::to_string((int) v); }
inline std::string fmt(ScaleType v) { return std::to_string((int) v); }
inline std::string fmt(ChordMode v) { return std::to_string((int) v); }
inline void parse(const std::string& s, float& v) { v = std::strtof(s.c_str(), nullptr); }
inline void parse(const std::string& s, int& v) { v = (int) std::strtol(s.c_str(), nullptr, 10); }
inline void parse(const std::string& s, bool& v) { v = s == "1" || s == "true"; }
inline void parse(const std::string& s, uint16_t& v) { v = (uint16_t) std::strtol(s.c_str(), nullptr, 0); }
inline void parse(const std::string& s, ScaleType& v) { v = (ScaleType) std::strtol(s.c_str(), nullptr, 10); }
inline void parse(const std::string& s, ChordMode& v) { v = (ChordMode) std::strtol(s.c_str(), nullptr, 10); }
} // namespace detail

inline std::string paramsToText(const EngineParams& p) {
    std::string out;
#define V2M_WRITE(name, kind) out += #name "=" + detail::fmt(p.name) + "\n";
    V2M_PARAM_FIELDS(V2M_WRITE)
#undef V2M_WRITE
    return out;
}

// Sets one field by name. Returns false if the name is unknown.
inline bool setParam(EngineParams& p, const std::string& name, const std::string& value) {
#define V2M_READ(field, kind) if (name == #field) { detail::parse(value, p.field); return true; }
    V2M_PARAM_FIELDS(V2M_READ)
#undef V2M_READ
    return false;
}

// Reads "name=value" lines. Lines that start with '#' are comments.
inline void paramsFromText(EngineParams& p, const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        setParam(p, line.substr(0, eq), line.substr(eq + 1));
    }
}

} // namespace v2m
