#pragma once

#include "Params.h"
#include "Biquad.h"
#include "PitchTracker.h"
#include "SpectralSub.h"
#include "Oversampler.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <random>
#include <vector>

namespace subadder
{

// 总线饱和（与各 voice 的整形同一套形状）

// 谐波染色：五种经典软削/折叠曲线，各自归一化到 ±1 再与干信号按 MIX 混合。
// 0 = 关，1 = TUBE，2 = TAPE，3 = DIODE，4 = CONSOLE，5 = FOLD
inline float harmShape (float x, int mode, float drive, float mix) noexcept
{
    const float d = std::max (drive, 1.0e-3f);
    float y = x;

    switch (mode)
    {
        case 1:   // TUBE：不对称软削，偶次 + 奇次（三极管的典型失衡）
        {
            const float off = 0.15f * d;
            const float norm = std::max (std::tanh (d + off) - std::tanh (off), 1.0e-3f);
            y = (std::tanh (d * x + off) - std::tanh (off)) / norm;
            y = 0.85f * y + 0.15f * x;
            break;
        }
        case 2:   // TAPE：指数软饱和（拐点比 tanh 硬），带一点原始信号
        {
            const float norm = std::max (1.0f - std::exp (-d), 1.0e-3f);
            const float ax = std::abs (x);
            const float sh = (1.0f - std::exp (-d * ax)) / norm;
            y = (x < 0.0f ? -sh : sh);
            y = 0.8f * y + 0.2f * x;
            break;
        }
        case 3:   // DIODE：正负半周不对称，偶次为主
        {
            const float norm = std::max (std::tanh (d), 1.0e-3f);
            y = (std::tanh (d * std::max (x, 0.0f)) + 0.35f * std::tanh (d * std::min (x, 0.0f))) / norm;
            break;
        }
        case 4:   // CONSOLE：对称 arctan 软削，奇次为主
        {
            const float dd = d * 1.2f;
            const float norm = std::max (std::atan (dd), 1.0e-3f);
            y = std::atan (dd * std::clamp (x, -1.0f, 1.0f)) / norm;
            break;
        }
        case 5:   // FOLD：正弦波形折叠，drive 越大折得越多，强奇次
            y = std::sin (0.5f * 3.14159265358979f * d * x);
            break;
        default:
            return x;
    }

    return x + mix * (y - x);
}

// 简单整数延迟线（保证两条路径延迟一致）
struct DelayLine
{
    void prepare (int len)
    {
        buf.assign ((size_t) std::max (len, 1), 0.0f);
        pos = 0;
    }

    void reset() { std::fill (buf.begin(), buf.end(), 0.0f); pos = 0; }

    float process (float x)
    {
        const float y = buf[(size_t) pos];
        buf[(size_t) pos] = x;
        pos = (pos + 1) % (int) buf.size();
        return y;
    }

    std::vector<float> buf;
    int pos = 0;
};

// ============================================================================
// 一个 sub voice
// 第一遍：检测带 -> 包络 -> 频率决策 -> sin/cos
// 第二遍：饱和（8x 过采样）或等长延迟
// 第三遍：Sub LP -> 乘包络与电平 -> 按 M/S 比例铺到左右
// ============================================================================
class SubVoice
{
public:
    void prepare (double newFs, int maxBlock)
    {
        fs = newFs;
        maxBlockSize = maxBlock;

        tracker.prepare (fs);
        latency = 0;

        sineBuf.assign ((size_t) maxBlock, 0.0f);
        cosBuf.assign ((size_t) maxBlock, 0.0f);
        gainBuf.assign ((size_t) maxBlock, 0.0f);
        kBuf.assign ((size_t) maxBlock, 0.0f);
        satBuf.assign ((size_t) maxBlock, 0.0f);
        cosOutBuf.assign ((size_t) maxBlock, 0.0f);
        sat8.assign ((size_t) maxBlock * 8, 0.0f);

        reset();
    }

    void reset()
    {
        hpM.reset(); lpM.reset(); hpS.reset(); lpS.reset();
        for (int b = 0; b < 3; ++b) { eqM[b].reset(); eqS[b].reset(); }
        tracker.reset();

        env = 0.0f;
        sqEnv = 0.0f;
        rmsM = rmsS = 0.0f;
        hitActive = false;
        hitSamples = 0;
        phase = 0.0;
        sampleIdx = 0;
        lastSnapMidi = -1;
        updateCoefficients (p);
    }

