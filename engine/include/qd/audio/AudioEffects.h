#pragma once
// Draft Core engine (EffectDraft Suite) - audio effects (clip, track and master).
// Processing is block based, 32-bit float. Effects keep internal state (filters, delay
// lines, envelopes) across consecutive blocks and reset automatically after a seek.
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "qd/anim/Keyframes.h"
#include "qd/audio/AudioBuffer.h"
#include "qd/core/Id.h"

namespace qd {

struct AudioParam {
    std::string label;
    std::string unit; // "dB", "Hz", "ms", "%", ""
    float minValue = 0, maxValue = 1;
    AnimatedProperty<float> value;
    int order = 0; // its place among the effect's settings, as they were declared (from 1)
};

// What a loudness meter in a chain has measured up to a moment (EBU R128): LUFS, LU and dBTP; minus infinity where there
// was not enough sound yet.
struct LoudnessReading {
    double momentary, shortTerm, integrated, range, truePeak, maxMomentary, maxShortTerm, seconds;
};

class AudioEffect {
public:
    explicit AudioEffect(std::string type) : m_type(std::move(type)) {}
    virtual ~AudioEffect() = default;

    ObjectId id() const { return m_id; }
    void setId(ObjectId id) { m_id = id; }
    const std::string& type() const { return m_type; }
    bool enabled() const { return m_enabled; }
    void setEnabled(bool e) { m_enabled = e; }

    // Process `buf` in place. `startSample` is the absolute position (in samples at `sampleRate`)
    // of the first sample; `localTime` is used to evaluate keyframed parameters.
    void run(AudioBuffer& buf, int sampleRate, int64_t startSample, Time localTime);
    // Tail length in seconds (reverb/delay ring-out) - used by the mixer to extend clips.
    virtual double tailSeconds() const { return 0.0; }

    // A meter only: what it read at `seconds` of what it runs on (a clip's own time, or the sequence's), else the last it
    // told; and starting over.
    virtual std::optional<LoudnessReading> loudnessAt(double) const { return std::nullopt; }
    virtual void startOver() {}

    AudioParam& param(const std::string& key) { return m_params[key]; }
    const std::map<std::string, AudioParam>& params() const { return m_params; }
    float get(const std::string& key) const;
    float most(const std::string& key) const;  // the largest value the setting takes, keyframes included
    void set(const std::string& key, float v) { m_params[key].value.set(v); }

    Json toJson() const;
    void fromJson(const Json& j);

protected:
    virtual void reset(int sampleRate, int channels) = 0;
    virtual void process(AudioBuffer& buf, int sampleRate) = 0;
    AudioParam& add(const std::string& key, std::string label, float def, float mn, float mx, std::string unit = "");

    int64_t startSample() const { return m_start; }  // of the block being processed

private:
    int64_t m_start = 0;
    ObjectId m_id = generateId();
    std::string m_type;
    bool m_enabled = true;
    std::map<std::string, AudioParam> m_params;
    std::map<std::string, float> m_now; // params evaluated for the current block
    int64_t m_expectedNext = -1;
    int m_sr = 0, m_ch = 0;
    friend class AudioEffectAccess;
};

using AudioEffectPtr = std::shared_ptr<AudioEffect>;

class AudioEffectRegistry {
public:
    struct Entry {
        std::string type, displayName, category, adobeMatch;
        std::function<AudioEffectPtr()> factory;
    };
    static AudioEffectRegistry& instance();
    AudioEffectPtr create(const std::string& type) const;
    const std::vector<Entry>& entries() const { return m_entries; }
    void add(Entry e) { m_entries.push_back(std::move(e)); }

private:
    AudioEffectRegistry();
    std::vector<Entry> m_entries;
};

AudioEffectPtr audioEffectFromJson(const Json& j);
// How long the chain goes on sounding once nothing goes into it, in seconds.
double chainTailSeconds(const std::vector<AudioEffectPtr>& chain);
// Apply a chain in order.
void runAudioChain(const std::vector<AudioEffectPtr>& chain, AudioBuffer& buf, int sampleRate, int64_t startSample, Time localTime);
// Compute outgoing/incoming gain curves for audio crossfade transitions (atrans.constant_gain, constant_power, exponential_fade).
void audioTransitionGains(const std::string& type, float t, float& outGain, float& inGain);

} // namespace qd
