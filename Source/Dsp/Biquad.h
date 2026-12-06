#pragma once

#include <algorithm>
#include <cmath>

namespace subadder
{

// RBJ 双二阶，转置直接 II 型。12 dB/oct。
struct Biquad
{
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void reset() { z1 = z2 = 0.0f; }

    // 只换系数、保留状态：每块重算系数时不能把 z1/z2 清掉，否则块边界会出尖峰（爆音）
    void copyCoefficients (const Biquad& o) noexcept { b0 = o.b0; b1 = o.b1; b2 = o.b2; a1 = o.a1; a2 = o.a2; }

    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    void setLowpass (double fs, double f, double q) noexcept
    {
        const double w0    = 2.0 * 3.14159265358979323846 * f / fs;
        const double cosw  = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * q);
        const double a0    = 1.0 + alpha;

        b0 = float ((1.0 - cosw) * 0.5 / a0);
        b1 = float ((1.0 - cosw) / a0);
        b2 = b0;
        a1 = float (-2.0 * cosw / a0);
        a2 = float ((1.0 - alpha) / a0);
    }

    void setHighpass (double fs, double f, double q) noexcept
    {
        const double w0    = 2.0 * 3.14159265358979323846 * f / fs;
        const double cosw  = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * q);
        const double a0    = 1.0 + alpha;

        b0 = float ((1.0 + cosw) * 0.5 / a0);
        b1 = float (-(1.0 + cosw) / a0);
        b2 = b0;
        a1 = float (-2.0 * cosw / a0);
        a2 = float ((1.0 - alpha) / a0);
    }

    // ---- 下面是给 EQ 段用的（RBJ cookbook）----

    void setLowShelf (double fs, double f, double gainDb, double q) noexcept
    {
        const double A     = std::pow (10.0, gainDb / 40.0);
        const double w0    = 2.0 * 3.14159265358979323846 * f / fs;
        const double cosw  = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * q);
        const double sA    = std::sqrt (A);
        const double a0    = (A + 1.0) + (A - 1.0) * cosw + 2.0 * sA * alpha;

        b0 = float ( A * ((A + 1.0) - (A - 1.0) * cosw + 2.0 * sA * alpha) / a0);
        b1 = float ( 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw) / a0);
        b2 = float ( A * ((A + 1.0) - (A - 1.0) * cosw - 2.0 * sA * alpha) / a0);
        a1 = float (-2.0 * ((A - 1.0) + (A + 1.0) * cosw) / a0);
        a2 = float ( ((A + 1.0) + (A - 1.0) * cosw - 2.0 * sA * alpha) / a0);
    }

    void setHighShelf (double fs, double f, double gainDb, double q) noexcept
    {
        const double A     = std::pow (10.0, gainDb / 40.0);
        const double w0    = 2.0 * 3.14159265358979323846 * f / fs;
        const double cosw  = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * q);
        const double sA    = std::sqrt (A);
        const double a0    = (A + 1.0) - (A - 1.0) * cosw + 2.0 * sA * alpha;

        b0 = float ( A * ((A + 1.0) + (A - 1.0) * cosw + 2.0 * sA * alpha) / a0);
        b1 = float (-2.0 * A * ((A - 1.0) + (A + 1.0) * cosw) / a0);
        b2 = float ( A * ((A + 1.0) + (A - 1.0) * cosw - 2.0 * sA * alpha) / a0);
        a1 = float ( 2.0 * ((A - 1.0) - (A + 1.0) * cosw) / a0);
        a2 = float ( ((A + 1.0) - (A - 1.0) * cosw - 2.0 * sA * alpha) / a0);
    }

    void setPeak (double fs, double f, double gainDb, double q) noexcept
    {
        const double A     = std::pow (10.0, gainDb / 40.0);
        const double w0    = 2.0 * 3.14159265358979323846 * f / fs;
        const double cosw  = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * q);
        const double a0    = 1.0 + alpha / A;

        b0 = float ((1.0 + alpha * A) / a0);
        b1 = float (-2.0 * cosw / a0);
        b2 = float ((1.0 - alpha * A) / a0);
        a1 = float (-2.0 * cosw / a0);
        a2 = float ((1.0 - alpha / A) / a0);
    }

    void setNotch (double fs, double f, double q) noexcept
    {
        const double w0    = 2.0 * 3.14159265358979323846 * f / fs;
        const double cosw  = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * q);
        const double a0    = 1.0 + alpha;

        b0 = float (1.0 / a0);
        b1 = float (-2.0 * cosw / a0);
        b2 = b0;
        a1 = float (-2.0 * cosw / a0);
        a2 = float ((1.0 - alpha) / a0);
    }

    // 解析幅频响应（dB），给 EQ 面板画曲线用
    double magnitudeDb (double fs, double f) const noexcept
    {
        const double w = 2.0 * 3.14159265358979323846 * f / fs;
        const double cw = std::cos (w), sw = std::sin (w);
        const double c2 = std::cos (2.0 * w), s2 = std::sin (2.0 * w);

        const double nr = (double) b0 + (double) b1 * cw + (double) b2 * c2;
        const double ni = -((double) b1 * sw + (double) b2 * s2);
        const double dr = 1.0 + (double) a1 * cw + (double) a2 * c2;
        const double di = -((double) a1 * sw + (double) a2 * s2);

        const double mag = std::sqrt ((nr * nr + ni * ni) / std::max (1.0e-12, dr * dr + di * di));
        return 20.0 * std::log10 (std::max (1.0e-9, mag));
    }
};

