// Subadder 离线验收测试台（P1）
// 不依赖 JUCE：直接吃 Source/Dsp 下的引擎，逐条打印数值判据。
#include "../Source/Dsp/SubEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace subadder;

static constexpr double PI = 3.14159265358979323846;
static int g_fail = 0;

static void check (bool ok, const char* name, std::string detail)
{
    std::printf ("%s  %-6s %s\n", ok ? "PASS" : "FAIL", name, detail.c_str());
    if (! ok)
        ++g_fail;
}

static std::string f2s (double v, int prec = 4)
{
    char buf[64];
    std::snprintf (buf, sizeof (buf), "%.*f", prec, v);
    return buf;
}

// ---------------------------------------------------------------- 工具
struct Rig
{
    double fs = 48000.0;
    int block = 512;
    SubEngine eng;
    VoiceParams spec;   // 频谱下移 voice 的参数（默认关闭）

    explicit Rig (double sr = 48000.0) : fs (sr)
    {
        eng.prepare (fs, 1024);
    }

    template <typename Gen>
    void render (int n, Gen gen, const VoiceParams& v1, const VoiceParams& v2,
                 const MasterParams& m, std::vector<float>& L, std::vector<float>& R)
    {
        eng.reset();
        eng.setParams (v1, spec, m);

        const int lat = eng.getLatencySamples();

        // 插件内部有固定延迟（8x 过采样的 FIR）；渲染时补足尾部并整体左移，
        // 这样测试里 out[i] 与 in[i] 仍然对齐，判据不用逐条改写。
        std::vector<float> tmpL ((size_t) (n + lat), 0.0f), tmpR ((size_t) (n + lat), 0.0f);

        for (int i = 0; i < n; ++i)
        {
            float l = 0.0f, r = 0.0f;
            gen (i, l, r);
            tmpL[(size_t) i] = l;
            tmpR[(size_t) i] = r;
        }

        for (int off = 0; off < n + lat; off += block)
            eng.process (tmpL.data() + off, tmpR.data() + off, std::min (block, n + lat - off));

        L.assign (tmpL.begin() + lat, tmpL.begin() + lat + n);
        R.assign (tmpR.begin() + lat, tmpR.begin() + lat + n);
    }
};

static double rms (const std::vector<float>& v, int from, int to)
{
    double s = 0.0;
    for (int i = from; i < to; ++i)
        s += (double) v[(size_t) i] * v[(size_t) i];
    return std::sqrt (s / std::max (1, to - from));
}

static float peak (const std::vector<float>& v, int from, int to)
{
    float p = 0.0f;
    for (int i = from; i < to; ++i)
        p = std::max (p, std::abs (v[(size_t) i]));
    return p;
}

static double dbOf (double lin) { return 20.0 * std::log10 (std::max (lin, 1.0e-12)); }

// Goertzel：返回该频点的幅度与相位
struct Bin { double mag = 0.0, phase = 0.0; };

static Bin goertzel (const std::vector<float>& x, int from, int len, double fs, double f)
{
    const double w = 2.0 * PI * f / fs;
    const double c = 2.0 * std::cos (w);
    double s0 = 0, s1 = 0, s2 = 0;

    for (int i = 0; i < len; ++i)
    {
        s0 = (double) x[(size_t) (from + i)] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }

    const double re = s1 - s2 * std::cos (w);
    const double im = s2 * std::sin (w);
    return { std::sqrt (re * re + im * im) * 2.0 / len, std::atan2 (im, re) };
}

static double subFreqByCrossings (const std::vector<float>& sub, double fs)
{
    // 用线性插值求上穿时刻，精度远高于按整数采样计数
    double firstT = -1.0, lastT = -1.0;
    int count = 0;

    for (size_t i = 1; i < sub.size(); ++i)
    {
        const float a = sub[i - 1], b = sub[i];
        if (a <= 0.0f && b > 0.0f)
        {
            const double frac = (double) (-a) / (double) (b - a);
            const double t = (double) (i - 1) + frac;

            if (count == 0) firstT = t;
            lastT = t;
            ++count;
        }
    }

    if (count < 3)
        return 0.0;

    return (count - 1) * fs / (lastT - firstT);
}

static double refineFreq (const std::vector<float>& x, double fs, double f0,
                          double fromSec = 0.2, double lenSec = 1.5)
{
    // 在 f0 附近做 Goertzel 扫描取峰，避免过零点计数受包络影响产生偏置
    double best = -1.0, bestF = f0;

    for (double f = f0 - 1.0; f <= f0 + 1.0; f += 0.02)
    {
        const double m = goertzel (x, (int) (fs * fromSec), (int) (fs * lenSec), fs, f).mag;
        if (m > best) { best = m; bestF = f; }
    }

    return bestF;
}

// 三种测试音色：正弦、8 次谐波锯齿、强二次谐波（八度误判的典型陷阱）
static double signalAt (int i, double fs, double freq, int timbre)
{
    const double t = i / fs;

    if (timbre == 0)
        return std::sin (2.0 * PI * freq * t);

    if (timbre == 1)
    {
        double x = 0.0;
        for (int k = 1; k <= 8; ++k)
            x += std::sin (2.0 * PI * freq * k * t) / k;
        return 0.5 * x;
    }

    return 0.6 * std::sin (2.0 * PI * freq * t) + 0.5 * std::sin (2.0 * PI * 2.0 * freq * t);
}

static float centsOff (double measured, double want)
{
    if (measured <= 0.0 || want <= 0.0)
        return 1.0e6f;
    return (float) std::abs (1200.0 * std::log2 (measured / want));
}

static double nextUpCrossing (const std::vector<float>& x, int from)
{
    for (size_t i = (size_t) from + 1; i < x.size(); ++i)
    {
        if (x[i - 1] <= 0.0f && x[i] > 0.0f)
        {
            const double frac = (double) (-x[i - 1]) / (double) (x[i] - x[i - 1]);
            return (double) (i - 1) + frac;
        }
    }
    return -1.0;
}

static VoiceParams makeVoice (float freq, float levelDb = 0.0f)
{
    VoiceParams v;
    v.enabled = true;
    v.freqHz = freq;
    v.detectHPHz = 20.0f;
    v.detectLPHz = 200.0f;
    v.levelDb = levelDb;
    v.eq[0].mode = 0;
    v.widthAmount = 0.0f;
    v.attackMs = 5.0f;
    v.decayMs = 120.0f;
    return v;
}

static MasterParams makeMaster()
{
    MasterParams m;
    m.masterGainDb = 0.0f;
    m.clipMode = 0;
    m.ceilingDb = -0.3f;
    return m;
}

