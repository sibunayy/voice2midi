#pragma once
// Parameter IDs and layout. IDs are saved in Ableton sets: do not rename them.
#include <juce_audio_processors/juce_audio_processors.h>

namespace ParamID {
    // Input
    inline constexpr auto inputGain   = "inputGain";
    inline constexpr auto sensitivity = "sensitivity";
    inline constexpr auto advanced    = "advanced";
    inline constexpr auto gate        = "gate";
    inline constexpr auto confidence  = "confidence";
    inline constexpr auto lowest      = "lowestHz";
    inline constexpr auto highest     = "highestHz";
    // Scale and note decision
    inline constexpr auto key         = "key";
    inline constexpr auto scale       = "scale";
    inline constexpr auto snap        = "snapStrength";
    inline constexpr auto hysteresis  = "hysteresis";
    inline constexpr auto stability   = "stability";
    inline constexpr auto changeTime  = "changeMs";
    inline constexpr auto minNote     = "minNoteMs";
    inline constexpr auto release     = "releaseMs";
    inline constexpr auto retrigger   = "retrigger";
    inline constexpr auto settle      = "attackSettleMs";
    // Drift and pitch bend
    inline constexpr auto driftOn     = "driftComp";
    inline constexpr auto driftSpeed  = "driftSeconds";
    inline constexpr auto bendOn      = "bendOn";
    inline constexpr auto bendRange   = "bendRange";
    inline constexpr auto bendAmount  = "bendAmount";
    inline constexpr auto bendSmooth  = "bendSmoothMs";
    // Output
    inline constexpr auto channel     = "channel";
    inline constexpr auto octave      = "octave";
    inline constexpr auto transpose   = "transpose";
    inline constexpr auto velMode     = "velocityMode";
    inline constexpr auto velocity    = "velocity";
    inline constexpr auto chord       = "chord";
    inline constexpr auto inversion   = "inversion";
    inline constexpr auto openVoicing = "openVoicing";
    inline constexpr auto legato      = "legato";
    inline constexpr auto passAudio   = "passAudio";
    inline constexpr auto reportLatency = "reportLatency";

    inline juce::String custom(int pc) { return "custom" + juce::String(pc); }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
