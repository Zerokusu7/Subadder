#pragma once

#include <cmath>

namespace subadder
{

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)   { return 20.0f * std::log10 (g > 1.0e-9f ? g : 1.0e-9f); }

// ---- 音高换算：DSP 与界面共用同一套，避免两边各写一份对不上 ----
inline float  midiToHz    (double midi) { return (float) (440.0 * std::pow (2.0, (midi - 69.0) / 12.0)); }
inline double hzToMidi    (double hz)   { return 69.0 + 12.0 * std::log2 (hz / 440.0); }
inline int    nearestMidi (double hz)   { return (int) std::lround (hzToMidi (hz)); }

inline bool majorScaleAllows (int midi, int root)
{
    static const int major[] = { 0, 2, 4, 5, 7, 9, 11 };
    const int pc = ((midi % 12) + 12) % 12;

    for (int i = 0; i < 7; ++i)
        if (((root + major[i]) % 12) == pc)
            return true;

    return false;
}

// mode: 0 = Off, 1 = Chromatic, 2 = Key（root 大调）。Key 模式下取最近的合法音。
inline int snapMidiToScale (int midi, int mode, int root)
{
    if (mode != 2 || majorScaleAllows (midi, root))
        return midi;

    for (int d = 1; d <= 6; ++d)
    {
        if (majorScaleAllows (midi - d, root)) return midi - d;
        if (majorScaleAllows (midi + d, root)) return midi + d;
    }

    return midi;
}

// 音名（C-1 = 0）
inline const char* noteNameOf (int midi)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names[((midi % 12) + 12) % 12];
}

// 每个 voice 一份参数。GUI / APVTS 只是这些值的搬运工，DSP 不依赖 JUCE 参数系统，
// 这样离线测试台可以直接改结构体跑判据。
struct VoiceParams
{
    bool  enabled      = false;

    // 频率
    float freqHz       = 50.0f;      // Fixed 模式
    int   sourceMode   = 0;          // 0 = Fixed, 1 = Track
    int   octave       = 0;          // 0 / -1 / -2：输出相对被检测频率的分频
    int   detectShift  = 0;          // 0 / 1 / 2：检测带整体上移多少个八度
    float smoothMs     = 30.0f;      // 跟踪频率平滑
    float stabilityCents = 30.0f;    // 跟踪迟滞

    // 音乐性
    float offsetHz     = 0.0f;       // ±200 Hz，吸附之后直接加频率

    // 频谱下移 voice 专用
    float bandLoHz     = 71.0f;      // 手动分析带（竖杠直接拖这两个）
    float bandHiHz     = 142.0f;
    float shiftCents   = 0.0f;       // ±1200 音分：分频之后整体前后移，0 = 不偏移
    float bandOctaves  = 1.0f;       // 旧接口：仅预设兼容
    int   numVoices    = 8;          // 最多同时跟踪几个峰
    int   subOct       = 1;          // 下移倍数：1 = ÷2，2 = ÷4，0 = 不变
    int   snapMode     = 0;          // 0 = Off, 1 = Chromatic, 2 = Key
    int   keyRoot      = 0;          // 0 = C … 11 = B（大调音阶）

    // 检测带
    float detectHPHz   = 30.0f;
    float detectLPHz   = 120.0f;
    float sensitivityDb = 0.0f;     // 相对 -60 dBFS 的偏移，0 表示门限 -60 dBFS

    // 包络
    int   envelopeMode = 0;          // 0 = Follow, 1 = Hit
    float attackMs     = 5.0f;
    float decayMs      = 120.0f;

    // 饱和
    float satDriveDb   = 0.0f;
    float warmth       = 0.0f;       // 0..1，二次谐波比例

    // 输出 EQ：3 段，0=OFF 1=LP 2=HP 3=LS 4=HS 5=PK
    struct EqBand
    {
        int   mode   = 0;
        float freqHz = 100.0f;
        float gainDb = 0.0f;
        float q      = 0.7071f;
    };

    EqBand eq[3] { { 1, 250.0f, 0.0f, 0.7071f }, { 0, 100.0f, 0.0f, 0.7071f }, { 0, 100.0f, 0.0f, 0.7071f } };

    // 旧接口：由 eq[] 取代，仅为源码兼容保留（DSP 不再读）
    bool  subHPOn      = false;
    float subHPHz      = 20.0f;
    bool  subLPOn      = true;
    float subLPHZ      = 250.0f;
    float subQ         = 0.7071f;

    // 宽度
    float widthAmount  = 1.0f;       // 0..2
    float widthCeiling = 1.0f;

    // 相位
    int   phaseMode    = 0;          // 0 = Free, 1 = Fixed, 2 = Random
    float phaseDeg     = 0.0f;

    // 电平
    float levelDb      = -6.0f;
};

struct MasterParams
{
    // 监听：只出某一路 sub，干路与另一路全部屏蔽
    bool  solo1        = false;
    bool  solo2        = false;

    // 输入增益（IN 推子）
    float inputGainDb  = 0.0f;

    // 压缩：0 = 只压 sub，1 = 只压干声，2 = 两者一起压
    int   compMode     = 0;

    // 谐波染色：只剩 Tube。Drive 兼作湿量（0 dB = 不染色），所以不再需要 Mix。
    int   harmMode     = 0;          // 0 = off; Tube, Tape, Diode, Console, Fold
    float harmDriveDb  = 6.0f;
    float harmMix      = 1.0f;

    // 噪声发生器（低频噪声）：0=off 1=white 2=pink 3=brown
    int   noiseMode    = 0;
    float noiseLevelDb = -30.0f;

    // 低频压缩器
    bool  compOn       = false;
    float compThreshDb = -24.0f;
    float compRatio    = 4.0f;
    float compAttackMs = 10.0f;
    float compReleaseMs = 150.0f;

    bool  masterLPOn   = false;
    float masterLPHZ   = 2000.0f;
    float masterGainDb = 0.0f;
    bool  clipEnabled  = true;
    int   clipMode     = 0;          // 0 = Soft, 1 = Hard
    float ceilingDb    = -0.3f;
};

struct CompHistorySample
{
    float preDb  = -100.0f;
    float postDb = -100.0f;
    float grDb   = 0.0f;      // <= 0.0 dB
};

struct Meters
{
    float inPeakDb   = -100.0f;
    float outPeakDb  = -100.0f;
    float subPeakDb[2] { -100.0f, -100.0f };
    float compGrDb   = 0.0f;         // 本块最大增益衰减（<= 0 dB）
    float clipAmountDb = 0.0f;       // 本块最大削波量
    float maxClipAmountDb = 0.0f;    // 保持
    int   clipSamples = 0;           // 本次运行累计落在削波区的采样数
};

} // namespace subadder
