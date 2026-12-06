#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace subadder
{

// 基频跟踪：YIN（累积均值归一化差分）在 4 倍降采样上跑。
// - 4 倍降采样：12 kHz 分析率，85 ms 窗口（1024 点），够覆盖 30 Hz 以上
// - 八度防护：候选差 2 倍且得分接近时，优先保持上一帧；连续 3 次才接受八度跳变
// - 稳定度：变化超过 stabilityCents 才更新目标
// - 平滑：目标频率走一极滑动
class PitchTracker
{
public:
    void prepare (double hostFs)
    {
        fs = hostFs;
        decim = 2;
        analysisFs = fs / (double) decim;
        windowSize = 2048;   // 24 kHz 下 85 ms；比 12 kHz/1024 的 τ 分辨率高一倍
        tauMin = std::max (2, (int) (analysisFs / 2000.0));
        tauMax = std::min (windowSize / 2, (int) (analysisFs / 30.0));

        pending.assign ((size_t) windowSize, 0.0f);
        prevWindow.assign ((size_t) windowSize, 0.0f);
        dif.assign ((size_t) tauMax + 2, 0.0f);
        nd.assign ((size_t) tauMax + 2, 1.0f);

        reset();
    }

    void reset()
    {
        std::fill (pending.begin(), pending.end(), 0.0f);
        count = 0;
        decimCounter = 0;
        rawFreq = 0.0f;
        targetFreq = 0.0f;
        smoothFreq = 0.0f;
        havePitch = false;
        havePrev = false;
        octaveStreak = 0;
    }

    // 每个采样调用（检测带信号）
    void push (float x)
    {
        if (++decimCounter < decim)
            return;

        decimCounter = 0;

        if (count < windowSize)
        {
            pending[(size_t) count] = x;

            if (++count == windowSize)
                analyse();
        }
    }

    bool  hasPitch() const noexcept { return havePitch; }
    float getFreq() const noexcept { return smoothFreq > 0.0f ? smoothFreq : rawFreq; }
    float getTarget() const noexcept { return targetFreq; }

    void setSmoothing (double hostFs, float smoothMs)
    {
        if (smoothMs <= 0.0f)
            smoothCoeff = 1.0f;
        else
            smoothCoeff = (float) (1.0 - std::exp (-1.0 / (0.001 * (double) smoothMs * hostFs)));
    }

    void setStability (float cents) { stabilityCents = std::max (0.0f, cents); }

private:
    static float centsBetween (float a, float b)
    {
        if (a <= 0.0f || b <= 0.0f)
            return 1.0e6f;
        return std::abs (1200.0f * std::log2 (a / b));
    }

    void analyse()
    {
        const int W = windowSize;
        const int maxTau = std::min (tauMax, W / 3);

        // 1) 差分函数
        for (int tau = 1; tau < maxTau; ++tau)
        {
            double s = 0.0;
            const int len = W - maxTau;

            for (int j = 0; j < len; ++j)
            {
                const double d = (double) pending[(size_t) j] - (double) pending[(size_t) (j + tau)];
                s += d * d;
            }

            dif[(size_t) tau] = (float) s;
        }

        // 2) 累积均值归一化
        double running = 0.0;
        nd[0] = 1.0f;

        for (int tau = 1; tau < maxTau; ++tau)
        {
            running += dif[(size_t) tau];
            nd[(size_t) tau] = (running > 1.0e-12) ? (float) (dif[(size_t) tau] * tau / running) : 1.0f;
        }

        // 3) 局部极小候选
        struct Cand { int tau; float score; };
        std::vector<Cand> cands;

        for (int tau = tauMin + 1; tau < maxTau - 1; ++tau)
        {
            const float d0 = nd[(size_t) tau];

            if (d0 < nd[(size_t) (tau - 1)] && d0 <= nd[(size_t) (tau + 1)] && d0 < 0.35f)
                cands.push_back ({ tau, d0 });
        }

        if (cands.empty())
        {
            // 这一帧没有可信基频：保持上一帧，但不要无限期相信它
            ++holdCount;

            if (holdCount > 12)
                havePitch = false;

            shift();
            return;
        }

        std::sort (cands.begin(), cands.end(), [] (const Cand& a, const Cand& b) { return a.score < b.score; });

        // 标准 YIN 取法：按 τ 从小到大，取第一个低于门限的极小点。
        // 不能取全局最小——周期信号在 2P、3P 处的 nd 会因为累积均值归一化而更低，
        // 取全局最小就会把每个音都判低一个八度（实测 220 Hz 锯齿 → 110 Hz）。
        int bestTau = -1;

        for (const auto& c : cands)
        {
            if (c.score < 0.20f)
            {
                if (bestTau < 0 || c.tau < bestTau)
                    bestTau = c.tau;
            }
        }

        if (bestTau < 0)
            bestTau = cands.front().tau;   // 都不够干净时退回全局最优

        // 抛物线插值
        const float y0 = nd[(size_t) (bestTau - 1)];
        const float y1 = nd[(size_t) bestTau];
        const float y2 = nd[(size_t) (bestTau + 1)];
        const float denom = 2.0f * (2.0f * y1 - y0 - y2);
        const float offset = (std::abs (denom) > 1.0e-9f) ? ((y2 - y0) / denom) : 0.0f;
        const double tauRefined = (double) bestTau + (double) offset;

        if (tauRefined <= 0.0)
        {
            shift();
            return;
        }

        float f = (float) (analysisFs / tauRefined);

        if (f < 25.0f || f > 2200.0f)
        {
            shift();
            return;
        }
        // 4.5) 用 Goertzel 在 f±8% 内找能量峰。
        //      YIN 的 τ 分辨率在 220 Hz 附近约 15 cents/步，不精修过不了 I3 的 5 cents。
        f = refineByPhase (f);

        // 5) 八度跳变需要连续 3 帧确认
        if (havePitch && rawFreq > 0.0f)
        {
            const float cents = centsBetween (f, rawFreq);

            if (cents > 900.0f && cents < 1500.0f)
            {
                if (++octaveStreak < 3)
                {
                    shift();
                    return;
                }
            }
            else
            {
                octaveStreak = 0;
            }
        }

        rawFreq = f;
        havePitch = true;
        holdCount = 0;

        // 6) 稳定度 + 平滑
        if (targetFreq <= 0.0f || centsBetween (f, targetFreq) > stabilityCents)
            targetFreq = f;

        if (smoothFreq <= 0.0f)
            smoothFreq = targetFreq;
        else
            smoothFreq += smoothCoeff * (targetFreq - smoothFreq);

        shift();
    }

    double phaseAt (const std::vector<float>& buf, double f) const
    {
        const int W = windowSize;
        const double w = 2.0 * 3.14159265358979323846 * f / analysisFs;
        const double cw = std::cos (w), sw = std::sin (w);
        double re = 0.0, im = 0.0, cosn = 1.0, sinn = 0.0;

        for (int j = 0; j < W; ++j)
        {
            const double x = buf[(size_t) j];
            re += x * cosn;
            im -= x * sinn;

            const double nc = cosn * cw - sinn * sw;
            const double ns = sinn * cw + cosn * sw;
            cosn = nc;
            sinn = ns;
        }

        return std::atan2 (im, re);
    }

    // 用相邻两窗在同一试探频率上的相位差修正频率：
    // 窗长 1024、跳 512，可无歧义修正 ±fs_analysis/(2*512) ≈ ±11.7 Hz。
    float refineByPhase (float f0)
    {
        const double twoPi = 2.0 * 3.14159265358979323846;

        if (! havePrev)
            return f0;

        const double p1 = phaseAt (pending, (double) f0);
        const double p0 = phaseAt (prevWindow, (double) f0);
        double d = p1 - p0;

        while (d > 3.14159265358979323846)  d -= twoPi;
        while (d < -3.14159265358979323846) d += twoPi;

        const double corrected = (double) f0 + d * analysisFs / (twoPi * (double) (windowSize / 2));

        if (corrected > 25.0 && corrected < 2200.0 && std::abs (corrected - (double) f0) < 15.0)
            return (float) corrected;

        return f0;
    }

    void shift()
    {
        // 保留上一窗用于相位差精修
        prevWindow = pending;
        havePrev = true;

        // 半窗重叠：把后一半挪到开头（清零会导致窗口里一半是静音，YIN 直接失效）
        const int half = windowSize / 2;
        std::copy (pending.begin() + half, pending.end(), pending.begin());
        count = half;
    }

    double fs = 48000.0, analysisFs = 12000.0;
    int decim = 4, windowSize = 1024, tauMin = 6, tauMax = 400;
    int count = 0, decimCounter = 0;
    int holdCount = 0, octaveStreak = 0;

    std::vector<float> pending, prevWindow, dif, nd;
    bool havePrev = false;

    float rawFreq = 0.0f, targetFreq = 0.0f, smoothFreq = 0.0f;
    float smoothCoeff = 0.05f;
    float stabilityCents = 30.0f;
    bool  havePitch = false;
};

} // namespace subadder
