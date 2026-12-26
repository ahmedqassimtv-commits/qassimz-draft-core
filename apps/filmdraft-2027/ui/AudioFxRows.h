#pragma once
// FilmDraft Pro 2027 - how Effect Controls lays out a sound effect. The engine says which parameters an effect has,
// their limits and units; it keeps them sorted by key, which is no order to read them in. This says the order, which
// ones are switches or a choice of words, and which run on a logarithmic slider. A parameter not named here is still
// shown, after the others: nothing the engine has is hidden.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fd::audiofx {

enum class Kind { Value, Switch, Choice, Heading, Graph };

struct Row {
    Kind kind = Kind::Value;
    std::string key;                   // the engine's parameter; a heading's text
    std::vector<std::string> choices;  // Choice: the words for 0, 1, 2...
};

struct Limits {
    double lo = 0, hi = 1;
    std::string unit;
};

// A parameter from 0 to 1 with no unit is a switch: the engine has no other kind that looks so.
inline bool isSwitch(const Limits& l) { return l.lo == 0 && l.hi == 1 && l.unit.empty(); }

// Frequencies and long times are heard by ratio, not by difference.
inline bool logarithmic(const Limits& l) { return l.lo > 0 && l.hi / l.lo >= 100 && (l.unit == "Hz" || l.unit == "ms"); }

inline double toSlider(double v, const Limits& l) {
    if (l.hi <= l.lo) return 0;
    const double t = logarithmic(l) ? std::log(std::max(v, l.lo) / l.lo) / std::log(l.hi / l.lo) : (v - l.lo) / (l.hi - l.lo);
    return std::clamp(t, 0.0, 1.0);
}
inline double fromSlider(double t, const Limits& l) {
    t = std::clamp(t, 0.0, 1.0);
    return logarithmic(l) ? l.lo * std::pow(l.hi / l.lo, t) : l.lo + t * (l.hi - l.lo);
}

// Written as it is said: "200 ms", "-1.0 dB", "2.0:1", "1.41".
inline std::string shown(double v, const Limits& l) {
    const bool whole = l.unit == "Hz" || l.unit == "%" || (l.unit == "ms" && std::fabs(v) >= 10);
    char out[48];
    if (std::fabs(v) < (whole ? 0.5 : 0.05) && !l.unit.empty()) v = 0;  // never "-0.0 dB"
    std::snprintf(out, sizeof out, l.unit.empty() ? "%.2f" : whole ? "%.0f" : "%.1f", v);
    std::string s = out;
    if (l.unit.empty()) return s;
    return l.unit.front() == ':' ? s + l.unit : s + " " + l.unit;
}