// 按模式造一个 EQ 段：0=OFF 1=LP 2=HP 3=LS 4=HS 5=PK
inline Biquad makeEqBand (int mode, double fs, double f, double gainDb, double q)
{
    Biquad bq;
    const double fc = std::clamp (f, 10.0, fs * 0.45);
    const double qq = std::clamp (q, 0.2, 8.0);

    switch (mode)
    {
        case 1: bq.setLowpass  (fs, fc, qq); break;
        case 2: bq.setHighpass (fs, fc, qq); break;
        case 3: bq.setLowShelf (fs, fc, gainDb, qq); break;
        case 4: bq.setHighShelf(fs, fc, gainDb, qq); break;
        case 5: bq.setPeak     (fs, fc, gainDb, qq); break;
        case 6: bq.setNotch    (fs, fc, qq); break;
        default: break;          // OFF = 直通
    }

    return bq;
}

// 24 dB/oct（两级 Butterworth 级联）。检测带必须够陡：
// 12 dB/oct 时 3 kHz 只衰减约 47 dB，sub 仍会被推出 -54 dBFS，过不了 C 判据。
struct Biquad4
{
    Biquad a, b;

    void reset() { a.reset(); b.reset(); }

    void setLowpass (double fs, double f)
    {
        a.setLowpass (fs, f, 0.5412);
        b.setLowpass (fs, f, 1.3066);
    }

    void setHighpass (double fs, double f)
    {
        a.setHighpass (fs, f, 0.5412);
        b.setHighpass (fs, f, 1.3066);
    }

    // 带用户 Q 的版本：两极按 Butterworth 的比例缩放，q = 0.7071 时退化为上面两条
    void setLowpass (double fs, double f, double q)
    {
        const double k = q / 0.7071;
        a.setLowpass (fs, f, 0.5412 * k);
        b.setLowpass (fs, f, 1.3066 * k);
    }

    void setHighpass (double fs, double f, double q)
    {
        const double k = q / 0.7071;
        a.setHighpass (fs, f, 0.5412 * k);
        b.setHighpass (fs, f, 1.3066 * k);
    }

    float process (float x) noexcept { return b.process (a.process (x)); }
};

// 一阶系数：时间常数换算成单极平滑因子
inline float onePoleCoeff (double fs, double ms) noexcept
{
    if (ms <= 0.0)
        return 1.0f;
    const double n = 0.001 * ms * fs;
    return float (1.0 - std::exp (-1.0 / n));
}

} // namespace subadder
