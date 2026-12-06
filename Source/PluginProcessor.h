#pragma once

#include <JuceHeader.h>

#include "Dsp/SubEngine.h"

#include <atomic>

struct VoiceRefs
{
    juce::AudioParameterBool*   enabled   = nullptr;
    juce::AudioParameterFloat*  freq      = nullptr;
    juce::AudioParameterChoice* snap      = nullptr;
    juce::AudioParameterFloat*  detectHP  = nullptr;
    juce::AudioParameterFloat*  detectLP  = nullptr;
    juce::AudioParameterFloat*  sens      = nullptr;
    juce::AudioParameterFloat*  attack    = nullptr;
    juce::AudioParameterFloat*  decay     = nullptr;
    juce::AudioParameterBool*   subHPOn   = nullptr;
    juce::AudioParameterFloat*  subHPHz   = nullptr;
    juce::AudioParameterBool*   subLPOn   = nullptr;
    juce::AudioParameterFloat*  subLPHZ   = nullptr;
    juce::AudioParameterFloat*  subQ      = nullptr;
    juce::AudioParameterFloat*  level     = nullptr;

    // SUB 2 专用
    juce::AudioParameterFloat*  band      = nullptr;
    juce::AudioParameterFloat*  numVoices = nullptr;
    juce::AudioParameterChoice* octChoice = nullptr;
    juce::AudioParameterFloat*  smooth    = nullptr;
    juce::AudioParameterFloat*  bandLoP   = nullptr;
    juce::AudioParameterFloat*  bandHiP   = nullptr;
    juce::AudioParameterFloat*  shift     = nullptr;   // ±1200 cents
};

struct PresetEntry
{
    juce::String name;
    juce::File   file;   // empty = Default
};

class SubadderAudioProcessor final : public juce::AudioProcessor
{
public:
    SubadderAudioProcessor();
    ~SubadderAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    // 宿主旁路：JUCE 的默认实现对有延迟的处理器是直接透传（Debug 还会断言），
    // 这会让旁路比正常处理早一个 latency（48 kHz 下约 32 ms），开关时节奏对不上。
    // 这里让引擎照常跑（状态不冻），输出换成"原始输入的等长延迟"。
    void processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    // 宿主 setProcessing(false) / 重新激活时会调 reset
    void reset() override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Subadder"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.5; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram >= 0 ? currentProgram : 0; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    subadder::SubEngine engine;

    // 界面读取的显示数据
    struct Display
    {
        float inPeakDb     = -100.0f;
        float outPeakDb    = -100.0f;
        float clipAmountDb = 0.0f;
        float compGrDb     = 0.0f;
        float subPeakDb[2] { -100.0f, -100.0f };
        float subFreq[2]   { 50.0f, 110.0f };
        float subLevel[2]  { 0.0f, 0.0f };
        int   subMidi[2]   { -1, -1 };
        bool  subOn[2]     { true, false };
    };

    Display getDisplay() const;

    // UI 只置位，由音频线程在本块开头消费（原来直接写 DSP 计数器是数据竞争）
    void resetClipHold();

    // ---- 频谱快照：音频线程写、UI 读，互不等待 ----
    // 负载是 std::atomic<float>（不会因为"读到一半被改写"构成数据竞争），
    // specSeq 的奇偶负责告诉 UI 这次读到的三个谱是不是同一代，不是就丢掉这一帧。
    static constexpr int kSpectrumBins = 160;
    bool readSpectrum (float* inputBins, float* sub1Bins, float* sub2Bins) const noexcept;

    // SUB2 实际生效的分析带（Width 自动化后由处理器派生），只给界面画线用
    float getEffectiveBandLo() const noexcept { return effBandLo.load (std::memory_order_relaxed); }
    float getEffectiveBandHi() const noexcept { return effBandHi.load (std::memory_order_relaxed); }

    int popCompHistory (subadder::CompHistorySample* dst, int maxCount) noexcept
    {
        return engine.popCompHistory (dst, maxCount);
    }

    // 预设数组管理（Default + 用户保存的 .subadder 文件）
    juce::File getPresetDirectory() const;
    void refreshPresetList();
    juce::StringArray getPresetNames() const;
    int getCurrentPresetIndex() const noexcept { return currentProgram; }
    juce::String getCurrentPresetName() const { return currentPresetName; }
    void selectPreset (int index);
    void prevPreset();
    void nextPreset();
    bool savePresetToFile (const juce::File& file);
    bool loadPresetFromFile (const juce::File& file);
    void resetToDefault();

