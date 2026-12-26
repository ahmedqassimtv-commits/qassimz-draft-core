#pragma once
// FilmDraft Pro 2027 - presets of the sound effects, our own settings under our own names. A preset names only what it
// changes: the rest goes back to what the effect came with.
#include <string_view>
#include <utility>
#include <vector>

namespace fd {

struct SoundPreset {
    const char* effect;
    const char* name;
    std::vector<std::pair<const char*, double>> set;
};

inline const std::vector<SoundPreset>& soundPresets() {
    static const std::vector<SoundPreset> all{
        {"afx.analog_delay", "Slapback", {{"mode", 0}, {"delay", 90}, {"feedback", 5}, {"wet", 40}, {"spread", 60}}},
        {"afx.analog_delay", "Canyon", {{"mode", 2}, {"delay", 620}, {"feedback", 55}, {"wet", 35}, {"trash", 10}, {"spread", 160}}},
        {"afx.analog_delay", "Worn Tape", {{"mode", 0}, {"delay", 340}, {"feedback", 45}, {"trash", 70}, {"wet", 45}}},
        {"afx.analog_delay", "Old Radio Room", {{"mode", 1}, {"delay", 55}, {"feedback", 30}, {"trash", 80}, {"dry", 60}, {"wet", 50}, {"spread", 0}}},
        {"afx.analog_delay", "Rising Feedback", {{"mode", 1}, {"delay", 260}, {"feedback", 104}, {"wet", 30}, {"trash", 40}}},
        {"afx.hard_limiter", "Online Video", {{"ceiling", -1}, {"truePeak", 1}, {"inputBoost", 3}, {"lookahead", 7}, {"release", 100}}},
        {"afx.hard_limiter", "Broadcast", {{"ceiling", -2}, {"truePeak", 1}, {"lookahead", 7}, {"release", 150}}},
        {"afx.hard_limiter", "Loud", {{"ceiling", -0.3}, {"inputBoost", 8}, {"lookahead", 5}, {"release", 60}}},
        {"afx.multiband_compressor", "Clear Speech", {{"x_low", 160}, {"x_mid", 1200}, {"x_high", 6000}, {"b1_thresh", -28}, {"b1_ratio", 4}, {"b2_ratio", 2.5}, {"b3_gain", 2.5}, {"b3_ratio", 2}, {"b4_thresh", -30}, {"b4_ratio", 3}}},
        {"afx.multiband_compressor", "Even Music", {{"b1_thresh", -20}, {"b2_thresh", -18}, {"b3_thresh", -20}, {"b4_thresh", -22}, {"b1_ratio", 2}, {"b2_ratio", 1.8}, {"b3_ratio", 1.8}, {"b4_ratio", 2}, {"output_gain", 2}}},
        {"afx.multiband_compressor", "Tight Low End", {{"x_low", 180}, {"b1_thresh", -34}, {"b1_ratio", 6}, {"b1_gain", 3}, {"b1_attack", 5}, {"b1_release", 90}}},
        {"afx.dynamics_processing", "Gentle 2:1 above -20 dB", {{"p1_in", -100}, {"p1_out", -100}, {"p2_in", -60}, {"p2_out", -60}, {"p3_in", -20}, {"p3_out", -20}, {"p4_in", 0}, {"p4_out", -10}, {"makeup", 5}}},
        {"afx.dynamics_processing", "Voice, Even and Quiet Between", {{"p1_in", -100}, {"p1_out", -100}, {"p2_in", -55}, {"p2_out", -80}, {"p3_in", -40}, {"p3_out", -36}, {"p4_in", 0}, {"p4_out", -14}, {"makeup", 6}, {"spline", 1}}},
        {"afx.dynamics_processing", "Hard Stop at -12 dB", {{"p3_in", -12}, {"p3_out", -12}, {"p4_in", 0}, {"p4_out", -12}, {"attack", 1}}},
        {"afx.studio_reverb", "Small Room", {{"roomSize", 25}, {"damping", 60}, {"predelay", 4}, {"mix", 18}}},
        {"afx.studio_reverb", "Hall", {{"roomSize", 88}, {"damping", 35}, {"predelay", 28}, {"mix", 30}}},
        {"afx.surround_reverb", "Small Room", {{"impulse", 0}, {"mix", 20}, {"centerWet", 20}}},
        {"afx.surround_reverb", "Concert Hall", {{"impulse", 1}, {"size", 120}, {"predelay", 20}, {"mix", 35}}},
        {"afx.surround_reverb", "Behind the Listener", {{"impulse", 1}, {"frontBack", -70}, {"centerWet", 0}, {"mix", 40}}},
        {"afx.loudness_meter", "EBU R128", {{"target", -23}, {"peak", -1}}},
        {"afx.loudness_meter", "ATSC A/85", {{"target", -24}, {"peak", -2}}},
        {"afx.loudness_meter", "Podcast", {{"target", -16}, {"peak", -1}}},
        {"afx.loudness_meter", "Online Video", {{"target", -14}, {"peak", -1}}},
        {"afx.delay", "Eighth at 120", {{"time", 250}, {"feedback", 35}, {"mix", 30}}},
        {"afx.delay", "Single Echo", {{"time", 420}, {"feedback", 0}, {"mix", 35}}},
    };
    return all;
}

}  // namespace fd