    int getLatency() const noexcept { return latency; }

    void setParams (const VoiceParams& np)
    {
        const bool detectChanged = np.detectHPHz != p.detectHPHz || np.detectLPHz != p.detectLPHz
                                   || np.detectShift != p.detectShift;

        p = np;
        gateLin = dbToGain (-60.0f + p.sensitivityDb);
        levelLin = (p.levelDb <= -60.0f) ? 0.0f : dbToGain (p.levelDb);
        driveLin = dbToGain (p.satDriveDb);
        satActive = (p.satDriveDb > 0.01f) || (p.warmth > 0.001f);
        atkC = onePoleCoeff (fs, p.attackMs / 2.2);
        relC = onePoleCoeff (fs, p.decayMs / 6.9);
        detC = onePoleCoeff (fs, 25.0);
        rmsC = onePoleCoeff (fs, 300.0);
        attackSamples = (float) std::max (1.0, 0.001 * (double) p.attackMs * fs);
        decaySamples  = (float) std::max (1.0, 0.001 * (double) p.decayMs * fs);

        if (detectChanged || ! coeffsValid)
            updateCoefficients (p);

        tracker.setSmoothing (fs, p.smoothMs);
        tracker.setStability (p.stabilityCents);

        for (int b = 0; b < 3; ++b)
        {
            const auto band = makeEqBand (p.eq[b].mode, fs, (double) p.eq[b].freqHz, (double) p.eq[b].gainDb, (double) p.eq[b].q);
            eqM[b].copyCoefficients (band);
            eqS[b].copyCoefficients (band);
        }
    }

    void process (const float* monoM, const float* monoS, float* accL, float* accR, int numSamples)
    {
        // 关闭或电平到底时不再提前 return：检测、包络、相位、EQ 继续跟着输入走，
        // 只是不往输出累加。否则状态被冻住，重新打开会先把旧样本吐出来（爆音/旧音）。
        const bool active = p.enabled && levelLin > 0.0f;

        const int n = std::min (numSamples, maxBlockSize);

        // ---------------- 第一遍：检测、包络、频率、振荡器
        for (int i = 0; i < n; ++i)
        {
            const float m = lpM.process (hpM.process (monoM[i]));
            const float s = lpS.process (hpS.process (monoS[i]));

            if (p.sourceMode == 1)
                tracker.push (m);
            rmsM += rmsC * (m * m - rmsM);
            rmsS += rmsC * (s * s - rmsS);

            {
                const float mult = (p.octave == 0) ? 1.0f : ((p.octave == -1) ? 0.5f : 0.25f);
                const float baseF = (p.sourceMode == 1 && tracker.hasPitch()) ? tracker.getFreq() : p.freqHz;

                float f = baseF * mult;

                if (p.snapMode > 0)
                    f = snapToScale (f, p.snapMode, p.keyRoot, lastSnapMidi);

                f += p.offsetHz;   // 以 Hz 为单位，直接在频率上加减

                lastFreq = std::clamp (f, 5.0f, (float) (fs * 0.45));
            }

            const float level = std::abs (m);

            if (p.envelopeMode == 0)
            {
                sqEnv += detC * (m * m - sqEnv);
                const float target = std::sqrt (std::max (sqEnv, 0.0f)) * 1.41421356f;
                env += ((target > env) ? atkC : relC) * (target - env);
                gain = (env > gateLin) ? env : 0.0f;
            }
            else
            {
                if (! hitActive && level > gateLin)
                {
                    hitActive = true;
                    hitSamples = 0;
                    setTriggerPhase();
                }

                if (hitActive)
                {
                    if ((float) hitSamples < attackSamples)
                        gain = (float) hitSamples / attackSamples;
                    else
                        gain = std::exp (-6.9f * (float) (hitSamples - (int) attackSamples) / decaySamples);

                    ++hitSamples;

                    if ((float) hitSamples > attackSamples && gain < 1.0e-4f)
                    {
                        gain = 0.0f;
                        hitActive = false;
                    }
                }
                else
                {
                    gain = 0.0f;
                }

                env = level;
            }

            const double w = 2.0 * 3.14159265358979323846 * phase;
            sineBuf[(size_t) i] = (float) std::sin (w);
            cosBuf[(size_t) i] = (float) std::cos (w);
            gainBuf[(size_t) i] = gain;

            const float r = std::sqrt (rmsS / std::max (rmsM, 1.0e-12f));
            float k = (p.widthAmount <= 1.0f) ? r * p.widthAmount
                                              : r + (p.widthAmount - 1.0f) * 0.6f;
            k = std::min (k, p.widthCeiling);
            kBuf[(size_t) i] = k;
            lastK = k;

            phase += (double) lastFreq / fs;

            if (phase >= 1.0)
                phase -= 1.0;

            ++sampleIdx;
        }

        // ---------------- 输出（饱和已移到总线上，这里只做 LP 与电平）
        for (int i = 0; i < n; ++i)
        {
            float vM = sineBuf[(size_t) i];
            float vS = cosBuf[(size_t) i];

            // 三段输出 EQ（按顺序级联，mode=0 的段是直通）
            for (int b = 0; b < 3; ++b)
            {
                vM = eqM[b].process (vM);
                vS = eqS[b].process (vS);
            }

            const float g = active ? (gainBuf[(size_t) i] * levelLin) : 0.0f;
            const float vM2 = vM * g;
            const float vS2 = vS * g;
            const float k = kBuf[(size_t) i];

            accL[i] += vM2 + k * vS2;
            accR[i] += vM2 - k * vS2;
        }
    }