    // UI 缩放持久化（0.75..1.50，不注册为宿主自动化参数）
    float getUiScale() const noexcept { return uiScale.load (std::memory_order_relaxed); }
    void setUiScale (float s) noexcept { uiScale.store (juce::jlimit (0.75f, 1.50f, s), std::memory_order_relaxed); }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    void refreshRefs();
    void pushParamsToEngine();
    void processAudio (juce::AudioBuffer<float>& buffer, bool bypassed);
    void updateDisplay (const float* monoInput, int numSamples);
    void updateSubSpectrum (const float* subMono, int numSamples, int which);
    void publishSpectrum() noexcept;
    bool isPresetTree (const juce::ValueTree& tree) const;

    static constexpr int kSpecBins = kSpectrumBins;
    static constexpr int kFftSize  = 4096;
    static constexpr double kSubSpecLo = 20.0, kSubSpecHi = 1000.0;

    juce::dsp::FFT fft { 12 };
    std::vector<float> fftHist;
    std::vector<float> fftWork;
    std::vector<float> subHist1, subHist2;

    // 音频线程私有的平滑状态（不跨线程）
    float specLocal[3][kSpecBins] {};

    // 已发布的快照（UI 读）
    std::atomic<uint32_t> specSeq { 0 };
    std::atomic<float> specPub[3][kSpecBins] {};

    // EQ 参数指针缓存：原来每块用字符串拼 ID 再查表，会在音频线程分配
    struct EqRefs
    {
        std::atomic<float>* mode[3] {};
        std::atomic<float>* freq[3] {};
        std::atomic<float>* gain[3] {};
        std::atomic<float>* q[3] {};
    };

    EqRefs eqRefs[2];

    float clipHoldDb = 0.0f;
    float compGrHoldDb = 0.0f;
    mutable juce::SpinLock displayLock;      // 只保护 displayState，音频线程 try-lock
    Display displayState;
    Display audioDisplay;                    // 音频线程自己那份
    std::atomic<bool> clipResetRequested { false };
    juce::ValueTree defaultState;

    // SUB2 有效分析带（Width 自动化的派生结果）
    bool bandInit = false;
    float lastBandOct = 1.0f, lastBandLoHz = 71.0f, lastBandHiHz = 142.0f;
    std::atomic<float> effBandLo { 71.0f };
    std::atomic<float> effBandHi { 142.0f };

    std::vector<PresetEntry> presets;
    int currentProgram = 0;
    juce::String currentPresetName { "Default" };
    std::atomic<float> uiScale { 1.0f };

    std::vector<float> inMono;

    VoiceRefs v1Refs, specRefs;

    juce::AudioParameterBool*   masterLPOn   = nullptr;
    juce::AudioParameterFloat*  masterLPHZ   = nullptr;
    juce::AudioParameterFloat*  masterGain   = nullptr;
    juce::AudioParameterFloat*  inputGain    = nullptr;
    juce::AudioParameterChoice* clipMode     = nullptr;
    juce::AudioParameterFloat*  ceiling      = nullptr;
    juce::AudioParameterBool*   solo1        = nullptr;
    juce::AudioParameterBool*   solo2        = nullptr;
    juce::AudioParameterChoice* editFocus    = nullptr;
    juce::AudioParameterFloat*  harmDrive    = nullptr;
    juce::AudioParameterBool*   noiseEnabled = nullptr;
    juce::AudioParameterBool*   driveEnabled = nullptr;
    juce::AudioParameterBool*   clipEnabled  = nullptr;
    juce::AudioParameterChoice* driveMode    = nullptr;
    juce::AudioParameterChoice* noiseMode    = nullptr;
    juce::AudioParameterFloat*  noiseLevel   = nullptr;
    juce::AudioParameterChoice* compMode     = nullptr;
    juce::AudioParameterBool*   compOn       = nullptr;
    juce::AudioParameterFloat*  compThresh   = nullptr;
    juce::AudioParameterFloat*  compRatio    = nullptr;
    juce::AudioParameterFloat*  compAttack   = nullptr;
    juce::AudioParameterFloat*  compRelease  = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SubadderAudioProcessor)
};
