#pragma once

#include "Params.h"
#include "Biquad.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace subadder
{

// ============================================================================
// SUB 2：带限、音频驱动的次谐波重合成器
//
// 1) 频段提取：分析与带宽由界面两条竖杠给（bandLo / bandHi），OCT 决定分频倍数，
//    shiftCents 把输出整体前后移。
// 2) 重合成：带内每个真实谱峰各自以 峰 ÷ 2^OCT 连续发声，幅度按该峰占比分配。
// 3) 连续：峰按原始频率匹配振荡器（两轮：60 音分 / 350 音分），匹配上沿用相位。
// 4) 起音：128 ms 分析窗只用来定频率；电平走 bandEnv（3 / 60 ms）乘 calibK，
//    所以起音跟输入同步，不被窗拖慢。
//
// 分析：8 kHz、1024 点窗（7.8 Hz/bin）、每 16 ms 更新。
// ============================================================================
class SpectralSub
{
public:
    static constexpr int WindowSize = 1024;
    static constexpr int Hop = 128;
    static constexpr int MaxOsc = 16;
    static constexpr int MaxBins = 130;
    static constexpr int MaxPeaks = MaxBins;

    void prepare (double hostFs)
    {
        fs = hostFs;
        decim = std::max (1, (int) std::lround (fs / 8000.0));
        analysisFs = fs / (double) decim;
        binHz = analysisFs / (double) WindowSize;
        lastBin = std::min (MaxBins - 1, (int) (1000.0 / binHz));

        ring.assign ((size_t) WindowSize, 0.0f);
        frame.assign ((size_t) WindowSize, 0.0f);
        mags.assign ((size_t) MaxBins, 0.0f);
        window.assign ((size_t) WindowSize, 0.0f);

        double winSum = 0.0;

        for (int i = 0; i < WindowSize; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * 3.14159265358979323846 * i / (WindowSize - 1));
            window[(size_t) i] = (float) w;
            winSum += w;
        }

        dftScale = (float) (2.0 / std::max (winSum, 1.0));

        cosTab.assign ((size_t) MaxBins * WindowSize, 0.0f);
        sinTab.assign ((size_t) MaxBins * WindowSize, 0.0f);

        for (int b = 1; b < MaxBins; ++b)
        {
            const double w = 2.0 * 3.14159265358979323846 * (double) b * binHz / analysisFs;

            for (int i = 0; i < WindowSize; ++i)
            {
                cosTab[(size_t) (b * WindowSize + i)] = (float) std::cos (w * i);
                sinTab[(size_t) (b * WindowSize + i)] = (float) std::sin (w * i);
            }
        }

        envAtkC = onePoleCoeff (fs, 3.0);
        envRelC = onePoleCoeff (fs, 60.0);
        slowC   = onePoleCoeff (fs, 128.0);

        reset();
    }

    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        pos = 0;
        hopCount = 0;
        decimCount = 0;
        totalAmp = 0.0f;
        bandEnv = 0.0f;
        envSlow = 0.0f;
        calibK = 1.0f;

        hp.reset(); lp.reset();
        for (int b = 0; b < 3; ++b) eq[b].reset();

        for (auto& o : osc)
            o = {};

        updateBand (p);
    }

    void setParams (const VoiceParams& np)
    {
        const bool bandChanged = np.bandLoHz != p.bandLoHz || np.bandHiHz != p.bandHiHz
                                 || np.subOct != p.subOct;

        p = np;
        levelLin = (p.levelDb <= -60.0f) ? 0.0f : dbToGain (p.levelDb);
        rangeLin = std::pow (2.0f, (float) std::clamp (p.subOct, 0, 2));
        shiftMul = std::pow (2.0f, std::clamp (p.shiftCents, -1200.0f, 1200.0f) / 1200.0f);

        ampAtkC = onePoleCoeff (fs, std::clamp (p.attackMs, 1.0f, 60.0f));
        ampRelC = onePoleCoeff (fs, std::clamp (p.decayMs, 20.0f, 800.0f));
        smoothC = onePoleCoeff (fs, std::clamp (p.smoothMs, 5.0f, 200.0f));

        if (bandChanged || ! bandValid)
            updateBand (p);

        for (int b = 0; b < 3; ++b)
            eq[b].copyCoefficients (makeEqBand (p.eq[b].mode, fs, (double) p.eq[b].freqHz, (double) p.eq[b].gainDb, (double) p.eq[b].q));
    }

    void setBlockLimit (int n) { maxBlock = n; }

    void process (const float* mono, float* accL, float* accR, int numSamples)
    {
        // 关闭/电平到底时不提前 return：分析继续跑、振荡器幅度落回 0。
        // 冻结状态会让重新打开时先把关闭前的旧音吐出来，还会用过期频率起振。
        const bool active = p.enabled && levelLin > 0.0f;

        const int n = std::min (numSamples, maxBlock);

        for (int i = 0; i < n; ++i)
        {
            const float x = lp.process (hp.process (mono[i]));

            const float ax = std::abs (x);
            bandEnv += ((ax > bandEnv) ? envAtkC : envRelC) * (ax - bandEnv);
            envSlow += slowC * (bandEnv - envSlow);

            if (++decimCount >= decim)
            {
                decimCount = 0;
                ring[(size_t) pos] = x;
                pos = (pos + 1) % WindowSize;

                if (++hopCount >= Hop)
                {
                    hopCount = 0;
                    analyse();
                }
            }

            float sum = 0.0f;

            for (auto& o : osc)
            {
                if (o.share <= 1.0e-6f && o.amp <= 1.0e-7f)
                    continue;

                const float tgt = active ? (o.share * bandEnv * calibK) : 0.0f;
                o.targetAmp = tgt;

                o.freq += smoothC * (o.targetFreq - o.freq);
                o.amp += ((tgt > o.amp) ? ampAtkC : ampRelC) * (tgt - o.amp);
                o.phase += (double) o.freq / fs;

                if (o.phase >= 1.0)
                    o.phase -= 1.0;

                sum += (float) std::sin (2.0 * 3.14159265358979323846 * o.phase) * o.amp;
            }

            for (int b = 0; b < 3; ++b)
                sum = eq[b].process (sum);

            sum *= active ? levelLin : 0.0f;

            accL[i] += sum;
            accR[i] += sum;
        }

        float t = 0.0f;

        for (auto& o : osc)
            t += o.amp;

        totalAmp = t;
    }

    // ---- 显示用 ----
    float getDisplayFreq() const
    {
        float bestAmp = -1.0f, f = p.freqHz;

        for (auto& o : osc)
            if (o.targetAmp > bestAmp) { bestAmp = o.targetAmp; f = o.targetFreq; }

        return f > 0.0f ? f : p.freqHz;
    }

    float getDisplayLevel() const { return totalAmp * levelLin; }

    int getNoteMidi() const
    {
        const float f = getDisplayFreq();
        return f > 0.0f ? (int) std::lround (hzToMidi ((double) f)) : -1;
    }

    // ---- 调试 / 判据用 ----
    int getActiveCount() const
    {
        int c = 0;

        for (auto& o : osc)
            if (o.targetAmp > 1.0e-6f || o.amp > 1.0e-6f)
                ++c;

        return c;
    }

    float getMaxAmp() const
    {
        float m = 0.0f;

        for (auto& o : osc)
            m = std::max (m, o.amp);

        return m;
    }

    float getOscFreq (int i) const { return (i >= 0 && i < MaxOsc) ? osc[i].freq : 0.0f; }
    float getOscAmp (int i) const { return (i >= 0 && i < MaxOsc) ? osc[i].amp : 0.0f; }
    int   getAnalysisCount() const { return analysisCount; }
    float getBandLo() const { return bandLo; }
    float getBandHi() const { return bandHi; }

    // 对齐延迟：峰两跳就定得住，取 2 个 hop（32 ms），不再取半个窗
    float getAnalysisDelaySeconds() const { return (float) (2.0 * Hop / analysisFs); }