    float getLastK() const noexcept { return lastK; }
    float getTrackedFreq() const noexcept { return tracker.getFreq(); }
    float getEnv() const noexcept { return env; }
    float getCurrentFreq() const noexcept { return lastFreq; }
    float getDisplayLevel() const noexcept { return gain * levelLin; }

    // 界面用：最近音名 + cents 偏差
    int getNoteMidi() const noexcept
    {
        if (lastFreq <= 0.0f)
            return -1;
        return (int) std::lround (69.0 + 12.0 * std::log2 ((double) lastFreq / 440.0));
    }

private:
    void updateCoefficients (const VoiceParams& np)
    {
        const double nyq = fs * 0.45;

        // 检测带上移：让跟踪器去看"上面那层"（谐波通常更清晰、更稳定），
        // 再用 octave 把频率降回来。shift=0 时与原来完全一致。
        const double mult = std::pow (2.0, (double) np.detectShift);
        const double hp = std::min ((double) np.detectHPHz * mult, nyq);

        // 界面禁止交叉；这里再兜一层，保证 LP 永远严格高于 HP（窄带也不至于倒过来）。
        const double lp = std::min (std::max ((double) np.detectLPHz * mult, hp * 1.02), nyq);

        hpM.setHighpass (fs, hp);
        lpM.setLowpass  (fs, lp);
        hpS.setHighpass (fs, hp);
        lpS.setLowpass  (fs, lp);
        hpM.reset(); lpM.reset(); hpS.reset(); lpS.reset();
        coeffsValid = true;
    }

    // 吸附到 12 平均律（Chromatic）或指定大调（Key）。
    // 带迟滞：如果上一帧的吸附结果离得不太远就保持，避免在音高边界上抖动。
    static float snapToScale (float f, int mode, int root, int& lastMidi)
    {
        if (f <= 0.0f)
            return f;

        const int nearest = nearestMidi ((double) f);
        const int best = snapMidiToScale (nearest, mode, root);

        auto centsTo = [f] (int m)
        {
            return std::abs (1200.0 * std::log2 ((double) f / (double) midiToHz (m)));
        };

        int chosen = best;

        if (lastMidi >= 0 && lastMidi != chosen && std::abs (lastMidi - chosen) <= 2
            && snapMidiToScale (lastMidi, mode, root) == lastMidi
            && centsTo (lastMidi) < centsTo (chosen) + 15.0)
            chosen = lastMidi;

        lastMidi = chosen;
        return midiToHz (chosen);
    }

