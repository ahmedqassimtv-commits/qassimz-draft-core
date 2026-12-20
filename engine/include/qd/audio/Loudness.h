#pragma once
// Draft Core engine (EffectDraft Space) - loudness metering per ITU-R BS.1770-4 / EBU R128.
//
//   Momentary      400 ms window                                   LUFS
//   Short-term     3 s window                                      LUFS
//   Integrated     whole programme, gated (-70 LUFS abs, -10 LU rel)  LUFS
//   Loudness range EBU Tech 3342 (short-term, -70 abs / -20 rel gate, 10th..95th percentile)  LU
//   True peak      4x oversampled (BS.1770 Annex 2)                 dBTP
//
// Streaming: feed audio in any chunk sizes with add(); the numbers do not depend on the chunking.
// Channel order for 5.1: L R C LFE Ls Rs (LFE is not measured, surrounds weighted +1.5 dB).
#include <deque>
#include <vector>

#include "qd/audio/AudioBuffer.h"

namespace qd::audio {

class LoudnessMeter {
public:
    LoudnessMeter(int sampleRate, int channels);
    void reset();
    void add(const AudioBuffer& buf);

    double momentary() const;      // LUFS, -inf before 400 ms of audio
    double shortTerm() const;      // LUFS, -inf before 3 s of audio
    double integrated() const;     // LUFS, -inf if everything is gated out
    double loudnessRange() const;  // LU
    double truePeakDb() const;     // dBTP over everything so far
    double samplePeakDb() const;   // dBFS over everything so far
    double maxMomentary() const { return m_maxMomentary; }
    double maxShortTerm() const { return m_maxShortTerm; }
    double seconds() const { return double(m_samples) / m_rate; }

private:
    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;
        double run(double x) {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    void closeSubBlock();
    double truePeakOf(int ch, float x);

    int m_rate, m_channels;
    std::vector<Biquad> m_shelf, m_highpass; // per channel (K-weighting, two stages)
    std::vector<double> m_weight;            // per channel
    int m_subLen;                            // samples per 100 ms
    int m_subFill = 0;
    double m_subSum = 0;                     // weighted K-filtered energy of the current 100 ms
    std::deque<double> m_subs;               // last 30 sub-blocks (mean square)
    std::vector<double> m_blocks400;         // every 400 ms block (75 % overlap), mean square
    std::vector<double> m_blocks3s;          // every 3 s window (hop 100 ms), mean square
    long long m_samples = 0;
    double m_maxMomentary = -1e300, m_maxShortTerm = -1e300;
    // True peak: polyphase 4x interpolation history per channel.
    std::vector<std::vector<float>> m_tpHist;
    std::vector<int> m_tpPos;
    double m_truePeak = 0, m_samplePeak = 0;
};

// LUFS of a mean-square energy (BS.1770: -0.691 + 10 log10).
double lufsOf(double meanSquare);

} // namespace qd::audio