private:
    struct Osc
    {
        double phase = 0.0;
        float srcFreq = 0.0f;
        float freq = 0.0f, targetFreq = 0.0f;
        float amp = 0.0f, targetAmp = 0.0f;
        float peakMag = 0.0f;
        float share = 0.0f;
    };

    void updateBand (const VoiceParams& np)
    {
        bandLo = (float) std::clamp ((double) np.bandLoHz, 20.0, fs * 0.40);
        bandHi = (float) std::clamp ((double) np.bandHiHz, (double) bandLo * 1.2, fs * 0.42);

        hp.setHighpass (fs, std::max (bandLo * 0.85f, 15.0f), 0.7071);
        lp.setLowpass (fs, std::max (bandHi * 1.15f, bandLo * 1.0f), 0.7071);
        hp.reset(); lp.reset();

        pkLo = bandLo * 0.98f;
        pkHi = bandHi * 1.02f;

        bLo = std::max (1, (int) std::floor (pkLo / binHz) - 3);
        bHi = std::min (lastBin, (int) std::ceil (pkHi / binHz) + 3);

        bandValid = true;
    }

    void analyse()
    {
        ++analysisCount;

        for (int i = 0; i < WindowSize; ++i)
            frame[(size_t) i] = ring[(size_t) ((pos + i) % WindowSize)] * window[(size_t) i];

        const int lo = std::max (1, bLo - 2);
        const int hi = std::min (lastBin, bHi + 2);

        for (int b = lo; b <= hi; ++b)
        {
            const float* c = &cosTab[(size_t) (b * WindowSize)];
            const float* s = &sinTab[(size_t) (b * WindowSize)];
            float re = 0.0f, im = 0.0f;

            for (int i = 0; i < WindowSize; ++i)
            {
                const float x = frame[(size_t) i];
                re += x * c[i];
                im -= x * s[i];
            }

            mags[(size_t) b] = std::sqrt (re * re + im * im) * dftScale;
        }

        float maxMag = 0.0f;

        for (int b = std::max (1, bLo); b <= std::min (lastBin, bHi); ++b)
            maxMag = std::max (maxMag, mags[(size_t) b]);

        // 峰列表用固定数组 + 插入排序：这里每 16 ms 跑一次，原来每次 new 两个 vector 会在音频线程分配。
        struct Peak { float freq, mag; };
        Peak peaks[MaxPeaks];
        int numPeaks = 0;

        const float floorMag = maxMag * 0.0562f;

        for (int b = std::max (2, lo + 2); b <= std::min (lastBin - 2, hi - 2); ++b)
        {
            const float m = mags[(size_t) b];

            if (m < floorMag
                || m <= mags[(size_t) (b - 1)] || m <= mags[(size_t) (b - 2)]
                || m <= mags[(size_t) (b + 1)] || m <= mags[(size_t) (b + 2)])
                continue;

            const float a = mags[(size_t) (b - 1)], c2 = mags[(size_t) (b + 1)];
            const float denom = 2.0f * (2.0f * m - a - c2);
            const float off = (std::abs (denom) > 1.0e-9f) ? ((c2 - a) / denom) : 0.0f;
            const float f = (float) (((double) b + (double) off) * binHz);

            if (f < pkLo || f > pkHi)
                continue;

            bool tooClose = false;

            for (int k = 0; k < numPeaks; ++k)
                if (std::abs (peaks[k].freq - f) < 2.0f * (float) binHz)
                    tooClose = true;

            if (! tooClose && numPeaks < MaxPeaks)
                peaks[numPeaks++] = { f, m };
        }

        for (int i = 1; i < numPeaks; ++i)
        {
            const Peak key = peaks[i];
            int j = i - 1;

            while (j >= 0 && peaks[j].mag < key.mag)
            {
                peaks[j + 1] = peaks[j];
                --j;
            }

            peaks[j + 1] = key;
        }

        if (numPeaks > p.numVoices)
            numPeaks = std::max (0, p.numVoices);

        bool oscUsed[MaxOsc] = {};
        bool peakUsed[MaxPeaks] = {};

        auto matchPass = [&] (float centsLimit)
        {
            for (int pi = 0; pi < numPeaks; ++pi)
            {
                if (peakUsed[pi])
                    continue;

                int best = -1;
                float bestCents = centsLimit;

                for (int oi = 0; oi < MaxOsc; ++oi)
                {
                    if (oscUsed[oi] || osc[oi].srcFreq <= 0.0f)
                        continue;

                    const float cents = std::abs (1200.0f * std::log2 (peaks[pi].freq
                                                                       / std::max (osc[oi].srcFreq, 1.0f)));

                    if (cents < bestCents) { bestCents = cents; best = oi; }
                }

                if (best >= 0)
                {
                    oscUsed[best] = true;
                    peakUsed[pi] = true;
                    osc[best].srcFreq = peaks[pi].freq;
                    osc[best].targetFreq = peaks[pi].freq / rangeLin * shiftMul;
                    osc[best].targetAmp = peaks[pi].mag;
                    osc[best].peakMag = peaks[pi].mag;
                }
            }
        };

        matchPass (60.0f);
        matchPass (350.0f);

        for (int pi = 0; pi < numPeaks; ++pi)
        {
            if (peakUsed[pi])
                continue;

            int best = -1;
            float bestAmp = 1.0e9f;

            for (int oi = 0; oi < MaxOsc; ++oi)
                if (! oscUsed[oi] && osc[oi].amp < bestAmp) { bestAmp = osc[oi].amp; best = oi; }

            if (best < 0)
                break;

            oscUsed[best] = true;
            osc[best].phase = 0.0;
            osc[best].srcFreq = peaks[pi].freq;
            osc[best].freq = peaks[pi].freq / rangeLin * shiftMul;
            osc[best].targetFreq = osc[best].freq;
            osc[best].amp = 0.0f;
            osc[best].targetAmp = peaks[pi].mag;
            osc[best].peakMag = peaks[pi].mag;
        }

        for (int oi = 0; oi < MaxOsc; ++oi)
        {
            if (! oscUsed[oi])
            {
                osc[oi].targetAmp = 0.0f;
                osc[oi].peakMag = 0.0f;
            }
        }

        float sumMag = 0.0f;

        for (auto& o : osc)
            sumMag += o.peakMag;

        for (auto& o : osc)
            o.share = (sumMag > 1.0e-7f) ? (o.peakMag / sumMag) : 0.0f;

        if (envSlow > 1.0e-4f && std::abs (bandEnv - envSlow) < 0.1f * envSlow)
            calibK = std::clamp (sumMag / envSlow, 0.05f, 20.0f);
    }

    double fs = 48000.0, analysisFs = 8000.0, binHz = 7.8125;
    int decim = 6, maxBlock = 2048, lastBin = 128;
    int pos = 0, hopCount = 0, decimCount = 0, analysisCount = 0;

    VoiceParams p;
    Biquad hp, lp;
    Biquad eq[3];

    std::vector<float> ring, frame, mags, window, cosTab, sinTab;
    Osc osc[MaxOsc];

    float bandLo = 60.0f, bandHi = 240.0f;
    float pkLo = 50.0f, pkHi = 290.0f;
    int bLo = 8, bHi = 30;
    bool bandValid = false;

    float bandEnv = 0.0f, envSlow = 0.0f, calibK = 1.0f;
    float totalAmp = 0.0f;
    float levelLin = 0.5f, rangeLin = 2.0f, shiftMul = 1.0f, dftScale = 0.004f;
    float ampAtkC = 0.01f, ampRelC = 0.0001f, smoothC = 0.001f;
    float envAtkC = 0.01f, envRelC = 0.001f, slowC = 0.001f;
};

} // namespace subadder