inline std::vector<Row> layout(std::string_view type) {
    const auto values = [](std::initializer_list<const char*> keys) {
        std::vector<Row> rows;
        for (const char* k : keys) rows.push_back({Kind::Value, k, {}});
        return rows;
    };
    const auto lead = [](std::vector<Row> first, const std::vector<Row>& rest) {
        first.insert(first.end(), rest.begin(), rest.end());
        return first;
    };
    if (type == "afx.analog_delay")
        return lead({{Kind::Choice, "mode", {"Tape", "Tape/Tube", "Analog"}}}, values({"dry", "wet", "delay", "feedback", "trash", "spread"}));
    if (type == "afx.hard_limiter") return values({"truePeak", "ceiling", "inputBoost", "lookahead", "release", "link"});
    if (type == "afx.dynamics_processing") return lead({{Kind::Graph, "curve", {}}}, values({"spline", "makeup", "attack", "release"}));
    if (type == "afx.dynamics")
        return values({"gate_enabled", "gate_threshold", "comp_enabled", "comp_threshold", "comp_ratio", "comp_attack", "comp_release",
                       "comp_auto", "comp_makeup", "lim_enabled", "lim_threshold", "lim_soft_clip"});
    if (type == "afx.multiband_compressor") {
        std::vector<Row> rows{{Kind::Graph, "bands", {}}};
        for (const char* k : {"x_low", "x_mid", "x_high"}) rows.push_back({Kind::Value, k, {}});
        for (const char* b : {"1", "2", "3", "4"}) {
            rows.push_back({Kind::Heading, std::string("Band ") + b, {}});
            for (const char* k : {"_solo", "_bypass", "_thresh", "_gain", "_ratio", "_attack", "_release"})
                rows.push_back({Kind::Value, std::string("b") + b + k, {}});
        }
        rows.push_back({Kind::Heading, "Output", {}});
        for (const char* k : {"output_gain", "limiter", "brickwall", "lim_thresh", "lim_attack", "lim_release", "lim_margin"}) rows.push_back({Kind::Value, k, {}});
        return rows;
    }
    if (type.substr(0, 14) == "afx.graphic_eq") return {{Kind::Graph, "faders", {}}, {Kind::Value, "master", {}}};
    if (type == "afx.convolution_reverb")
        return lead({{Kind::Choice, "impulse", {"Room", "Hall", "Cathedral", "Plate", "Chamber", "Spring", "Small Speaker", "Tunnel"}}},
                    values({"mix", "size", "dampLow", "dampHigh", "predelay", "width", "output"}));
    if (type == "afx.surround_reverb")
        return {{Kind::Heading, "Input", {}}, {Kind::Value, "inCenter", {}}, {Kind::Value, "inLfe", {}},
                {Kind::Heading, "Reverb Settings", {}}, {Kind::Choice, "impulse", {"Room", "Hall", "Cathedral", "Plate", "Chamber", "Spring", "Small Speaker", "Tunnel"}},
                {Kind::Value, "size", {}}, {Kind::Value, "dampLow", {}}, {Kind::Value, "dampHigh", {}}, {Kind::Value, "predelay", {}},
                {Kind::Heading, "Output", {}}, {Kind::Value, "frontWidth", {}}, {Kind::Value, "rearWidth", {}}, {Kind::Value, "centerWet", {}},
                {Kind::Value, "leftRight", {}}, {Kind::Value, "frontBack", {}}, {Kind::Value, "mix", {}}, {Kind::Value, "output", {}}};
    if (type == "afx.guitar_suite")
        return {{Kind::Heading, "Compressor", {}}, {Kind::Value, "comp_on", {}}, {Kind::Value, "comp", {}},
                {Kind::Heading, "Filter", {}}, {Kind::Value, "filter_on", {}}, {Kind::Choice, "filter", {"Low Pass", "High Pass", "Band Pass"}}, {Kind::Value, "filterFreq", {}}, {Kind::Value, "resonance", {}},
                {Kind::Heading, "Distortion", {}}, {Kind::Value, "dist_on", {}}, {Kind::Choice, "dist", {"Overdrive", "Fuzz", "Crunch", "Metal"}}, {Kind::Value, "drive", {}},
                {Kind::Heading, "Amplifier", {}}, {Kind::Value, "amp_on", {}}, {Kind::Choice, "amp", {"Small Combo", "British Stack", "American Stack", "Bass Cabinet", "Pocket Radio"}},
                {Kind::Heading, "Output", {}}, {Kind::Value, "mix", {}}, {Kind::Value, "output", {}}};
    if (type == "afx.scientific_filter")
        return lead({{Kind::Choice, "family", {"Bessel", "Butterworth", "Chebyshev", "Chebyshev 2"}}, {Kind::Choice, "mode", {"Low Pass", "High Pass", "Band Pass", "Band Stop"}}},
                    values({"cutoff", "highCutoff", "order", "ripple", "attenuation", "output"}));
    if (type == "afx.compressor") return values({"threshold", "ratio", "attack", "release", "knee", "makeup"});
    if (type == "afx.tube_compressor") return values({"threshold", "ratio", "attack", "release", "drive", "output"});
    if (type == "afx.vocal_enhancer") return {{Kind::Choice, "mode", {"Male", "Female", "Music"}}, {Kind::Value, "amount", {}}};
    if (type == "afx.denoise") return {{Kind::Value, "amount", {}}, {Kind::Choice, "focus", {"All", "Low", "Low and High", "Mid", "High"}}, {Kind::Value, "gain", {}}, {Kind::Value, "noise_only", {}}};
    if (type == "afx.dereverb") return {{Kind::Value, "amount", {}}, {Kind::Choice, "focus", {"All", "Low", "Low and High", "Mid", "High"}}, {Kind::Value, "gain", {}}, {Kind::Value, "auto_gain", {}}};
    if (type == "afx.click_remover") return values({"threshold", "complexity"});
    if (type == "afx.delay") return values({"time", "feedback", "mix"});
    return {};
}

// The engine parameters a graph already shows and moves, so they are not listed under it a second time.
inline bool drawnInGraph(std::string_view type, std::string_view key) {
    if (type == "afx.dynamics_processing") return key == "points" || (key.size() > 2 && key[0] == 'p' && key[2] == '_');
    return type.substr(0, 14) == "afx.graphic_eq" && key.substr(0, 4) == "band";
}

// The rows of one effect, given the parameters the engine says it has (key and limits, in any order).
inline std::vector<Row> rows(std::string_view type, const std::vector<std::pair<std::string, Limits>>& has) {
    const auto find = [&has](const std::string& key) { return std::find_if(has.begin(), has.end(), [&key](const auto& p) { return p.first == key; }); };
    std::vector<Row> out;
    std::vector<std::string> placed;
    for (Row& r : layout(type)) {
        if (r.kind == Kind::Value || r.kind == Kind::Choice) {
            const auto p = find(r.key);
            if (p == has.end()) continue;
            placed.push_back(r.key);
            if (r.kind == Kind::Value && isSwitch(p->second)) r.kind = Kind::Switch;
        }
        out.push_back(std::move(r));
    }
    for (const auto& [key, limits] : has)
        if (std::find(placed.begin(), placed.end(), key) == placed.end() && !drawnInGraph(type, key))
            out.push_back({isSwitch(limits) ? Kind::Switch : Kind::Value, key, {}});
    return out;
}

}  // namespace fd::audiofx