    void setTriggerPhase()
    {
        if (p.phaseMode == 1)
        {
            const double elapsed = std::fmod ((double) lastFreq * (double) sampleIdx / fs, 1.0);
            phase = (double) (p.phaseDeg / 360.0f) + elapsed;
            phase -= std::floor (phase);
        }
        else if (p.phaseMode == 2)
        {
            phase = std::uniform_real_distribution<double> (0.0, 1.0) (rng);
        }
    }

    static float satShape (float x, float driveLin, float warmth)
    {
        float y = std::tanh (x * driveLin);

        if (warmth > 0.0f)
            y = (y + warmth * (y * y - 0.3333333f)) / (1.0f + warmth);

        return y;
    }

    double fs = 48000.0;
    int maxBlockSize = 512;
    VoiceParams p;

    Biquad4 hpM, lpM, hpS, lpS;
    Biquad eqM[3], eqS[3];
    PitchTracker tracker;

    std::vector<float> sineBuf, cosBuf, gainBuf, kBuf, satBuf, cosOutBuf, sat8;

    float env = 0.0f, gain = 0.0f;
    float sqEnv = 0.0f;
    float rmsM = 0.0f, rmsS = 0.0f;
    float lastK = 0.0f;

    float atkC = 0.01f, relC = 0.0001f, rmsC = 0.0001f, detC = 0.001f;
    float attackSamples = 240.0f, decaySamples = 5760.0f;
    float gateLin = 0.001f, levelLin = 0.5f, driveLin = 1.0f;
    bool  satActive = false;
    bool  coeffsValid = false;

    bool  hitActive = false;
    int   hitSamples = 0;

    double phase = 0.0;
    float lastFreq = 50.0f;
    int lastSnapMidi = -1;
    long long sampleIdx = 0;
    int latency = 0;
    std::mt19937 rng { 12345u };
};

// ============================================================================
// 引擎：两条 voice + 干路延迟 + 总线 LP + Master + Clipper + 表
// ============================================================================
class SubEngine
{
public:
    void prepare (double sampleRate, int maxBlockSize)
    {
        fs = sampleRate;
        maxBlock = maxBlockSize;

        monoM.assign ((size_t) maxBlock, 0.0f);
        monoS.assign ((size_t) maxBlock, 0.0f);
        accL.assign  ((size_t) maxBlock, 0.0f);
        accR.assign  ((size_t) maxBlock, 0.0f);
        subMono1.assign ((size_t) maxBlock, 0.0f);
        subMono2.assign ((size_t) maxBlock, 0.0f);

        v1.prepare (fs, maxBlock);

        accL3.assign ((size_t) maxBlock, 0.0f);
        accR3.assign ((size_t) maxBlock, 0.0f);
        spec.setBlockLimit (maxBlock);
        spec.prepare (fs);

        osL.prepare();
        osR.prepare();

        // SUB 2 的分析要等半个窗才能把峰定准（1024 点 @ 8 kHz = 128 ms → 64 ms）。
        // 把这半个窗算成整体延迟：干路与 SUB 1 一起往后让，SUB 2 才和它们对齐，
        // 宿主按上报的 latency 补偿，工程里听到的仍然是"原音和 sub 同时出来"。
        alignSamples = std::max (1, (int) std::lround ((double) spec.getAnalysisDelaySeconds() * fs));

        latency = osL.getLatency() + alignSamples;
        bus8L.assign ((size_t) maxBlock * 8, 0.0f);
        bus8R.assign ((size_t) maxBlock * 8, 0.0f);
        busShapeL.assign ((size_t) maxBlock, 0.0f);
        busShapeR.assign ((size_t) maxBlock, 0.0f);
        tapOutL.assign ((size_t) maxBlock, 0.0f);
        tapOutR.assign ((size_t) maxBlock, 0.0f);
        tapL.prepare (std::max (latency, 1));
        tapR.prepare (std::max (latency, 1));
        harmBlendSamples = std::max (1.0f, (float) (0.01 * fs));
        dryDelayL.prepare (std::max (latency, 1));
        dryDelayR.prepare (std::max (latency, 1));
        busDelayL.prepare (std::max (osL.getLatency(), 1));
        busDelayR.prepare (std::max (osL.getLatency(), 1));
        alignDelayL.prepare (std::max (alignSamples, 1));
        alignDelayR.prepare (std::max (alignSamples, 1));

        masterLPL.reset(); masterLPR.reset();
        updateMaster();
        reset();
    }