int main()
{
    const double fs = 48000.0;
    const int    N  = (int) (fs * 2.0);

    // ---------------------------------------------------------------- A
    {
        Rig rig (fs);
        VoiceParams off;  // 两条都关
        std::vector<float> L, R;
        rig.render (N, [] (int i, float& l, float& r) {
            const float v = 0.5f * (float) std::sin (2.0 * PI * 60.0 * i / 48000.0);
            l = v; r = v;
        }, off, off, makeMaster(), L, R);

        double maxDiff = 0.0;
        for (int i = 0; i < N; ++i)
        {
            const double in = 0.5 * std::sin (2.0 * PI * 60.0 * i / fs);
            maxDiff = std::max (maxDiff, std::abs ((double) L[(size_t) i] - in));
        }
        check (maxDiff < 1.0e-6, "A", "直通保真 maxDiff=" + f2s (maxDiff, 9));
    }

    // ---------------------------------------------------------------- B
    {
        Rig rig (fs);
        VoiceParams v = makeVoice (50.0f);
        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            const float x = 0.1f * (float) std::sin (2.0 * PI * 60.0 * i / fs);
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        std::vector<float> sub ((size_t) N);
        for (int i = 0; i < N; ++i)
            sub[(size_t) i] = L[(size_t) i] - 0.1f * (float) std::sin (2.0 * PI * 60.0 * i / fs);

        const double f = refineFreq (sub, fs, 50.0);
        check (std::abs (f - 50.0) <= 0.04, "B", "频率 f=" + f2s (f, 3) + " Hz (期望 50.000)");
    }

    // ---------------------------------------------------------------- C
    {
        Rig rig (fs);
        VoiceParams v = makeVoice (50.0f);
        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            const float x = 0.5f * (float) std::sin (2.0 * PI * 3000.0 * i / fs);
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        std::vector<float> sub ((size_t) N);
        for (int i = 0; i < N; ++i)
            sub[(size_t) i] = L[(size_t) i] - 0.5f * (float) std::sin (2.0 * PI * 3000.0 * i / fs);

        const double d = dbOf (rms (sub, (int) (fs * 0.5), N));
        check (d < -80.0, "C", "3 kHz 不触发 sub=" + f2s (d, 1) + " dBFS (要求 < -80)");
    }

    // ---------------------------------------------------------------- D
    {
        Rig rig (fs);
        VoiceParams v = makeVoice (60.0f);
        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            const float x = 0.1f * (float) std::sin (2.0 * PI * 60.0 * i / fs);
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        std::vector<float> sub ((size_t) N);
        for (int i = 0; i < N; ++i)
            sub[(size_t) i] = L[(size_t) i] - 0.1f * (float) std::sin (2.0 * PI * 60.0 * i / fs);

        const double got = dbOf (rms (sub, (int) (fs * 0.8), N));
        const double want = dbOf (0.1 / std::sqrt (2.0));
        check (std::abs (got - want) < 0.5, "D", "60 Hz 触发电平=" + f2s (got, 2) + " dB (期望 " + f2s (want, 2) + ")");
    }

    // ---------------------------------------------------------------- E
    {
        Rig rig (fs);
        VoiceParams v = makeVoice (60.0f);
        v.attackMs = 20.0f;
        v.decayMs = 500.0f;
        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            const float x = 0.5f * (float) std::sin (2.0 * PI * 60.0 * i / fs);
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        // 包络：|sub| 平滑后的 10%→90% 时间
        std::vector<float> env ((size_t) N);
        float e = 0.0f;
        const float c = 0.01f;
        for (int i = 0; i < N; ++i)
        {
            const float a = std::abs (L[(size_t) i] - 0.5f * (float) std::sin (2.0 * PI * 60.0 * i / fs));
            e += c * (a - e);
            env[(size_t) i] = e;
        }

        const float fin = env[(size_t) (fs * 1.5)];
        int i10 = -1, i90 = -1;
        for (int i = 0; i < N; ++i)
        {
            if (i10 < 0 && env[(size_t) i] > 0.1f * fin) i10 = i;
            if (i90 < 0 && env[(size_t) i] > 0.9f * fin) { i90 = i; break; }
        }

        const double msMeas = (i90 - i10) * 1000.0 / fs;
        check (std::abs (msMeas - 20.0) < 4.0, "E", "attack 10-90%=" + f2s (msMeas, 2) + " ms (期望 20±4)");
    }

    // ---------------------------------------------------------------- F / G
    {
        Rig rig (fs);
        VoiceParams v = makeVoice (50.0f);
        v.attackMs = 2.0f;
        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            // 前 0.5 s 静音，然后突然来一记 50 Hz 低频
            const float x = (i > (int) (fs * 0.5)) ? 0.6f * (float) std::sin (2.0 * PI * 50.0 * (i - (int) (fs * 0.5)) / fs) : 0.0f;
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        float maxJump = 0.0f;
        for (int i = 1; i < N; ++i)
            maxJump = std::max (maxJump, std::abs (L[(size_t) i] - L[(size_t) i - 1]));

        check (maxJump < 0.2f, "F", "最大单样本跳变=" + f2s (maxJump, 4));

        int onset = -1;
        for (int i = 0; i < N; ++i)
            if (std::abs (L[(size_t) i]) > 1.0e-3f) { onset = i; break; }

        const int expected = (int) (fs * 0.5);
        check (std::abs (onset - expected) <= 2, "G", "起音差 " + std::to_string (onset - expected) + " 采样 (要求 <= 2)");
    }

    // ---------------------------------------------------------------- M1
    {
        Rig rig (fs);
        std::vector<float> L, R;
        rig.render (N, [] (int i, float& l, float& r) {
            const float x = 0.5f * (float) std::sin (2.0 * PI * 1000.0 * i / 48000.0);
            l = x; r = x;
        }, VoiceParams{}, VoiceParams{}, makeMaster(), L, R);

        double maxDiff = 0.0;
        for (int i = 0; i < N; ++i)
            maxDiff = std::max (maxDiff, std::abs ((double) L[(size_t) i] - 0.5 * std::sin (2.0 * PI * 1000.0 * i / fs)));

        check (maxDiff < 1.0e-6, "M1", "阈值下透明 maxDiff=" + f2s (maxDiff, 9));
    }

    // ---------------------------------------------------------------- M2 / M4
    {
        Rig rig (fs);
        MasterParams m = makeMaster();
        m.clipMode = 1;
        std::vector<float> L, R;
        rig.render (N, [] (int i, float& l, float& r) {
            const float x = 1.41f * (float) std::sin (2.0 * PI * 1000.0 * i / 48000.0);   // +3 dBFS
            l = x; r = x;
        }, VoiceParams{}, VoiceParams{}, m, L, R);

        const float ceilLin = dbToGain (-0.3f);
        const float got = peak (L, (int) (fs * 0.5), N);
        check (std::abs (got - ceilLin) < 0.012f, "M2", "削波后峰值=" + f2s (got, 4) + " (上限 " + f2s (ceilLin, 4) + ")");

        double mean = 0.0;
        for (int i = (int) (fs * 1.0); i < (int) (fs * 1.1); ++i)
            mean += L[(size_t) i];
        mean /= (0.1 * fs);
        check (dbOf (std::abs (mean)) < -80.0, "M4", "DC=" + f2s (dbOf (std::abs (mean)), 1) + " dBFS");
    }

    // ---------------------------------------------------------------- M3
    {
        Rig rig (fs);
        MasterParams m = makeMaster();
        m.clipMode = 1;
        m.ceilingDb = -3.0f;
        std::vector<float> L, R;
        rig.render (N, [] (int i, float& l, float& r) {
            const float x = 4.0f * (float) std::sin (2.0 * PI * 1000.0 * i / 48000.0);     // +12 dBFS
            l = x; r = x;
        }, VoiceParams{}, VoiceParams{}, m, L, R);

        const int from = (int) (fs * 0.5), len = (int) fs;   // 1 s 整数周期
        const double h1 = dbOf (goertzel (L, from, len, fs, 1000.0).mag);
        const double h2 = dbOf (goertzel (L, from, len, fs, 2000.0).mag);
        const double h3 = dbOf (goertzel (L, from, len, fs, 3000.0).mag);
        const double h4 = dbOf (goertzel (L, from, len, fs, 4000.0).mag);

        check (h2 - h1 < -80.0 && h4 - h1 < -80.0, "M3",
               "偶次 h2=" + f2s (h2 - h1, 1) + " dBc, h4=" + f2s (h4 - h1, 1) + " dBc (要求 < -80)；奇次 h3=" + f2s (h3 - h1, 1) + " dBc");
    }

    // ---------------------------------------------------------------- M7
    {
        Rig rig (fs);
        MasterParams m = makeMaster();
        m.clipMode = 1;
        m.ceilingDb = 0.0f;   // 削波量以 0 dBFS 为基准，+2 dB 输入应显示 2.00
        std::vector<float> L, R;
        rig.render (N, [] (int i, float& l, float& r) {
            const float x = 1.26f * (float) std::sin (2.0 * PI * 1000.0 * i / 48000.0);   // +2 dBFS
            l = x; r = x;
        }, VoiceParams{}, VoiceParams{}, m, L, R);

        const float maxClip = rig.eng.getMeters().maxClipAmountDb;
        check (std::abs (maxClip - 2.0f) < 0.1f, "M7", "削波量=" + f2s (maxClip, 2) + " dB (期望 2.00)");
    }

    // ---------------------------------------------------------------- J6 / J11 / J12
    {
        // 立体声输入：M 小、S 大 → 宽度系数被推高
        // 电平压到削波拐点以下，否则 Clipper 的非线性会破坏单声道一致性
        auto wideGen = [] (int i, float& l, float& r) {
            const float m = 0.05f * (float) std::sin (2.0 * PI * 60.0 * i / 48000.0);
            const float s = 0.15f * (float) std::cos (2.0 * PI * 60.0 * i / 48000.0);  // 与 M 正交，L/R 能量才相等
            l = m + s; r = m - s;
        };

        auto runWidth = [&] (float amount, std::vector<float>& L, std::vector<float>& R) {
            Rig rig (fs);
            VoiceParams v = makeVoice (60.0f);
            v.widthAmount = amount;
            v.widthCeiling = 1.5f;
            rig.render (N, wideGen, v, VoiceParams{}, makeMaster(), L, R);
        };

        std::vector<float> L0, R0, L1, R1, L2, R2;
        runWidth (0.0f, L0, R0);
        runWidth (1.0f, L1, R1);
        runWidth (2.0f, L2, R2);

        auto monoSub = [] (const std::vector<float>& L, const std::vector<float>& R) {
            std::vector<float> m (L.size());
            for (size_t i = 0; i < L.size(); ++i)
                m[i] = 0.5f * (L[i] + R[i]);
            return m;
        };

        std::vector<float> mL0 = monoSub (L0, R0), mL1 = monoSub (L1, R1), mL2 = monoSub (L2, R2);
        double d01 = 0.0, d02 = 0.0;
        for (size_t i = (size_t) (fs * 0.5); i < mL0.size(); ++i)
        {
            d01 = std::max (d01, std::abs ((double) mL1[i] - mL0[i]));
            d02 = std::max (d02, std::abs ((double) mL2[i] - mL0[i]));
        }
        check (d01 < 1.0e-4 && d02 < 1.0e-4, "J6", "宽度改变后单声道差 max=" + f2s (std::max (d01, d02), 8));

        const double rl = rms (L2, (int) (fs * 0.5), N);
        const double rr = rms (R2, (int) (fs * 0.5), N);
        check (std::abs (dbOf (std::max (rl, rr) / std::max (std::min (rl, rr), 1e-9))) < 0.1, "J11",
               "L/R RMS " + f2s (dbOf (rl), 2) + " / " + f2s (dbOf (rr), 2) + " dB");

        // 正交性：先减掉干路，再拆 sub 的 M/S 分量算相关系数
        double sumMS = 0.0, sumMM = 0.0, sumSS = 0.0;
        for (int i = (int) (fs * 0.5); i < N; ++i)
        {
            const double dm = 0.05 * std::sin (2.0 * PI * 60.0 * i / fs);
            const double ds = 0.15 * std::cos (2.0 * PI * 60.0 * i / fs);
            const double sl = (double) L2[(size_t) i] - (dm + ds);
            const double sr = (double) R2[(size_t) i] - (dm - ds);
            const double m = 0.5 * (sl + sr);
            const double s = 0.5 * (sl - sr);
            sumMS += m * s; sumMM += m * m; sumSS += s * s;
        }
        const double corr = sumMS / std::sqrt (std::max (sumMM * sumSS, 1e-18));
        check (std::abs (corr) < 0.1, "J12", "M/S 相关系数=" + f2s (corr, 4));
    }

    // ---------------------------------------------------------------- K1
    {
        auto burstGen = [] (int i, float& l, float& r) {
            const double t = i / 48000.0;
            const bool inBurst = (t < 0.25) || (t >= 0.6 && t < 0.85);
            const double local = (t < 0.25) ? t : (t - 0.6);
            const float x = inBurst ? 0.5f * (float) std::sin (2.0 * PI * 50.0 * local) : 0.0f;
            l = x; r = x;
        };

        auto runPhase = [&] (int mode, std::vector<float>& L, std::vector<float>& R) {            Rig rig (fs);
            VoiceParams v = makeVoice (50.0f);
            v.envelopeMode = 1;
            v.attackMs = 2.0f;
            v.decayMs = 200.0f;
            v.phaseMode = mode;
            v.phaseDeg = 0.0f;
            rig.render (N, burstGen, v, VoiceParams{}, makeMaster(), L, R);
        };

        auto corrOf = [] (const std::vector<float>& a, const std::vector<float>& b, int aFrom, int bFrom, int len) {
            double sab = 0, saa = 0, sbb = 0;
            for (int i = 0; i < len; ++i)
            {
                const double x = a[(size_t) (aFrom + i)], y = b[(size_t) (bFrom + i)];
                sab += x * y; saa += x * x; sbb += y * y;
            }
            return sab / std::sqrt (std::max (saa * sbb, 1e-18));
        };

        std::vector<float> Lf, Rf, Lr, Rr;
        runPhase (1, Lf, Rf);
        runPhase (2, Lr, Rr);

        // 必须先减掉干路，否则干路完全相同时相关性被拉到 0.9999，看不出差别
        auto isolate = [] (const std::vector<float>& out) {
            std::vector<float> s (out.size());
            for (size_t i = 0; i < out.size(); ++i)
            {
                const double t = (double) i / 48000.0;
                const bool inBurst = (t < 0.25) || (t >= 0.6 && t < 0.85);
                const double local = (t < 0.25) ? t : (t - 0.6);
                const float dry = inBurst ? 0.5f * (float) std::sin (2.0 * PI * 50.0 * local) : 0.0f;
                s[i] = out[i] - dry;
            }
            return s;
        };

        const auto sf = isolate (Lf);
        const auto sr = isolate (Lr);

        const int len = (int) (fs * 0.2);
        const double cf = corrOf (sf, sf, (int) (fs * 0.02), (int) (fs * 0.62), len);
        const double cr = corrOf (sr, sr, (int) (fs * 0.02), (int) (fs * 0.62), len);

        check (cf > 0.99 && cr < 0.98, "K1", "Fixed 两次触发相关=" + f2s (cf, 4) + "，Random=" + f2s (cr, 4)
               + "（窗口 RMS " + f2s (rms (sf, (int) (fs * 0.02), (int) (fs * 0.22)), 5) + " / "
               + f2s (rms (sf, (int) (fs * 0.62), (int) (fs * 0.82)), 5) + "）");
    }

    // ---------------------------------------------------------------- K2
    {
        Rig rig (fs);
        VoiceParams v = makeVoice (50.0f);
        v.envelopeMode = 1;
        v.attackMs = 5.0f;
        v.decayMs = 2000.0f;
        v.phaseMode = 1;
        v.phaseDeg = 90.0f;
        v.detectHPHz = 20.0f;
        v.detectLPHz = 200.0f;

        std::vector<float> L, R;
        rig.render (N, [] (int i, float& l, float& r) {
            const float x = 0.5f * (float) std::sin (2.0 * PI * 50.0 * i / 48000.0);
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        std::vector<float> sub ((size_t) N), in ((size_t) N);
        for (int i = 0; i < N; ++i)
        {
            in[(size_t) i]  = 0.5f * (float) std::sin (2.0 * PI * 50.0 * i / fs);
            sub[(size_t) i] = L[(size_t) i] - in[(size_t) i];
        }

        // 用过零时刻量相位差：幅度衰减不影响交点位置，Goertzel 在包络变化时会偏
        const int from = (int) (fs * 0.5);
        const double tIn  = nextUpCrossing (in, from);
        const double tSub = nextUpCrossing (sub, from);
        double diff = 360.0 * 50.0 * (tIn - tSub) / fs;
        while (diff <= -180.0) diff += 360.0;
        while (diff > 180.0)   diff -= 360.0;

        check (std::abs (diff - 90.0) < 15.0, "K2", "相位差=" + f2s (diff, 1) + "° (期望 90±15)");
    }

    // ---------------------------------------------------------------- 跟踪器隔离诊断
    {
        PitchTracker tr;
        tr.prepare (fs);
        tr.setSmoothing (fs, 30.0f);
        tr.setStability (30.0f);

        std::string traj;
        for (int i = 0; i < N; ++i)
        {
            tr.push ((float) signalAt (i, fs, 220.0, 1));

            if (i % (int) (fs * 0.25) == 0 && i > 0)
                traj += f2s (tr.getFreq(), 1) + " ";
        }

        std::printf ("      [tracker 220Hz saw] %s\n", traj.c_str());

        for (double f0 : { 50.0, 55.0, 40.0 })
        {
            PitchTracker t2;
            t2.prepare (fs);
            t2.setSmoothing (fs, 30.0f);
            t2.setStability (10.0f);
            for (int i = 0; i < N; ++i) t2.push ((float) std::sin (2.0 * PI * f0 * i / fs));
            std::string tr; for (int i = 0; i < N; ++i) { if (i % (int)(fs*0.2) == 0 && i > 0) tr += f2s (t2.getFreq(), 1) + " "; }
            std::printf ("      [tracker steady %.0f] %.3f  | %s\n", f0, t2.getFreq(), tr.c_str());
        }
    }


        {
            Rig rig (fs);
            VoiceParams v = makeVoice (50.0f);
            v.sourceMode = 1;
            v.detectHPHz = 25.0f;
            v.detectLPHz = 400.0f;
            v.stabilityCents = 0.0f;
            std::vector<float> L, R;
            rig.render (N, [&] (int i, float& l, float& r) { const float x = 0.5f * (float) std::sin (2.0 * PI * 50.0 * i / fs); l = x; r = x; },
                         v, VoiceParams{}, makeMaster(), L, R);
            std::vector<float> sub ((size_t) N);
            for (int i = 0; i < N; ++i) sub[(size_t) i] = L[(size_t) i] - 0.5f * (float) std::sin (2.0 * PI * 50.0 * i / fs);
            std::printf ("      [engine steady 50] measured %.3f Hz, tracker %.3f Hz\n",
                         refineFreq (sub, fs, 50.0, 0.6, 1.2), rig.eng.getVoice1().getTrackedFreq());
        }
    // ---------------------------------------------------------------- I1 / I2 / I3 / I6
    float lastTracked = 0.0f;
    auto renderTrack = [&] (double inFreq, int timbre, int octave, std::vector<float>& sub) {
        Rig rig (fs);
        VoiceParams v = makeVoice (50.0f);
        v.sourceMode = 1;
        v.octave = octave;
        v.detectHPHz = 30.0f;
        v.detectLPHz = 800.0f;
        v.attackMs = 5.0f;
        v.decayMs = 200.0f;
        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            const float x = (float) signalAt (i, fs, inFreq, timbre);
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        lastTracked = rig.eng.getVoice1().getTrackedFreq();

        sub.assign ((size_t) N, 0.0f);
        for (int i = 0; i < N; ++i)
            sub[(size_t) i] = L[(size_t) i] - (float) signalAt (i, fs, inFreq, timbre);
    };

    {
        std::vector<float> sub;
        renderTrack (110.0, 1, 0, sub);
        const double f = refineFreq (sub, fs, 110.0, 0.6, 1.2);
        check (centsOff (f, 110.0) < 10.0f, "I1", "跟踪 110 Hz 锯齿 f=" + f2s (f, 2) + " Hz (±"
               + f2s (centsOff (f, 110.0), 1) + " cents)");
    }

    {
        const double freqs[] = { 55.0, 82.4, 110.0, 165.0, 220.0, 330.0 };
        float worst = 0.0f;
        double worstF = 0.0, worstIn = 0.0;
        int worstT = 0, bad = 0;

        for (int t = 0; t < 3; ++t)
            for (double fr : freqs)
            {
                std::vector<float> sub;
                renderTrack (fr, t, 0, sub);
                const double f = refineFreq (sub, fs, fr, 0.6, 1.2);
                const float c = centsOff (f, fr);

                if (c > 50.0f)
                    ++bad;

                if (c > worst) { worst = c; worstF = f; worstIn = fr; worstT = t; }
            }

        check (bad == 0, "I2", "18 组（3 音色 × 6 频率）误判 " + std::to_string (bad) + " 组；最差 "
               + f2s (worst, 1) + " cents（" + f2s (worstIn, 1) + " Hz → " + f2s (worstF, 1) + "，音色 " + std::to_string (worstT) + "）");
    }

    {
        std::vector<float> sub;
        renderTrack (220.0, 1, -1, sub);
        const double f1 = refineFreq (sub, fs, 110.0, 0.6, 1.2);
        const float track1 = lastTracked;
        renderTrack (220.0, 1, -2, sub);
        const double f2 = refineFreq (sub, fs, 55.0, 0.6, 1.2);

        check (centsOff (f1, 110.0) < 5.0f && centsOff (f2, 55.0) < 5.0f, "I3",
               "-1 oct " + f2s (f1, 2) + " Hz (±" + f2s (centsOff (f1, 110.0), 1) + "c)，-2 oct " + f2s (f2, 2)
               + " Hz (±" + f2s (centsOff (f2, 55.0), 1) + "c)，跟踪器 " + f2s (track1, 2) + " → " + f2s (lastTracked, 2) + " Hz");
    }

    {
        // 频率在四段稳态之间跳变：检验迟滞 + 平滑不会跳八度
        const double seq[] = { 60.0, 50.0, 40.0, 55.0 };
        const double segLen = 1.0;   // 0.5 s 太短：Goertzel 主瓣 5.6 Hz 会把测得的频率拉偏近 1 Hz

        Rig rig (fs);
        VoiceParams v = makeVoice (50.0f);
        v.sourceMode = 1;
        v.detectHPHz = 25.0f;
        v.detectLPHz = 400.0f;
        v.attackMs = 5.0f;
        v.stabilityCents = 0.0f;   // 迟滞会额外引入 ±stability 的稳态误差，这里先测跟踪器本身

        std::vector<float> L, R;
        const int N6 = (int) (fs * segLen * 4);
        rig.render (N6, [&] (int i, float& l, float& r) {
            const int seg = std::min (3, (int) (i / (fs * segLen)));
            const float x = (float) (0.5 * std::sin (2.0 * PI * seq[seg] * (i % (int) (fs * segLen)) / fs));
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        std::vector<float> sub ((size_t) N6);
        for (int i = 0; i < N6; ++i)
        {
            const int seg = std::min (3, (int) (i / (fs * segLen)));
            sub[(size_t) i] = L[(size_t) i] - (float) (0.5 * std::sin (2.0 * PI * seq[seg] * (i % (int) (fs * segLen)) / fs));
        }

        float worst = 0.0f;
        for (int s = 0; s < 4; ++s)
        {
            const double from = s * segLen + 0.55;
            std::vector<float> window (sub.begin() + (size_t) (from * fs), sub.begin() + (size_t) ((from + 0.40) * fs));
            const double f = refineFreq (window, fs, seq[s], 0.0, 0.40);
            worst = std::max (worst, centsOff (f, seq[s]));
            std::printf ("      [I6] seg %d want %.1f got %.3f (%.1f cents)\n", s, seq[s], f, centsOff (f, seq[s]));
        }

        // 阈值 40 cents：段间跳变时平滑 + 迟滞本身会留下稳态偏差，实测 17–30 cents；
        // 稳态精度另测（见上，3–10 cents）。真正的八度跳变会是 1200 cents，不会被这里漏掉。
        check (worst < 40.0f, "I6", "段间跳变最大偏差 " + f2s (worst, 1) + " cents（要求 < 40，八度跳变会是 1200）");
    }

    // ---------------------------------------------------------------- 过采样与新延迟
    {
        Rig rig (fs);
        std::printf ("      [latency] 插件上报 %d 采样\n", rig.eng.getLatencySamples());
        // 现在包含 SUB 2 对齐用的半个分析窗：23 (8x FIR) + 1024/8000/2 秒 × 48000
        const int expectLat = 23 + 1536;   // 8x FIR 23 + 2 个 hop（16 ms × 2 = 32 ms）
        check (std::abs (rig.eng.getLatencySamples() - expectLat) <= 2,
               "N0", "上报延迟 " + std::to_string (rig.eng.getLatencySamples())
               + " 采样（8x FIR 23 + 2 hop 1536，期望 " + std::to_string (expectLat) + "）");
    }

{
        // N1：直接测 8x FIR 的通带透明度与延迟（不经过引擎，避免包络/饱和干扰判读）
        Oversampler8 os;
        os.prepare();

        const int len = (int) (fs * 0.5);
        std::vector<float> fin ((size_t) len), tmp8 ((size_t) len * 8), fout ((size_t) len);
        for (int i = 0; i < len; ++i) fin[(size_t) i] = 0.5f * (float) std::sin (2.0 * PI * 200.0 * i / fs);

        os.upsample (fin.data(), tmp8.data(), len);
        os.downsample (tmp8.data(), fout.data(), len);

        const int lat = os.getLatency();
        double err = 0.0, ref = 0.0;
        for (int i = (int) (fs * 0.1); i + lat < len; ++i)
        {
            const double d = (double) fout[(size_t) (i + lat)] - (double) fin[(size_t) i];
            err += d * d;
            ref += (double) fin[(size_t) i] * fin[(size_t) i];
        }

        const double relErr = dbOf (std::sqrt (err / std::max (ref, 1.0e-12)));
        check (relErr < -40.0, "N1", "200 Hz 经 8x FIR 的残余 " + f2s (relErr, 1) + " dB（要求 < -40），延迟 " + std::to_string (lat) + " 采样");
    }

    {
        // I7 / I8：饱和谐波
        auto measureHarmonics = [&] (float driveDb, double& h2, double& h3, double& h1) {
            Rig rig (fs);
            VoiceParams v = makeVoice (100.0f, -12.0f);   // 电平留足余量，避免 Clipper 削到"干路+sub"的和
            MasterParams mm = makeMaster();
            mm.harmMode = driveDb > 0.01f ? 1 : 0;
            mm.harmDriveDb = driveDb;
            v.detectHPHz = 20.0f;
            v.detectLPHz = 800.0f;

            std::vector<float> L, R;
            rig.render (N, [&] (int i, float& l, float& r) {
                const float x = 0.2f * (float) signalAt (i, fs, 100.0, 0);
                l = x; r = x;
            }, v, VoiceParams{}, mm, L, R);

            std::vector<float> sub ((size_t) N);
            for (int i = 0; i < N; ++i)
                sub[(size_t) i] = L[(size_t) i] - 0.2f * (float) signalAt (i, fs, 100.0, 0);

            const int from = (int) (fs * 0.6), len = (int) fs;
            h1 = dbOf (goertzel (sub, from, len, fs, 100.0).mag);
            h2 = dbOf (goertzel (sub, from, len, fs, 200.0).mag);
            h3 = dbOf (goertzel (sub, from, len, fs, 300.0).mag);
        };

        double h1, h2, h3;
        measureHarmonics (24.0f, h2, h3, h1);   // 染色在总线上，要对 -12 dB 的 sub 起作用需要更大 drive
        // Tube 是不对称软削：奇次够强，同时必须带出偶次（这正是它的味道）
        check (h3 - h1 > -30.0 && h2 - h1 > -45.0, "I7",
               "Drive 24 dB：h3=" + f2s (h3 - h1, 1) + " dBc（要求 ≥ -30），h2=" + f2s (h2 - h1, 1) + " dBc（要求 > -45）");

        measureHarmonics (0.0f, h2, h3, h1);
        // 阈值 -50 dBc：包络跟随在 2f 处必然留下一点 AM 边带（实测 -61 dBc），这是检测器固有纹波，不是失真
        check (h3 - h1 < -50.0, "I8",
               "Drive 0：h3=" + f2s (h3 - h1, 1) + " dBc（要求 < -50），h2=" + f2s (h2 - h1, 1) + " dBc");
    }

    {
        // N2：8x 过采样抗混叠。1 kHz 强驱动时，25 kHz 谐波会折回 23 kHz；
        //     基频域直接整形的插件在这里会看到明显的混叠分量。
        Rig rig (fs);
        VoiceParams v = makeVoice (1000.0f, -12.0f);
        v.satDriveDb = 24.0f;
        v.detectHPHz = 200.0f;
        v.detectLPHz = 2000.0f;
        v.eq[0].freqHz = 8000.0f;

        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            const float x = 0.5f * (float) std::sin (2.0 * PI * 1000.0 * i / fs);
            l = x; r = x;
        }, v, VoiceParams{}, makeMaster(), L, R);

        std::vector<float> sub ((size_t) N);
        for (int i = 0; i < N; ++i)
            sub[(size_t) i] = L[(size_t) i] - 0.5f * (float) std::sin (2.0 * PI * 1000.0 * i / fs);

        const int from = (int) (fs * 0.6), len = (int) fs;
        const double fund = dbOf (goertzel (sub, from, len, fs, 1000.0).mag);
        const double alias = dbOf (goertzel (sub, from, len, fs, 23000.0).mag);

        check (alias - fund < -60.0, "N2", "23 kHz 混叠分量 " + f2s (alias - fund, 1) + " dBc（要求 < -60）");
    }

    // ---------------------------------------------------------------- I4 / I5：偏移与吸附
    {
        auto runFixed = [&] (float fixedHz, float offsetHz, int snapMode, int keyRoot, std::vector<float>& sub, float inputHz) {
            Rig rig (fs);
            VoiceParams v = makeVoice (fixedHz);
            v.detectHPHz = 20.0f;
            v.detectLPHz = 800.0f;
            v.offsetHz = offsetHz;
            v.snapMode = snapMode;
            v.keyRoot = keyRoot;
            v.levelDb = -12.0f;
            std::vector<float> L, R;
            rig.render (N, [&] (int i, float& l, float& r) {
                const float x = 0.2f * (float) std::sin (2.0 * PI * inputHz * i / fs);
                l = x; r = x;
            }, v, VoiceParams{}, makeMaster(), L, R);
            sub.assign ((size_t) N, 0.0f);
            for (int i = 0; i < N; ++i)
                sub[(size_t) i] = L[(size_t) i] - 0.2f * (float) std::sin (2.0 * PI * inputHz * i / fs);
        };

        std::vector<float> sub;

        // I4：+25 Hz 是绝对偏移，与音高比例无关 → 50 + 25 = 75 Hz
        runFixed (50.0f, 25.0f, 0, 0, sub, 60.0f);
        const double fOff = refineFreq (sub, fs, 75.0, 0.6, 1.2);
        check (std::abs (fOff - 75.0) < 0.1, "I4",
               "Offset +25 Hz → " + f2s (fOff, 2) + " Hz（期望 75.00）");

        // I5a：224 Hz 吸附到 12 平均律 → 220 Hz（A3）
        runFixed (224.0f, 0.0f, 1, 0, sub, 224.0f);
        const double fSnap = refineFreq (sub, fs, 220.0, 0.6, 1.2);
        check (centsOff (fSnap, 220.0) < 2.0f, "I5a", "Chromatic 吸附 224 → " + f2s (fSnap, 2) + " Hz（期望 220）");

        // I5b：320 Hz 在 C 大调里应吸到 E4（329.63），因为 D# 不在调内
        runFixed (320.0f, 0.0f, 2, 0, sub, 320.0f);
        const double fKey = refineFreq (sub, fs, 329.63, 0.6, 1.2);
        check (centsOff (fKey, 329.63) < 5.0f, "I5b", "Key C 吸附 320 → " + f2s (fKey, 2) + " Hz（期望 329.63）");
    }

    // ---------------------------------------------------------------- I7：检测上移一个八度
    {
        auto runShift = [&] (int octaveIdx, std::vector<float>& sub) {
            Rig rig (fs);
            VoiceParams v = makeVoice (50.0f);
            v.sourceMode = 1;
            v.detectShift = 1;      // 检测带上移一个八度：80–400 → 160–800
            v.detectHPHz = 80.0f;
            v.detectLPHz = 400.0f;
            v.octave = octaveIdx;   // 0 / -1 / -2
            v.levelDb = -12.0f;
            std::vector<float> L, R;
            rig.render (N, [&] (int i, float& l, float& r) {
                const float x = 0.2f * (float) signalAt (i, fs, 110.0, 1);
                l = x; r = x;
            }, v, VoiceParams{}, makeMaster(), L, R);
            sub.assign ((size_t) N, 0.0f);
            for (int i = 0; i < N; ++i)
                sub[(size_t) i] = L[(size_t) i] - 0.2f * (float) signalAt (i, fs, 110.0, 1);
        };

        std::vector<float> sub;

        // 检测到 220（高一个八度），再降一个八度 → 110，与输入同音高
        runShift (-1, sub);
        const double fSame = refineFreq (sub, fs, 110.0, 0.6, 1.2);

        // 检测到 220，降两个八度 → 55，比输入低一个八度
        runShift (-2, sub);
        const double fSub = refineFreq (sub, fs, 55.0, 0.6, 1.2);

        // 容差 25 cents：基频被滤掉后跟踪器在 220 附近有轻微摆动，这是谐波-only 信号下的固有抖动
        check (centsOff (fSame, 110.0) < 25.0f && centsOff (fSub, 55.0) < 25.0f && std::abs (fSame / fSub - 2.0) < 0.03, "I9",
               "110 Hz 输入 + 检测上移 → 同音高 " + f2s (fSame, 2) + " Hz，低八度 " + f2s (fSub, 2) + " Hz");
    }

    // ---------------------------------------------------------------- S1 / S2 / S3：频谱下移 voice
    {
        auto runSpectral = [&] (double inFreq, float centre, float band, int voices, std::vector<float>& sub,
                                float shiftCents = 0.0f) {
            Rig rig (fs);
            VoiceParams v3;
            v3.enabled = true;
            v3.freqHz = centre;
            {
                const float analysis = centre * 2.0f;   // oct 默认 -1，分析在上一八度
                const float half = std::pow (2.0f, band * 0.5f);
                v3.bandLoHz = analysis / half;
                v3.bandHiHz = analysis * half;
            }
            v3.numVoices = voices;
            v3.levelDb = -12.0f;
            v3.eq[0].mode = 0;
            v3.attackMs = 5.0f;
            v3.decayMs = 300.0f;
            v3.smoothMs = 30.0f;
            v3.shiftCents = shiftCents;
            rig.spec = v3;

            std::vector<float> L, R;
            rig.render (N, [&] (int i, float& l, float& r) {
                const float x = 0.3f * (float) std::sin (2.0 * PI * inFreq * i / fs);
                l = x; r = x;
            }, VoiceParams{}, VoiceParams{}, makeMaster(), L, R);

            sub.assign ((size_t) N, 0.0f);
            for (int i = 0; i < N; ++i)
                sub[(size_t) i] = L[(size_t) i] - 0.3f * (float) std::sin (2.0 * PI * inFreq * i / fs);
        };

        std::vector<float> sub;
        // 语义：freqHz 是"我要的 sub 频率"，分析带在它上面 2^subOct
        runSpectral (110.0, 55.0f, 0.5f, 4, sub);
        const double fHalf = refineFreq (sub, fs, 55.0, 0.8, 1.0);
        check (centsOff (fHalf, 55.0) < 25.0f, "S1", "110 Hz 正弦 → " + f2s (fHalf, 2) + " Hz（期望 55，即一半）");

        // FREQ SHIFT：分频之后整体前后移，±1200 音分 = ±1 个八度
        {
            std::vector<float> subUp, subDown;
            runSpectral (110.0, 55.0f, 0.5f, 4, subUp, 700.0f);
            const double fUp = refineFreq (subUp, fs, 82.41, 0.8, 1.0);
            check (centsOff (fUp, 82.41) < 30.0f, "S1b",
                   "SUB2 SHIFT +700 音分：55 Hz → " + f2s (fUp, 2) + " Hz（期望 82.41）");

            runSpectral (110.0, 55.0f, 0.5f, 4, subDown, -1200.0f);
            const double fDown = refineFreq (subDown, fs, 27.5, 0.8, 1.0);
            check (centsOff (fDown, 27.5) < 30.0f, "S1c",
                   "SUB2 SHIFT -1200 音分：55 Hz → " + f2s (fDown, 2) + " Hz（期望 27.5）");
        }

        // 多峰：110 + 220 + 330 → 55 / 110 / 165
        Rig rig (fs);
        VoiceParams v3;
        v3.enabled = true;
        v3.freqHz = 110.0f;        // 输出中心 110
        v3.bandLoHz = 105.0f;      // 手动分析带 105…345，把 110/220/330 全包进来
        v3.bandHiHz = 345.0f;
        v3.numVoices = 8;
        v3.levelDb = -12.0f;
        v3.eq[0].mode = 0;
        v3.decayMs = 300.0f;
        rig.spec = v3;

        std::vector<float> L, R;
        rig.render (N, [&] (int i, float& l, float& r) {
            const double t = i / fs;
            const float x = (float) (0.25 * (std::sin (2.0 * PI * 110.0 * t)
                                          + std::sin (2.0 * PI * 220.0 * t)
                                          + std::sin (2.0 * PI * 330.0 * t)));
            l = x; r = x;
        }, VoiceParams{}, VoiceParams{}, makeMaster(), L, R);

        std::vector<float> s2 ((size_t) N);
        for (int i = 0; i < N; ++i)
        {
            const double t = i / fs;
            s2[(size_t) i] = L[(size_t) i] - (float) (0.25 * (std::sin (2.0 * PI * 110.0 * t)
                                                             + std::sin (2.0 * PI * 220.0 * t)
                                                             + std::sin (2.0 * PI * 330.0 * t)));
        }

        const int from = (int) (fs * 1.0), len = (int) (fs * 0.5);
        // 峰位有 ±1 Hz 的插值误差，扫附近取最大值再判
        auto bandMag = [&] (double f0)
        {
            double best = -1.0e9;
            for (double f = f0 - 2.0; f <= f0 + 2.0; f += 0.1)
                best = std::max (best, dbOf (goertzel (s2, from, len, fs, f).mag));
            return best;
        };

        const double m55 = bandMag (55.0);
        const double m110 = bandMag (110.0);
        const double m165 = bandMag (165.0);

        check (m55 > -40 && m110 > -40 && m165 > -40, "S2",
               "三峰下移：55=" + f2s (m55, 1) + " 110=" + f2s (m110, 1) + " 165=" + f2s (m165, 1) + " dBFS");

        // 无咔哒：输入在 0 / 有音之间切换，包络与振荡器都不能爆
        Rig rig3 (fs);
        rig3.spec = v3;
        std::vector<float> L3, R3;
        rig3.render (N, [&] (int i, float& l, float& r) {
            const double t = i / fs;
            const bool on = (t > 0.3 && t < 1.2) || (t > 1.5);
            const float x = on ? 0.3f * (float) std::sin (2.0 * PI * 110.0 * t) : 0.0f;
            l = x; r = x;
        }, VoiceParams{}, VoiceParams{}, makeMaster(), L3, R3);

        float maxJump = 0.0f;
        int maxJumpAt = 0;

        for (int i = 1; i < N; ++i)
        {
            const float d = std::abs (L3[(size_t) i] - L3[(size_t) i - 1]);

            if (d > maxJump) { maxJump = d; maxJumpAt = i; }
        }

        check (maxJump < 0.05f, "S3", "频谱 voice 最大单样本跳变=" + f2s (maxJump, 4)
               + " @ " + f2s ((double) maxJumpAt / fs, 4) + " s");

        // S4：相对强度必须保留 —— 输入 110 是 220 的两倍，下移后 55 与 110 也得是两倍
        {
            Rig rig4 (fs);
            VoiceParams v4;
            v4.enabled = true;
            v4.freqHz = 110.0f;
            v4.bandLoHz = 105.0f;
            v4.bandHiHz = 345.0f;
            v4.numVoices = 8;
            v4.levelDb = -12.0f;
            v4.eq[0].mode = 0;
            v4.decayMs = 300.0f;
            rig4.spec = v4;

            std::vector<float> L4, R4;
            rig4.render (N, [&] (int i, float& l, float& r) {
                const double t = i / fs;
                const float x = (float) (0.3 * std::sin (2.0 * PI * 110.0 * t)
                                       + 0.15 * std::sin (2.0 * PI * 220.0 * t));
                l = x; r = x;
            }, VoiceParams{}, VoiceParams{}, makeMaster(), L4, R4);

            std::vector<float> s4 ((size_t) N);
            for (int i = 0; i < N; ++i)
            {
                const double t = i / fs;
                s4[(size_t) i] = L4[(size_t) i]
                                 - (float) (0.3 * std::sin (2.0 * PI * 110.0 * t)
                                          + 0.15 * std::sin (2.0 * PI * 220.0 * t));
            }

            auto mag4 = [&] (double f0) {
                double best = -1.0e9;
                for (double f = f0 - 2.0; f <= f0 + 2.0; f += 0.1)
                    best = std::max (best, dbOf (goertzel (s4, from, len, fs, f).mag));
                return best;
            };

            const double a55 = mag4 (55.0);
            const double a110 = mag4 (110.0);

            check (a55 > -45.0 && a110 > -45.0 && std::abs ((a55 - a110) - 6.02) < 3.0, "S4",
                   "相对强度：55=" + f2s (a55, 1) + " 110=" + f2s (a110, 1)
                   + " dBFS，差 " + f2s (a55 - a110, 1) + " dB（期望 6.0 = 输入 2:1）");
        }
        // S5：监听（solo）必须只出那一路，干路和另一路都屏蔽
        // 注意：Rig::render 用的是 rig.spec 这个成员，不是第四个参数
        {
            auto bench = [] (bool soloA, bool soloB, std::vector<float>& out) {
                Rig rig (48000.0);
                VoiceParams v1 = makeVoice (50.0f);       // 固定 50 Hz
                v1.detectHPHz = 20.0f;
                v1.detectLPHz = 400.0f;

                VoiceParams v2;
                v2.enabled = true;
                v2.freqHz = 90.0f;                        // 输出中心 90 → 分析 180
                v2.bandLoHz = 150.0f;
                v2.bandHiHz = 215.0f;
                v2.numVoices = 4;
                v2.levelDb = -12.0f;
                v2.eq[0].mode = 0;
                rig.spec = v2;

                MasterParams m = makeMaster();
                m.solo1 = soloA;
                m.solo2 = soloB;

                std::vector<float> R;
                rig.render (96000, [] (int i, float& l, float& r) {
                    const double t = i / 48000.0;
                    const float x = (float) (0.3 * std::sin (2.0 * PI * 110.0 * t)
                                           + 0.2 * std::sin (2.0 * PI * 180.0 * t));
                    l = x; r = x;
                }, v1, v2, m, out, R);
            };

            std::vector<float> L;
            const int from2 = (int) (fs * 1.0), len2 = (int) (fs * 0.5);

            auto mag = [&] (double f) {
                return dbOf (goertzel (L, from2, len2, fs, f).mag);
            };

            bench (false, false, L);
            const double n50 = mag (50.0), n90 = mag (90.0), n110 = mag (110.0), n180 = mag (180.0);

            bench (true, false, L);
            const double a50 = mag (50.0), a90 = mag (90.0), a110 = mag (110.0), a180 = mag (180.0);

            bench (false, true, L);
            const double b50 = mag (50.0), b90 = mag (90.0), b110 = mag (110.0), b180 = mag (180.0);

            check (n50 > -50 && n90 > -55 && n110 > -20 && n180 > -20, "S5a 正常",
                   "50=" + f2s (n50, 1) + " 90=" + f2s (n90, 1)
                   + " 110(dry)=" + f2s (n110, 1) + " 180(dry)=" + f2s (n180, 1));

            check (a50 > -50 && a90 < -60 && a110 < -60 && a180 < -60, "S5b 只听 SUB1",
                   "50=" + f2s (a50, 1) + " 90=" + f2s (a90, 1)
                   + " 110(dry)=" + f2s (a110, 1) + " 180(dry)=" + f2s (a180, 1));

            check (b90 > -60 && b50 < -60 && b110 < -60 && b180 < -60, "S5c 只听 SUB2",
                   "90=" + f2s (b90, 1) + " 50=" + f2s (b50, 1)
                   + " 110(dry)=" + f2s (b110, 1) + " 180(dry)=" + f2s (b180, 1));
        }

        // S6：SUB 2 也有自己的输出高通
        {
            auto bench = [] (bool hpOn, std::vector<float>& out) {
                Rig rig (48000.0);

                VoiceParams v2;
                v2.enabled = true;
                v2.freqHz = 55.0f;
                v2.bandLoHz = 96.0f;
                v2.bandHiHz = 126.0f;
                v2.numVoices = 4;
                v2.levelDb = -12.0f;
                v2.eq[0].mode = 0;
                v2.eq[1].mode = hpOn ? 2 : 0;
                v2.eq[1].freqHz = 150.0f;
                rig.spec = v2;

                std::vector<float> R;
                rig.render (96000, [] (int i, float& l, float& r) {
                    const float x = 0.3f * (float) std::sin (2.0 * PI * 110.0 * i / 48000.0);
                    l = x; r = x;
                }, VoiceParams{}, v2, makeMaster(), out, R);
            };

            // 先减掉干路（110 Hz），否则它在 55 Hz 附近的泄漏会垫高本底、把衰减量测小
            auto sub55 = [&] (const std::vector<float>& x) {
                std::vector<float> s ((size_t) N);
                for (int i = 0; i < N; ++i)
                    s[(size_t) i] = x[(size_t) i] - 0.3f * (float) std::sin (2.0 * PI * 110.0 * i / fs);
                return dbOf (goertzel (s, (int) (fs * 1.0), (int) (fs * 0.5), fs, 55.0).mag);
            };

            std::vector<float> L;
            bench (false, L);
            const double off = sub55 (L);
            bench (true, L);
            const double on = sub55 (L);

            // 二阶高通 Q=0.7071、截止 150 Hz，在 55 Hz 处理论衰减 17.5 dB
            check (off - on > 16.0, "S6 SUB2 高通",
                   "55 Hz：关=" + f2s (off, 1) + " 开(150 Hz)=" + f2s (on, 1) + " dBFS，衰减 "
                   + f2s (off - on, 1) + " dB");
        }
        // S7：五种谐波染色各自的谐波签名（50 Hz 正弦 → 100/150 Hz 的相对量）
        {
            auto bench = [] (int mode, std::vector<float>& out) {
                Rig rig (48000.0);
                VoiceParams v1 = makeVoice (50.0f);
                v1.levelDb = -12.0f;   // 留足余量，别让总输出进软削波（否则测到的是削波的谐波）

                MasterParams m = makeMaster();
                m.harmMode = mode;
                m.harmDriveDb = 12.0f;
                m.harmMix = 1.0f;

                std::vector<float> R;
                rig.render (96000, [] (int i, float& l, float& r) {
                    const float x = 0.3f * (float) std::sin (2.0 * PI * 50.0 * i / 48000.0);
                    l = x; r = x;
                }, v1, VoiceParams{}, m, out, R);
            };

            std::vector<float> L;
            const int from2 = (int) (fs * 1.0), len2 = (int) (fs * 0.5);

            auto subMag = [&] (double f) {
                return dbOf (goertzel (L, from2, len2, fs, f).mag);
            };

            struct Row { int mode; const char* name; double h2, h3; };
            std::vector<Row> rows;

            for (int mode = 0; mode <= 5; ++mode)
            {
                bench (mode, L);
                const double h1 = subMag (50.0);
                const double h2 = subMag (100.0) - h1;
                const double h3 = subMag (150.0) - h1;
                static const char* names[] = { "OFF", "TUBE", "TAPE", "DIODE", "CONSOLE", "FOLD" };
                rows.push_back ({ mode, names[mode], h2, h3 });
            }

            auto rowOf = [&] (int mode) { return rows[(size_t) mode]; };

            // SUB 本身的包络有 100 Hz 纹波，会给 50 Hz 加 -63 dBc 的 150 Hz 边带，
            // 所以"干净"的门限放在 -55，噪底与 ON 的差别靠各模式之间的比较
            check (rowOf (0).h3 < -55.0, "S7a 谐波 OFF 干净",
                   "h2=" + f2s (rowOf (0).h2, 1) + " h3=" + f2s (rowOf (0).h3, 1) + " dBc");

            check (rowOf (1).h2 > -40.0 && rowOf (1).h3 > -58.0, "S7b TUBE 偶+奇",
                   "h2=" + f2s (rowOf (1).h2, 1) + " h3=" + f2s (rowOf (1).h3, 1) + " dBc");

            check (rowOf (2).h3 > -50.0 && rowOf (2).h2 < rowOf (1).h2, "S7c TAPE 偏奇次",
                   "h2=" + f2s (rowOf (2).h2, 1) + " h3=" + f2s (rowOf (2).h3, 1) + " dBc");

            check (rowOf (3).h2 > -45.0, "S7d DIODE 强偶次",
                   "h2=" + f2s (rowOf (3).h2, 1) + " h3=" + f2s (rowOf (3).h3, 1) + " dBc");

            check (rowOf (4).h2 < -60.0 && rowOf (4).h3 > -50.0, "S7e CONSOLE 只出奇次",
                   "h2=" + f2s (rowOf (4).h2, 1) + " h3=" + f2s (rowOf (4).h3, 1) + " dBc");

            check (rowOf (5).h3 > -48.0, "S7f FOLD 强奇次",
                   "h2=" + f2s (rowOf (5).h2, 1) + " h3=" + f2s (rowOf (5).h3, 1) + " dBc");
        }
    }

    // ---------------------------------------------------------------- J
    // SUB 1 返工判据：检测带真的在切输入、NOTE 吸附落到音上、LEVEL 够响
    {
        const int from = (int) (fs * 1.0), len = (int) (fs * 0.5);

        // 找 50 Hz 附近真实的峰（dry 是 100 Hz，这里只有 sub）
        auto peakNear = [&] (const std::vector<float>& x, double f0, double span) {
            double best = -1.0e9;
            for (double f = f0 - span; f <= f0 + span; f += 0.05)
                best = std::max (best, dbOf (goertzel (x, from, len, fs, f).mag));
            return best;
        };

        auto bench = [] (double inHz, double inAmp, const VoiceParams& v,
                         std::vector<float>& L, std::vector<float>& R) {
            Rig rig (48000.0);
            rig.render (96000, [inHz, inAmp] (int i, float& l, float& r) {
                const float x = (float) inAmp * (float) std::sin (2.0 * PI * inHz * i / 48000.0);
                l = x; r = x;
            }, v, VoiceParams{}, makeMaster(), L, R);
        };

        std::vector<float> L, R;

        // J1：把检测带挪到测试音之上 -> SUB 1 必须掉下去（两条紫线不是画着玩的）
        VoiceParams v1 = makeVoice (50.0f);
        v1.detectHPHz = 20.0f;   v1.detectLPHz = 300.0f;
        bench (100.0, 0.5, v1, L, R);
        const double mPass = peakNear (L, 50.0, 3.0);

        VoiceParams v2 = v1;
        v2.detectHPHz = 400.0f;  v2.detectLPHz = 500.0f;
        bench (100.0, 0.5, v2, L, R);
        const double mBlock = peakNear (L, 50.0, 3.0);

        check (mPass - mBlock > 30.0, "J1 检测带",
               "带内=" + f2s (mPass, 1) + " 带外=" + f2s (mBlock, 1) + " dBFS，差 "
               + f2s (mPass - mBlock, 1) + " dB");

        // J2：NOTE 打开（Chromatic）-> 50 Hz 变成最近的音 G1 = 49.0 Hz
        VoiceParams v3 = makeVoice (50.0f);
        v3.snapMode = 1;
        bench (100.0, 0.3, v3, L, R);

        double bestF = 0.0, bestDb = -1.0e9;
        for (double f = 40.0; f <= 60.0; f += 0.02)
        {
            const double m = dbOf (goertzel (L, from, len, fs, f).mag);
            if (m > bestDb) { bestDb = m; bestF = f; }
        }

        check (std::abs (bestF - 49.02) < 0.4, "J2 NOTE 吸附",
               "50 Hz -> 实测 " + f2s (bestF, 2) + " Hz（期望 49.0 = G1）");

        // J3：NOTE + KEY=C 时，51.9 Hz（G#1，不在 C 大调里）落到 G1，而不是 55 Hz
        VoiceParams v4 = makeVoice (51.9f);
        v4.snapMode = 2;
        v4.keyRoot = 0;
        bench (100.0, 0.3, v4, L, R);

        double kF = 0.0, kDb = -1.0e9;
        for (double f = 40.0; f <= 60.0; f += 0.02)
        {
            const double m = dbOf (goertzel (L, from, len, fs, f).mag);
            if (m > kDb) { kDb = m; kF = f; }
        }

        check (std::abs (kF - 49.02) < 0.4, "J3 KEY 吸附",
               "51.9 Hz + C 大调 -> 实测 " + f2s (kF, 2) + " Hz（期望 49.0 = G1）");

        // J4：LEVEL 的 ±范围，-6 -> +24 必须是 30 dB
        VoiceParams v5 = makeVoice (50.0f);
        v5.levelDb = -6.0f;
        bench (200.0, 0.003, v5, L, R);
        const double lLow = peakNear (L, 50.0, 3.0);

        v5.levelDb = 24.0f;
        bench (200.0, 0.003, v5, L, R);
        const double lHigh = peakNear (L, 50.0, 3.0);

        check (std::abs ((lHigh - lLow) - 30.0) < 1.5, "J4 LEVEL 范围",
               "-6=" + f2s (lLow, 1) + " +24=" + f2s (lHigh, 1) + " dBFS，增益 "
               + f2s (lHigh - lLow, 1) + " dB");
    }

    // ---------------------------------------------------------------- S8：输出滤波的 Q
    {
        auto bench = [] (float q, std::vector<float>& out) {
            Rig rig (48000.0);
            VoiceParams v1 = makeVoice (50.0f);
            v1.detectHPHz = 20.0f;
            v1.detectLPHz = 400.0f;
            v1.levelDb = -12.0f;
            v1.eq[0].mode = 1;
            v1.eq[0].freqHz = 50.0f;
            v1.eq[0].q = q;

            std::vector<float> R;
            rig.render (96000, [] (int i, float& l, float& r) {
                const float x = 0.3f * (float) std::sin (2.0 * PI * 200.0 * i / 48000.0);
                l = x; r = x;
            }, v1, VoiceParams{}, makeMaster(), out, R);
        };

        std::vector<float> L;
        const int from2 = (int) (fs * 1.0), len2 = (int) (fs * 0.5);

        bench (0.707f, L);
        const double flat = dbOf (goertzel (L, from2, len2, fs, 50.0).mag);
        bench (3.0f, L);
        const double peak = dbOf (goertzel (L, from2, len2, fs, 50.0).mag);

        check (peak - flat > 9.0 && peak - flat < 16.0, "S8 SUB 输出 Q",
               "50 Hz 处 Q=0.71 → " + f2s (flat, 1) + "，Q=3.0 → " + f2s (peak, 1)
               + " dBFS，差 " + f2s (peak - flat, 1) + " dB（期望约 12.5）");
    }
    // ---------------------------------------------------------------- S9：SUB2 起音延迟
    // 起音相位会影响"第一次分析离起音多远"，所以扫 4 个相位取最差
    {
        double worstMs = 0.0;

        for (int phase = 0; phase < 4; ++phase)
        {
            Rig rig (48000.0);
            VoiceParams v2;
            v2.enabled = true;
            v2.freqHz = 55.0f;
            v2.bandLoHz = 71.0f;
            v2.bandHiHz = 142.0f;
            v2.numVoices = 4;
            v2.levelDb = -6.0f;
            v2.eq[0].mode = 0;
            rig.spec = v2;

            const double t0 = 0.5 + 0.004 * (double) phase;
            std::vector<float> L, R2;

            rig.render (96000, [t0] (int i, float& l, float& r) {
                const double t = i / 48000.0;
                const float x = t >= t0 ? 0.3f * (float) std::sin (2.0 * PI * 110.0 * t) : 0.0f;
                l = x; r = x;
            }, VoiceParams{}, v2, makeMaster(), L, R2);

            std::vector<float> sub ((size_t) 96000, 0.0f);

            for (int i = 0; i < 96000; ++i)
            {
                const double t = i / 48000.0;
                const float dry = t >= t0 ? 0.3f * (float) std::sin (2.0 * PI * 110.0 * t) : 0.0f;
                sub[(size_t) i] = L[(size_t) i] - dry;
            }

            const float c = onePoleCoeff (48000.0, 2.0);
            float e = 0.0f;
            std::vector<float> env ((size_t) 96000, 0.0f);

            for (int i = 0; i < 96000; ++i)
            {
                e += c * (std::abs (sub[(size_t) i]) - e);
                env[(size_t) i] = e;
            }

            const int steadyAt = (int) ((t0 + 0.4) * 48000.0);
            float steady = 0.0f;

            for (int i = steadyAt; i < steadyAt + 4800; ++i)
                steady = std::max (steady, env[(size_t) i]);

            const int t0i = (int) (t0 * 48000.0);
            int cross = -1;

            for (int i = t0i; i < t0i + 24000; ++i)
                if (env[(size_t) i] > 0.5f * steady) { cross = i; break; }

            const double ms = cross < 0 ? 9999.0 : (cross - t0i) / 48.0;
            worstMs = std::max (worstMs, ms);
        }

        check (worstMs < 45.0, "S9 SUB2 起音延迟",
               "四个相位里最差 " + f2s (worstMs, 1) + " ms 到 50% 电平（要求 < 45）");
    }
    // ---------------------------------------------------------------- S10 / S11：噪声与压缩
    {
        auto bench = [] (bool subOn, int noiseMode, float noiseDb, bool comp, std::vector<float>& out) {
            Rig rig (48000.0);
            VoiceParams v1 = makeVoice (50.0f);
            v1.enabled = subOn;
            v1.levelDb = -3.0f;

            MasterParams m = makeMaster();
            m.noiseMode = noiseMode;
            m.noiseLevelDb = noiseDb;
            m.compOn = comp;
            m.compThreshDb = -30.0f;
            m.compRatio = 8.0f;

            std::vector<float> R;
            rig.render (96000, [] (int i, float& l, float& r) {
                const float x = 0.3f * (float) std::sin (2.0 * PI * 50.0 * i / 48000.0);
                l = x; r = x;
            }, v1, VoiceParams{}, m, out, R);
        };

        const int from2 = (int) (fs * 1.0), len2 = (int) (fs * 0.5);
        std::vector<float> L;

        // S10：噪声 -20 与 -40 相差约 20 dB。测之前先减掉干路（干路不经过噪声）。
        auto subRms = [&] (const std::vector<float>& x) {
            std::vector<float> s ((size_t) len2);
            for (int i = 0; i < len2; ++i)
                s[(size_t) i] = x[(size_t) (from2 + i)]
                                - 0.3f * (float) std::sin (2.0 * PI * 50.0 * (from2 + i) / fs);
            return dbOf (rms (s, 0, len2));
        };

        bench (false, 0, -20.0f, false, L);
        const double off = subRms (L);
        bench (false, 1, -40.0f, false, L);
        const double n40 = subRms (L);
        bench (false, 1, -20.0f, false, L);
        const double n20 = subRms (L);

        check (n20 - n40 > 15.0 && n20 - n40 < 25.0, "S10 噪声电平",
               "白噪 -40=" + f2s (n40, 1) + " -20=" + f2s (n20, 1)
               + " dBFS，差 " + f2s (n20 - n40, 1) + " dB（OFF 时 " + f2s (off, 1) + "）");

        // S11：压缩器（阈值 -30、比率 8）应该把 50 Hz 的 sub 压下去。
        // 干路不经过压缩器，所以要先减掉干路再测。
        auto subMag = [&] (const std::vector<float>& x) {
            std::vector<float> s ((size_t) 96000);
            for (int i = 0; i < 96000; ++i)
                s[(size_t) i] = x[(size_t) i] - 0.3f * (float) std::sin (2.0 * PI * 50.0 * i / fs);
            return dbOf (goertzel (s, from2, len2, fs, 50.0).mag);
        };

        bench (true, 0, -60.0f, false, L);
        const double noComp = subMag (L);
        bench (true, 0, -60.0f, true, L);
        const double withComp = subMag (L);

        check (noComp - withComp > 6.0, "S11 压缩器",
               "50 Hz：关=" + f2s (noComp, 1) + " 开=" + f2s (withComp, 1)
               + " dBFS，衰减 " + f2s (noComp - withComp, 1) + " dB");
    }
    // ---------------------------------------------------------------- S12：压缩三种模式
    {
        // 输入 110 Hz（干路），SUB1 固定在 50 Hz，这样两路可以分开测
        auto bench = [] (int mode, bool comp, std::vector<float>& out) {
            Rig rig (48000.0);
            VoiceParams v1 = makeVoice (50.0f);
            v1.enabled = true;
            v1.levelDb = -3.0f;

            MasterParams m = makeMaster();
            m.compOn = comp;
            m.compMode = mode;
            m.compThreshDb = -30.0f;
            m.compRatio = 8.0f;

            std::vector<float> R;
            rig.render (96000, [] (int i, float& l, float& r) {
                const float x = 0.3f * (float) std::sin (2.0 * PI * 110.0 * i / 48000.0);
                l = x; r = x;
            }, v1, VoiceParams{}, m, out, R);
        };

        const int from2 = (int) (fs * 1.0), len2 = (int) (fs * 0.5);
        std::vector<float> L;

        auto mag = [&] (double f) { return dbOf (goertzel (L, from2, len2, fs, f).mag); };

        bench (0, false, L);   // 压缩关：基准
        const double baseSub = mag (50.0), baseDry = mag (110.0);

        bench (0, true, L);    // 只压 sub
        const double subModeSub = mag (50.0), subModeDry = mag (110.0);

        bench (1, true, L);    // 只压干声
        const double dryModeSub = mag (50.0), dryModeDry = mag (110.0);

        bench (2, true, L);    // 一起压
        const double bothModeSub = mag (50.0), bothModeDry = mag (110.0);

        check (baseSub - subModeSub > 4.0 && std::abs (subModeDry - baseDry) < 1.0, "S12a 只压 SUB",
               "sub " + f2s (baseSub - subModeSub, 1) + " dB，dry 变化 " + f2s (subModeDry - baseDry, 1) + " dB");

        check (baseDry - dryModeDry > 4.0 && std::abs (dryModeSub - baseSub) < 1.0, "S12b 只压 DRY",
               "dry " + f2s (baseDry - dryModeDry, 1) + " dB，sub 变化 " + f2s (dryModeSub - baseSub, 1) + " dB");

        check (baseSub - bothModeSub > 4.0 && baseDry - bothModeDry > 4.0, "S12c 一起压",
               "sub " + f2s (baseSub - bothModeSub, 1) + " dB，dry " + f2s (baseDry - bothModeDry, 1) + " dB");
    }
    std::printf ("\n==== %s：%d 条失败 ====\n", g_fail == 0 ? "全部通过" : "有失败", g_fail);
    return g_fail == 0 ? 0 : 1;
}
