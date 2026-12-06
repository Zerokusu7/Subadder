#pragma once

#include <cmath>
#include <vector>

namespace subadder
{

// 8 倍过采样（线性相位 FIR，多相位实现）。
// 延迟由自身测量得到（冲激响应峰位），因为它取决于滤波器长度与相位对齐方式；
// 写死一个数字很容易和实际对不上。实测约 24 个基础采样。
class Oversampler8
{
public:
    void prepare()
    {
        static const double PI = 3.14159265358979323846;

        h.assign ((size_t) Taps, 0.0f);

        // 截止放在 10 kHz 附近（基础采样率下）。193 阶 FIR 的过渡带约 ±6.5 kHz，
        // 必须把过渡带整个压在 24 kHz 以下，否则 25 kHz 的谐波会漏过去、折回 23 kHz（实测只有 -47 dB）。
        const double fc = 0.5 / 8.0 * 0.42;
        double sum = 0.0;

        for (int k = 0; k < Taps; ++k)
        {
            const double n = (double) (k - Center);
            const double s = (std::abs (n) < 1.0e-9)
                                 ? 2.0 * fc
                                 : std::sin (2.0 * PI * fc * n) / (PI * n);
            const double w = 0.42 - 0.5 * std::cos (2.0 * PI * k / (Taps - 1))
                                 + 0.08 * std::cos (4.0 * PI * k / (Taps - 1));

            h[(size_t) k] = (float) (s * w);
            sum += h[(size_t) k];
        }

        const float g = (float) (8.0 / sum);     // 零插值后平均能量降为 1/8

        for (auto& v : h)
            v *= g;

        upBuf.assign (32, 0.0f);
        downBuf.assign (256, 0.0f);
        reset();

        // 用直流增益把通带归一化（乘 8 的粗略归一化会留下约 0.2 dB 的偏差）
        const float dcGain = measureDcGain();

        if (dcGain > 0.0f)
            for (auto& v : h)
                v /= dcGain;

        reset();
        latencySamples = measureLatency();
    }

    void reset()
    {
        std::fill (upBuf.begin(), upBuf.end(), 0.0f);
        std::fill (downBuf.begin(), downBuf.end(), 0.0f);
        upPos = 0;
        downPos = 0;
    }

    int getLatency() const noexcept { return latencySamples; }

    void upsample (const float* in, float* out, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            upBuf[(size_t) upPos] = in[i];
            upPos = (upPos + 1) & 31;

            for (int p = 0; p < 8; ++p)
            {
                double acc = 0.0;
                int idx = upPos - 1;

                for (int j = 0; p + 8 * j < Taps; ++j)
                {
                    acc += (double) h[(size_t) (p + 8 * j)] * (double) upBuf[(size_t) (idx & 31)];
                    idx = (idx - 1) & 31;
                }

                out[i * 8 + p] = (float) acc;
            }
        }
    }

    void downsample (const float* in, float* out, int n)
    {
        const float scale = 1.0f / 8.0f;

        for (int i = 0; i < 8 * n; ++i)
        {
            downBuf[(size_t) downPos] = in[i];
            downPos = (downPos + 1) & 255;

            if ((i & 7) == 7)
            {
                double acc = 0.0;
                int idx = downPos - 1;

                for (int k = 0; k < Taps; ++k)
                {
                    acc += (double) h[(size_t) k] * (double) downBuf[(size_t) (idx & 255)];
                    idx = (idx - 1) & 255;
                }

                out[(i - 7) / 8] = (float) acc * scale;
            }
        }
    }

private:
    float measureDcGain()
    {
        std::vector<float> in ((size_t) 512, 1.0f), tmp ((size_t) 512 * 8, 0.0f), out ((size_t) 512, 0.0f);

        reset();
        upsample (in.data(), tmp.data(), 512);
        downsample (tmp.data(), out.data(), 512);
        reset();

        return out[(size_t) 511];
    }

    int measureLatency()
    {
        std::vector<float> in ((size_t) 64, 0.0f), tmp ((size_t) 64 * 8, 0.0f), out ((size_t) 64, 0.0f);
        in[0] = 1.0f;

        reset();
        upsample (in.data(), tmp.data(), 64);
        downsample (tmp.data(), out.data(), 64);
        reset();

        int best = 0;
        float bestV = -1.0f;

        for (int i = 0; i < 64; ++i)
            if (std::abs (out[(size_t) i]) > bestV)
            {
                bestV = std::abs (out[(size_t) i]);
                best = i;
            }

        return best;
    }

    static constexpr int Taps = 193;
    static constexpr int Center = 96;

    std::vector<float> h, upBuf, downBuf;
    int upPos = 0, downPos = 0;
    int latencySamples = 24;
};

} // namespace subadder