    void reset()
    {
        v1.reset();
        spec.reset();
        dryDelayL.reset();
        dryDelayR.reset();
        alignDelayL.reset();
        alignDelayR.reset();
        tapL.reset();
        tapR.reset();
        masterLPL.reset();
        masterLPR.reset();
        osL.reset(); osR.reset();
        busDelayL.reset(); busDelayR.reset();
        std::fill (busShapeL.begin(), busShapeL.end(), 0.0f);
        std::fill (busShapeR.begin(), busShapeR.end(), 0.0f);
        harmBlend = harmActive ? 1.0f : 0.0f;
        noiseLP.reset(); pinkB0 = pinkB1 = pinkB2 = brownState = 0.0f; compEnv = 0.0f;
        histCounter = 0; histPrePeak = 0.0f; histPostPeak = 0.0f; histMinGrDb = 0.0f;
        // 压缩历史环的读写游标归 UI 所有，这里不动：重置只清本块状态，
        // 否则 UI 正弹到一半时游标被清成 0，会重复读旧帧。
        meters = {};
    }

    // 非音频线程只置位；真正的清状态放到下一次 process() 里做，
    // 避免宿主 setProcessing(false)（VST3 调 reset）时和 UI 读表撞在一起。
    void requestReset() noexcept { resetRequested.store (true, std::memory_order_release); }

    int getLatencySamples() const noexcept { return latency; }

    void setParams (const VoiceParams& a, const VoiceParams& specParams, const MasterParams& m)
    {
        v1.setParams (a);
        spec.setParams (specParams);
        master = m;
        harmActive = (m.harmMode > 0) && (m.harmMix > 0.001f);
        harmDriveLin = dbToGain (m.harmDriveDb);

        noiseOn = m.noiseMode > 0;
        noiseSel = m.noiseMode;
        noiseLin = dbToGain (m.noiseLevelDb);

        compActive = m.compOn;
        compThreshLin = dbToGain (m.compThreshDb);
        compRatio = std::max (m.compRatio, 0.5f);
        compAtkC = onePoleCoeff (fs, std::clamp (m.compAttackMs, 0.5f, 200.0f));
        compRelC = onePoleCoeff (fs, std::clamp (m.compReleaseMs, 10.0f, 2000.0f));
        noiseLP.setLowpass (fs, std::min (200.0, fs * 0.4), 0.7071);
        updateMaster();
    }

    void process (float* left, float* right, int numSamples)
    {
        if (resetRequested.exchange (false, std::memory_order_acquire))
            reset();

        const int n = std::min (numSamples, maxBlock);
        float inPeak = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const float l = left[i] * inputGainLin;
            const float r = (right ? right[i] : left[i]) * inputGainLin;
            inPeak = std::max (inPeak, std::max (std::abs (l), std::abs (r)));
            monoM[(size_t) i] = 0.5f * (l + r);
            monoS[(size_t) i] = 0.5f * (l - r);
            accL[(size_t) i] = 0.0f;
            accR[(size_t) i] = 0.0f;
        }

        v1.process (monoM.data(), monoS.data(), accL.data(), accR.data(), n);

        // SUB 2：频谱下移；延迟与其它路径对齐
        std::fill (accL3.begin(), accL3.begin() + n, 0.0f);
        std::fill (accR3.begin(), accR3.begin() + n, 0.0f);
        spec.process (monoM.data(), accL3.data(), accR3.data(), n);

        // 监听：两路二选一；不是监听就把两路相加（各自先留一份给界面看）
        const bool solo1 = master.solo1 && ! master.solo2;
        const bool solo2 = master.solo2 && ! master.solo1;
        const bool soloAny = solo1 || solo2;

        float sub1Peak = 0.0f;
        float sub2Peak = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const float a1L = accL[(size_t) i], a1R = accR[(size_t) i];
            const float a2L = accL3[(size_t) i], a2R = accR3[(size_t) i];

            sub1Peak = std::max (sub1Peak, std::max (std::abs (a1L), std::abs (a1R)));
            sub2Peak = std::max (sub2Peak, std::max (std::abs (a2L), std::abs (a2R)));

            subMono1[(size_t) i] = 0.5f * (a1L + a1R);
            subMono2[(size_t) i] = 0.5f * (a2L + a2R);

            // 对齐：SUB 1 与干路一起让出 SUB 2 的分析滞后；SUB 2 自己已经滞后，不能再加
            const float d1L = alignDelayL.process (a1L);
            const float d1R = alignDelayR.process (a1R);

            accL[(size_t) i] = solo1 ? d1L : (solo2 ? a2L : d1L + a2L);
            accR[(size_t) i] = solo1 ? d1R : (solo2 ? a2R : d1R + a2R);
        }

        // ---- 噪声发生器：低频噪声（白/粉/棕），固定 200 Hz 低通，两声道相同
        // 独听时必须一起静音：它加在 sub 总线上，否则"只听 SUB 1"里还会混进噪声。
        if (noiseOn && noiseLin > 0.0f && ! soloAny)
        {
            for (int i = 0; i < n; ++i)
            {
                noiseSeed = noiseSeed * 1664525u + 1013904223u;
                const float u = ((float) ((noiseSeed >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;

                float v = u;

                if (noiseSel == 2)
                {
                    pinkB0 = 0.99765f * pinkB0 + u * 0.0990460f;
                    pinkB1 = 0.96300f * pinkB1 + u * 0.2965164f;
                    pinkB2 = 0.57000f * pinkB2 + u * 1.0526913f;
                    v = (pinkB0 + pinkB1 + pinkB2 + u * 0.1848f) * 0.25f;
                }
                else if (noiseSel == 3)
                {
                    brownState = 0.998f * brownState + u * 0.02f;
                    v = brownState * 6.0f;
                }

                const float s = noiseLP.process (v) * noiseLin;
                accL[(size_t) i] += s;
                accR[(size_t) i] += s;
            }
        }

        float outPeak = 0.0f;
        float blockClip = 0.0f;
        float blockMinGrDb = 0.0f;
        const float ceilLin = dbToGain (master.ceilingDb);

        // ---- Tube 谐波：只作用于 sub（干路不经过），8x 过采样。
        // 两条路径都常驻：整形链一直跟着信号推进，另一条只是等长延迟；开关时做 10 ms 交叉淡入。
        // 这样 Drive 从 0 跳到非 0 时不会把一条"零状态/旧样本"的新路径直接接进来，延迟也恒定。
        osL.upsample (accL.data(), bus8L.data(), n);
        osR.upsample (accR.data(), bus8R.data(), n);

        for (int i = 0; i < n * 8; ++i)
        {
            bus8L[(size_t) i] = harmShape (bus8L[(size_t) i], master.harmMode, harmDriveLin, master.harmMix);
            bus8R[(size_t) i] = harmShape (bus8R[(size_t) i], master.harmMode, harmDriveLin, master.harmMix);
        }

        osL.downsample (bus8L.data(), busShapeL.data(), n);
        osR.downsample (bus8R.data(), busShapeR.data(), n);

        const float blendTarget = harmActive ? 1.0f : 0.0f;
        const float blendStep = 1.0f / std::max (1.0f, harmBlendSamples);

        for (int i = 0; i < n; ++i)
        {
            if (harmBlend < blendTarget)      harmBlend = std::min (blendTarget, harmBlend + blendStep);
            else if (harmBlend > blendTarget) harmBlend = std::max (blendTarget, harmBlend - blendStep);

            const float dL = busDelayL.process (accL[(size_t) i]);
            const float dR = busDelayR.process (accR[(size_t) i]);
            accL[(size_t) i] = dL + harmBlend * (busShapeL[(size_t) i] - dL);
            accR[(size_t) i] = dR + harmBlend * (busShapeR[(size_t) i] - dR);
        }

        for (int i = 0; i < n; ++i)
        {
            // 旁路抽头：始终推进，存的是"没经过任何处理的输入"。
            // 宿主旁路时输出它，延迟与正常处理完全相同（见 PluginProcessor::processBlockBypassed）。
            tapOutL[(size_t) i] = tapL.process (left[i]);
            tapOutR[(size_t) i] = tapR.process (right != nullptr ? right[i] : left[i]);

            float sl = accL[(size_t) i];
            float sr = accR[(size_t) i];

            if (master.masterLPOn)
            {
                sl = masterLPL.process (sl);
                sr = masterLPR.process (sr);
            }

            // 干路延迟与 sub 相同的量，保证相对对齐；整体延迟由宿主补偿。
            // 监听时干路照样推进延迟线，只是不往输出里加。
            // 独听时把干路直接当 0：压缩检测（DRY/BOTH 模式）也必须跟着隔离路由走，
            // 否则被静音的干声还在触发压缩。
            const float lineL = dryDelayL.process (left[i] * inputGainLin);
            const float lineR = dryDelayR.process ((right ? right[i] : left[i]) * inputGainLin);
            float dryL = soloAny ? 0.0f : lineL;
            float dryR = soloAny ? 0.0f : lineR;

            // ---- 压缩：0 = 只压 sub，1 = 只压干声，2 = 两者一起压（同一个检测器与增益）
            {
                float dl = sl, dr = sr;

                if (master.compMode == 1)
                {
                    dl = dryL;
                    dr = dryR;
                }
                else if (master.compMode == 2)
                {
                    dl = dryL + sl;
                    dr = dryR + sr;
                }

                const float det = std::max (std::abs (dl), std::abs (dr));
                float gr = 1.0f;
                float grDb = 0.0f;

                if (compActive)
                {
                    compEnv += ((det > compEnv) ? compAtkC : compRelC) * (det - compEnv);

                    if (compEnv > compThreshLin)
                    {
                        grDb = -(gainToDb (compEnv) - gainToDb (compThreshLin)) * (1.0f - 1.0f / compRatio);
                        gr = dbToGain (grDb);
                    }

                    if (master.compMode != 1)
                    {
                        sl *= gr;
                        sr *= gr;
                    }

                    if (master.compMode != 0)
                    {
                        dryL *= gr;
                        dryR *= gr;
                    }

                    blockMinGrDb = std::min (blockMinGrDb, grDb);
                }
                else
                {
                    compEnv = 0.0f;
                }

                histPrePeak = std::max (histPrePeak, det);
                histPostPeak = std::max (histPostPeak, det * gr);
                histMinGrDb = std::min (histMinGrDb, grDb);

                if (++histCounter >= kCompHistStride)
                {
                    const uint32_t w = compHistWrite.load (std::memory_order_relaxed);
                    compHistBuf[w & (kCompHistCap - 1)] = {
                        gainToDb (histPrePeak),
                        gainToDb (histPostPeak),
                        histMinGrDb
                    };
                    compHistWrite.store (w + 1, std::memory_order_release);

                    histCounter = 0;
                    histPrePeak = 0.0f;
                    histPostPeak = 0.0f;
                    histMinGrDb = 0.0f;
                }
            }

            float l = dryL + sl;
            float r = dryR + sr;

            l *= masterGainLin;
            r *= masterGainLin;

            const float prePeak = std::max (std::abs (l), std::abs (r));
            float lc, rc;

            if (! master.clipEnabled)
            {
                lc = l;
                rc = r;
            }
            else if (master.clipMode == 1)
            {
                lc = std::clamp (l, -ceilLin, ceilLin);
                rc = std::clamp (r, -ceilLin, ceilLin);
            }
            else
            {
                lc = softClip (l, ceilLin);
                rc = softClip (r, ceilLin);
            }

            if (master.clipEnabled && prePeak > ceilLin)
            {
                blockClip = std::max (blockClip, gainToDb (prePeak / ceilLin));
                ++meters.clipSamples;
            }

            left[i] = lc;

            if (right)
                right[i] = rc;

            outPeak = std::max (outPeak, std::max (std::abs (lc), std::abs (rc)));
        }

        meters.inPeakDb = gainToDb (inPeak);
        meters.outPeakDb = gainToDb (outPeak);
        meters.subPeakDb[0] = gainToDb (sub1Peak);
        meters.subPeakDb[1] = gainToDb (sub2Peak);
        meters.compGrDb = blockMinGrDb;
        meters.clipAmountDb = blockClip;
        meters.maxClipAmountDb = std::max (meters.maxClipAmountDb, blockClip);
    }

    int popCompHistory (CompHistorySample* dst, int maxCount) noexcept
    {
        const uint32_t w = compHistWrite.load (std::memory_order_acquire);
        uint32_t r = compHistRead;
        const uint32_t cap = (uint32_t) std::min<int> (maxCount, (int) (kCompHistCap / 2));
        if (w - r > cap)
            r = w - cap;

        const int avail = (int) (w - r);
        for (int i = 0; i < avail; ++i)
            dst[i] = compHistBuf[(r + (uint32_t) i) & (kCompHistCap - 1)];

        compHistRead = w;
        return avail;
    }

    const Meters& getMeters() const noexcept { return meters; }
    Meters& getMeters() noexcept { return meters; }


    SubVoice& getVoice1() noexcept { return v1; }
    SpectralSub& getSpectral() noexcept { return spec; }

    // 界面用：本次块里两路 sub 各自的单声道副本（混干路前）
    const float* getSubMonitor1() const noexcept { return subMono1.data(); }
    const float* getSubMonitor2() const noexcept { return subMono2.data(); }

    // 旁路用：刚处理完那一块的"原始输入 + 与整条链等长的延迟"
    const float* getBypassTapL() const noexcept { return tapOutL.data(); }
    const float* getBypassTapR() const noexcept { return tapOutR.data(); }

private:
    // 软削波：拐点以下完全透明，拐点以上平滑压到 ceiling。
    static float softClip (float x, float ceil) noexcept
    {
        const float knee = 0.8f * ceil;
        const float a = std::abs (x);

        if (a <= knee)
            return x;

        const float shaped = knee + (ceil - knee) * std::tanh ((a - knee) / (ceil - knee));
        return (x < 0.0f) ? -shaped : shaped;
    }

    void updateMaster()
    {
        masterGainLin = dbToGain (master.masterGainDb);
        inputGainLin = dbToGain (master.inputGainDb);

        if (master.masterLPOn)
        {
            const double f = std::min ((double) master.masterLPHZ, fs * 0.45);
            masterLPL.setLowpass (fs, f, 0.7071);
            masterLPR.setLowpass (fs, f, 0.7071);
        }
    }

    double fs = 48000.0;
    int maxBlock = 512;
    int latency = 0;

    std::vector<float> monoM, monoS, accL, accR, bus8L, bus8R;
    std::vector<float> busShapeL, busShapeR;    // 过采样整形后的 sub 总线
    std::vector<float> tapOutL, tapOutR;        // 旁路抽头（原始输入的等长延迟）
    DelayLine tapL, tapR;
    std::atomic<bool> resetRequested { false };
    float harmBlend = 0.0f, harmBlendSamples = 480.0f;
    std::vector<float> subMono1, subMono2;   // 给界面看：两路各自的单声道（混干路之前）
    Oversampler8 osL, osR;
    DelayLine busDelayL, busDelayR;
    bool harmActive = false, noiseOn = false, compActive = false;
    float harmDriveLin = 1.0f;
    Biquad noiseLP;
    int noiseSel = 0;
    float noiseLin = 0.0f;
    float pinkB0 = 0.0f, pinkB1 = 0.0f, pinkB2 = 0.0f, brownState = 0.0f;
    unsigned int noiseSeed = 22222u;
    float compThreshLin = 0.5f, compRatio = 4.0f, compEnv = 0.0f;
    float compAtkC = 0.01f, compRelC = 0.0001f;

    static constexpr int kCompHistStride = 256;
    static constexpr uint32_t kCompHistCap = 2048;
    CompHistorySample compHistBuf[kCompHistCap] {};
    std::atomic<uint32_t> compHistWrite { 0 };
    uint32_t compHistRead = 0;
    int histCounter = 0;
    float histPrePeak = 0.0f, histPostPeak = 0.0f, histMinGrDb = 0.0f;

    SubVoice v1;
    SpectralSub spec;
    std::vector<float> accL3, accR3;
    DelayLine dryDelayL, dryDelayR, alignDelayL, alignDelayR;
    int alignSamples = 1;
    MasterParams master;
    Biquad masterLPL, masterLPR;
    float masterGainLin = 1.0f, inputGainLin = 1.0f;

    Meters meters;
};

} // namespace subadder
