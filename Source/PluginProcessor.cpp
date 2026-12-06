#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    juce::String voicePrefix (int v) { return "v" + juce::String (v) + "_"; }

    void migrateParameterState (juce::ValueTree& tree)
    {
        for (int i = tree.getNumChildren() - 1; i >= 0; --i)
        {
            auto parameter = tree.getChild (i);
            const auto id = parameter.getProperty ("id").toString();
            if (id == "v1_keyRoot")
                tree.removeChild (i, nullptr);
            else if (id == "v1_snap" && (int) parameter.getProperty ("value", 0) == 2)
                parameter.setProperty ("value", 1, nullptr);
        }
        // New gates default on so legacy presets keep their existing FX sound.
        for (const auto* id : { "noiseEnabled", "driveEnabled", "clipEnabled", "driveMode" })
        {
            if (tree.getChildWithProperty ("id", id).isValid()) continue;
            juce::ValueTree parameter ("PARAM");
            parameter.setProperty ("id", id, nullptr);
            parameter.setProperty ("value", juce::String (id) == "driveMode" ? 0 : 1, nullptr);
            tree.appendChild (parameter, nullptr);
        }
    }

    juce::NormalisableRange<float> logRange (float lo, float hi)
    {
        juce::NormalisableRange<float> r (lo, hi, 0.0f);
        r.setSkewForCentre (std::sqrt (lo * hi));
        return r;
    }

    void addVoiceParam (juce::AudioProcessorValueTreeState::ParameterLayout& layout, int v,
                        const char* pid, const juce::String& name,
                        juce::NormalisableRange<float> range, float def,
                        const juce::String& suffix = {})
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { voicePrefix (v) + pid, 1 },
            "SUB" + juce::String (v) + " " + name,
            range, def,
            juce::AudioParameterFloatAttributes().withLabel (suffix)));
    }

    // 常数 Q 能量平均 → 平滑的对数频谱。两条谱（干路 / 每条 sub）共用这一段。
    //
    // 以前的做法是"每个显示点取带内最大单 bin"：低频一个显示点窄于一个 FFT bin，
    // 相邻点反复取到同一个 bin，画出来是台阶；中高频一个点覆盖好几个 bin，最大法又会在
    // 噪声里随机挑峰，出来就是锯齿。EQ 那种平滑曲线靠的是**能量平均**：把 ±1/12 倍频程
    // （共 1/6 倍频程）内的功率全部加起来求均值再开根，噪声被平均掉，形状才连成一条线。
    void computeLogSpectrumDb (const float* mags, int nFft, double sr,
                               double fLo, double fHi, float* outDb, int nBins)
    {
        constexpr double kBandOct = 1.0 / 6.0;
        const double halfOct = 0.5 * kBandOct;
        const double scale   = 2.0 / (double) nFft * 1.4142135623730951;   // 同一正弦仍读作 0 dB

        for (int b = 0; b < nBins; ++b)
        {
            const double t  = ((double) b + 0.5) / (double) nBins;
            const double fc = fLo * std::pow (fHi / fLo, t);
            const double fa = fc * std::pow (2.0, -halfOct);
            const double fb = fc * std::pow (2.0,  halfOct);

            const int i0 = juce::jlimit (1, nFft / 2 - 1, (int) std::floor (fa * nFft / sr));
            const int i1 = juce::jlimit (i0, nFft / 2 - 1, (int) std::ceil  (fb * nFft / sr) - 1);

            double acc = 0.0;

            for (int i = i0; i <= i1; ++i)
            {
                const double m = (double) mags[i];
                acc += m * m;
            }

            const double rms = std::sqrt (acc / (double) (i1 - i0 + 1)) * scale;
            outDb[b] = juce::Decibels::gainToDecibels ((float) rms, -100.0f);
        }

        // dB 域空间平滑：三次 [1 2 1]/4（等效 σ ≈ 1.7 显示点 ≈ 1/20 倍频程），抹掉残余毛刺
        float tmp[512];

        for (int pass = 0; pass < 3; ++pass)
        {
            for (int b = 0; b < nBins; ++b)
                tmp[b] = 0.25f * outDb[juce::jmax (0, b - 1)]
                       + 0.50f * outDb[b]
                       + 0.25f * outDb[juce::jmin (nBins - 1, b + 1)];

            std::copy (tmp, tmp + nBins, outDb);
        }
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout SubadderAudioProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // ---- SUB 1（固定频率 + 纯 Follow 包络）----
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "v1_enabled", 1 }, "SUB1 Enable", true));
    addVoiceParam (layout, 1, "freq", "Freq", logRange (20.0f, 500.0f), 50.0f, "Hz");

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "v1_snap", 1 }, "SUB1 Snap",
        juce::StringArray { "FREQ", "Note" }, 0));

    addVoiceParam (layout, 1, "detectHP", "Detect HP", logRange (20.0f, 500.0f), 30.0f, "Hz");
    addVoiceParam (layout, 1, "detectLP", "Detect LP", logRange (20.0f, 500.0f), 120.0f, "Hz");
    addVoiceParam (layout, 1, "sens",     "Gate Offset", { -60.0f, 12.0f, 0.1f }, 0.0f, "dB");
    addVoiceParam (layout, 1, "attack",   "Attack", { 0.5f, 200.0f, 0.1f }, 5.0f, "ms");
    addVoiceParam (layout, 1, "decay",    "Decay",  { 20.0f, 2000.0f, 1.0f }, 150.0f, "ms");

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "v1_subHPOn", 1 }, "SUB1 Sub HP", false));
    addVoiceParam (layout, 1, "subHPHz", "Sub HP Freq", logRange (20.0f, 500.0f), 20.0f, "Hz");
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "v1_subLPOn", 1 }, "SUB1 Sub LP", true));
    addVoiceParam (layout, 1, "subLPHZ", "Sub LP Freq", logRange (20.0f, 500.0f), 250.0f, "Hz");
    addVoiceParam (layout, 1, "subQ",    "Sub Q", { 0.4f, 4.0f, 0.01f }, 0.7071f);
    addVoiceParam (layout, 1, "level",   "Level", { -60.0f, 24.0f, 0.1f }, -3.0f, "dB");

    // ---- SUB 2（带限次谐波重合成）----
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "v2_enabled", 1 }, "SUB2 Enable", false));
    addVoiceParam (layout, 2, "band",   "Width",  { 0.25f, 4.0f, 0.05f }, 1.0f, "oct");
    addVoiceParam (layout, 2, "voices", "Voices", { 1.0f, 16.0f, 1.0f }, 6.0f);
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "v2_oct", 1 }, "SUB2 Octave",
        juce::StringArray { "-1 oct", "-2 oct", "Same" }, 0));
    addVoiceParam (layout, 2, "smooth", "Smooth", { 5.0f, 200.0f, 1.0f }, 30.0f, "ms");
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "v2_shift", 1 }, "SUB2 Shift",
        juce::NormalisableRange<float> { -1200.0f, 1200.0f, 1.0f }, 0.0f));
    addVoiceParam (layout, 2, "bandLo", "Band Lo", logRange (20.0f, 500.0f), 71.0f, "Hz");
    addVoiceParam (layout, 2, "bandHi", "Band Hi", logRange (20.0f, 500.0f), 142.0f, "Hz");

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "v2_subHPOn", 1 }, "SUB2 Sub HP", false));
    addVoiceParam (layout, 2, "subHPHz", "Sub HP Freq", logRange (20.0f, 500.0f), 20.0f, "Hz");
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "v2_subLPOn", 1 }, "SUB2 Sub LP", true));
    addVoiceParam (layout, 2, "subLPHZ", "Sub LP Freq", logRange (20.0f, 500.0f), 400.0f, "Hz");
    addVoiceParam (layout, 2, "subQ",    "Sub Q", { 0.4f, 4.0f, 0.01f }, 0.7071f);
    addVoiceParam (layout, 2, "level",   "Level", { -60.0f, 24.0f, 0.1f }, -6.0f, "dB");

    // 输出 EQ：每路 3 段（0=OFF 1=LP 2=HP 3=LS 4=HS 5=PK）
    for (int v = 1; v <= 2; ++v)
    {
        const float defFreq = (v == 1) ? 250.0f : 400.0f;

        for (int b = 1; b <= 3; ++b)
        {
            const juce::String pre = juce::String ("eq") + juce::String (b);
            const juce::String nm  = "SUB" + juce::String (v) + " EQ" + juce::String (b);

            layout.add (std::make_unique<juce::AudioParameterChoice> (
                juce::ParameterID { voicePrefix (v) + pre + "Mode", 1 }, nm + " Mode",
                juce::StringArray { "OFF", "LP", "HP", "LS", "HS", "PK", "NOTCH" }, b == 1 ? 1 : 0));

            const float bandDefFreq = (b == 1) ? defFreq : (b == 2 ? 100.0f : 300.0f);
            addVoiceParam (layout, v, (pre + "Freq").toRawUTF8(), "EQ Freq", logRange (20.0f, 500.0f), bandDefFreq, "Hz");
            addVoiceParam (layout, v, (pre + "Gain").toRawUTF8(), "EQ Gain", { -18.0f, 18.0f, 0.1f }, 0.0f, "dB");
            addVoiceParam (layout, v, (pre + "Q").toRawUTF8(),    "EQ Q",    { 0.3f, 8.0f, 0.01f }, 0.7071f);
        }
    }

    // ---- 总线：噪声 → Tube → 压缩 ----
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "noiseMode", 1 }, "Noise",
        juce::StringArray { "OFF", "WHITE", "PINK", "BROWN" }, 0));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "noiseLevel", 1 }, "Noise Level",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "harmDrive", 1 }, "Tube Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 8.0f));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "compMode", 1 }, "Comp Mode",
        juce::StringArray { "SUB", "DRY", "BOTH" }, 0));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "compOn", 1 }, "Comp On", false));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "compThresh", 1 }, "Comp Thresh",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -24.0f));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "compRatio", 1 }, "Comp Ratio",
        juce::NormalisableRange<float> { 0.5f, 20.0f, 0.1f }, 4.0f));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "compAttack", 1 }, "Comp Attack",
        juce::NormalisableRange<float> { 1.0f, 100.0f, 0.1f }, 25.0f));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "compRelease", 1 }, "Comp Release",
        juce::NormalisableRange<float> { 20.0f, 500.0f, 1.0f }, 125.0f));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "masterLPOn", 1 }, "Bus Sub LP", false));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "masterLPHZ", 1 }, "Bus Sub LP Freq",
        logRange (30.0f, 8000.0f), 2000.0f));

    // ---- 监听 / 焦点 / 输入输出 ----
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "solo1", 1 }, "Listen SUB 1", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "solo2", 1 }, "Listen SUB 2", false));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "editFocus", 1 }, "Editing",
        juce::StringArray { "SUB 1", "SUB 2" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "inputGain", 1 }, "Input Gain",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "masterGain", 1 }, "Output Gain",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "clipMode", 1 }, "Clip Mode",
        juce::StringArray { "Soft", "Hard" }, 0));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "ceiling", 1 }, "Clip Ceiling",
        juce::NormalisableRange<float> { -6.0f, 0.0f, 0.1f }, -0.3f));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "noiseEnabled", 1 }, "Noise Enabled", true));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "driveEnabled", 1 }, "Drive Enabled", true));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "clipEnabled", 1 }, "Clipper Enabled", true));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "driveMode", 1 }, "Drive Type",
        juce::StringArray { "Tube", "Tape", "Diode", "Console", "Fold" }, 0));

    return layout;
}

SubadderAudioProcessor::SubadderAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    refreshRefs();
    defaultState = apvts.copyState();
    refreshPresetList();

    // 构造时按默认采样率初始化一次延迟，确保 prepareToPlay 之前宿主也能读到正确 latency
    engine.prepare (48000.0, 512);
    setLatencySamples (engine.getLatencySamples());
    pushParamsToEngine();
}

void SubadderAudioProcessor::refreshRefs()
{
    auto getFloat = [this] (const juce::String& id) {
        return dynamic_cast<juce::AudioParameterFloat*> (apvts.getParameter (id));
    };
    auto getBool = [this] (const juce::String& id) {
        return dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (id));
    };
    auto getChoice = [this] (const juce::String& id) {
        return dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id));
    };

    v1Refs.enabled  = getBool   ("v1_enabled");
    v1Refs.freq     = getFloat  ("v1_freq");
    v1Refs.snap     = getChoice ("v1_snap");
    v1Refs.detectHP = getFloat  ("v1_detectHP");
    v1Refs.detectLP = getFloat  ("v1_detectLP");
    v1Refs.sens     = getFloat  ("v1_sens");
    v1Refs.attack   = getFloat  ("v1_attack");
    v1Refs.decay    = getFloat  ("v1_decay");
    v1Refs.subHPOn  = getBool   ("v1_subHPOn");
    v1Refs.subHPHz  = getFloat  ("v1_subHPHz");
    v1Refs.subLPOn  = getBool   ("v1_subLPOn");
    v1Refs.subLPHZ  = getFloat  ("v1_subLPHZ");
    v1Refs.subQ     = getFloat  ("v1_subQ");
    v1Refs.level    = getFloat  ("v1_level");

    specRefs.enabled   = getBool   ("v2_enabled");
    specRefs.band      = getFloat  ("v2_band");
    specRefs.numVoices = getFloat  ("v2_voices");
    specRefs.octChoice = getChoice ("v2_oct");
    specRefs.smooth    = getFloat  ("v2_smooth");
    specRefs.shift     = getFloat  ("v2_shift");
    specRefs.bandLoP   = getFloat  ("v2_bandLo");
    specRefs.bandHiP   = getFloat  ("v2_bandHi");
    specRefs.subHPOn   = getBool   ("v2_subHPOn");
    specRefs.subHPHz   = getFloat  ("v2_subHPHz");
    specRefs.subLPOn   = getBool   ("v2_subLPOn");
    specRefs.subLPHZ   = getFloat  ("v2_subLPHZ");
    specRefs.subQ      = getFloat  ("v2_subQ");
    specRefs.level     = getFloat  ("v2_level");

    noiseMode    = getChoice ("noiseMode");
    noiseEnabled = getBool ("noiseEnabled");
    driveEnabled = getBool ("driveEnabled");
    clipEnabled  = getBool ("clipEnabled");
    driveMode    = getChoice ("driveMode");
    noiseLevel  = getFloat  ("noiseLevel");
    harmDrive   = getFloat  ("harmDrive");
    compMode    = getChoice ("compMode");
    compOn      = getBool   ("compOn");
    compThresh  = getFloat  ("compThresh");
    compRatio   = getFloat  ("compRatio");
    compAttack  = getFloat  ("compAttack");
    compRelease = getFloat  ("compRelease");

    solo1      = getBool   ("solo1");
    solo2      = getBool   ("solo2");
    editFocus  = getChoice ("editFocus");

    masterLPOn = getBool   ("masterLPOn");
    masterLPHZ = getFloat  ("masterLPHZ");
    masterGain = getFloat  ("masterGain");
    inputGain  = getFloat  ("inputGain");
    clipMode   = getChoice ("clipMode");
    ceiling    = getFloat  ("ceiling");

    // EQ 的 12 个参数 × 2 路：把指针缓存下来，音频线程不再拼字符串查表
    for (int v = 0; v < 2; ++v)
    {
        const juce::String prefix = v == 0 ? "v1_" : "v2_";

        for (int b = 0; b < 3; ++b)
        {
            const juce::String id = prefix + "eq" + juce::String (b + 1);
            eqRefs[v].mode[b] = apvts.getRawParameterValue (id + "Mode");
            eqRefs[v].freq[b] = apvts.getRawParameterValue (id + "Freq");
            eqRefs[v].gain[b] = apvts.getRawParameterValue (id + "Gain");
            eqRefs[v].q[b]    = apvts.getRawParameterValue (id + "Q");
        }
    }
}

void SubadderAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    // engine 与 inMono 都按"最大 2048 一段"准备；宿主给更大的块时 processAudio 会分段，
    // 所以音频线程上不再需要 resize / reserve。
    const int maxSegment = juce::jmax (samplesPerBlock, 2048);

    engine.prepare (sampleRate, maxSegment);
    fftHist.assign ((size_t) kFftSize, 0.0f);
    subHist1.assign ((size_t) kFftSize, 0.0f);
    subHist2.assign ((size_t) kFftSize, 0.0f);
    fftWork.assign ((size_t) kFftSize * 2, 0.0f);
    inMono.assign ((size_t) maxSegment, 0.0f);

    for (int c = 0; c < 3; ++c)
        for (int b = 0; b < kSpecBins; ++b)
        {
            specLocal[c][b] = -100.0f;
            specPub[c][b].store (-100.0f, std::memory_order_relaxed);
        }

    setLatencySamples (engine.getLatencySamples());
    pushParamsToEngine();
}

void SubadderAudioProcessor::reset()
{
    // 宿主停处理 / 重新激活时调到这里。只置请求位，真正的清状态在音频线程做，
    // 免得和 UI 正在读的压缩历史、电平表抢同一份数据。
    engine.requestReset();
}

void SubadderAudioProcessor::releaseResources()
{
}

bool SubadderAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& in  = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    if (in.isDisabled() || out.isDisabled())
        return false;

    return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void SubadderAudioProcessor::pushParamsToEngine()
{
    subadder::VoiceParams p1;
    p1.enabled       = v1Refs.enabled != nullptr && v1Refs.enabled->get();
    p1.freqHz        = v1Refs.freq != nullptr ? v1Refs.freq->get() : 50.0f;
    p1.sourceMode    = 0;       // 固定频率
    p1.octave        = 0;
    p1.detectShift   = 0;
    p1.offsetHz      = 0.0f;
    p1.snapMode      = v1Refs.snap != nullptr ? v1Refs.snap->getIndex() : 0;
    p1.detectHPHz    = v1Refs.detectHP != nullptr ? v1Refs.detectHP->get() : 30.0f;
    p1.detectLPHz    = v1Refs.detectLP != nullptr ? v1Refs.detectLP->get() : 120.0f;
    p1.sensitivityDb = v1Refs.sens != nullptr ? v1Refs.sens->get() : 0.0f;
    p1.envelopeMode  = 0;       // 纯 Follow（单发 HIT 已移除）
    p1.attackMs      = v1Refs.attack != nullptr ? v1Refs.attack->get() : 5.0f;
    p1.decayMs       = v1Refs.decay != nullptr ? v1Refs.decay->get() : 150.0f;
    p1.satDriveDb    = 0.0f;
    p1.warmth        = 0.0f;
    p1.subHPOn       = v1Refs.subHPOn != nullptr && v1Refs.subHPOn->get();
    p1.subHPHz       = v1Refs.subHPHz != nullptr ? v1Refs.subHPHz->get() : 20.0f;
    p1.subLPOn       = v1Refs.subLPOn != nullptr && v1Refs.subLPOn->get();
    p1.subLPHZ       = v1Refs.subLPHZ != nullptr ? v1Refs.subLPHZ->get() : 250.0f;
    p1.subQ          = v1Refs.subQ != nullptr ? v1Refs.subQ->get() : 0.7071f;
    p1.widthAmount   = 0.0f;
    p1.widthCeiling  = 1.0f;
    p1.phaseMode     = 0;
    p1.phaseDeg      = 0.0f;
    p1.levelDb       = v1Refs.level != nullptr ? v1Refs.level->get() : -3.0f;

    subadder::VoiceParams p2;
    p2.enabled     = specRefs.enabled != nullptr && specRefs.enabled->get();
    p2.bandOctaves = specRefs.band != nullptr ? specRefs.band->get() : 1.0f;
    p2.numVoices   = specRefs.numVoices != nullptr ? (int) specRefs.numVoices->get() : 6;
    {
        const int idx = specRefs.octChoice != nullptr ? specRefs.octChoice->getIndex() : 0;
        p2.subOct = (idx == 0 ? 1 : (idx == 1 ? 2 : 0));
    }
    p2.smoothMs   = specRefs.smooth != nullptr ? specRefs.smooth->get() : 30.0f;
    p2.satDriveDb = 0.0f;
    p2.warmth     = 0.0f;

    // ---- SUB 2 分析带 ----
    // lo/hi 是权威值（导入的旧工程里它们和 Width 不一定对得上，这时以 lo/hi 为准）。
    // 只有当 Width（v2_band）单独变化、而 lo/hi 两个参数没动时，才绕几何中心缩放——
    // 这样关掉编辑器、宿主单独自动化 Width 也照样生效。
    {
        const float loP = specRefs.bandLoP != nullptr ? specRefs.bandLoP->get() : 71.0f;
        const float hiP = specRefs.bandHiP != nullptr ? specRefs.bandHiP->get() : 142.0f;
        const float oct = juce::jlimit (0.25f, 4.0f, specRefs.band != nullptr ? specRefs.band->get() : 1.0f);

        float lo = loP, hi = hiP;

        if (! bandInit)
        {
            bandInit = true;
            lastBandOct = oct; lastBandLoHz = loP; lastBandHiHz = hiP;
        }
        else if (oct != lastBandOct && loP == lastBandLoHz && hiP == lastBandHiHz)
        {
            const float centre = std::sqrt (juce::jmax (20.0f, loP) * juce::jmax (20.0f, hiP));
            const float mul    = std::pow (2.0f, 0.5f * oct);
            lo = juce::jlimit (20.0f, 480.0f, centre / mul);
            hi = juce::jlimit (lo * 1.2f, 500.0f, centre * mul);
            lastBandOct = oct;      // lo/hi 参数没变，下一次仍从参数基准缩放
        }
        else
        {
            lastBandOct = oct; lastBandLoHz = loP; lastBandHiHz = hiP;
        }

        p2.bandLoHz = lo;
        p2.bandHiHz = hi;
        effBandLo.store (lo, std::memory_order_relaxed);
        effBandHi.store (hi, std::memory_order_relaxed);
    }
    p2.shiftCents = specRefs.shift != nullptr ? specRefs.shift->get() : 0.0f;
    p2.subHPOn    = specRefs.subHPOn != nullptr && specRefs.subHPOn->get();
    p2.subHPHz    = specRefs.subHPHz != nullptr ? specRefs.subHPHz->get() : 20.0f;
    p2.subLPOn    = specRefs.subLPOn != nullptr && specRefs.subLPOn->get();
    p2.subLPHZ    = specRefs.subLPHZ != nullptr ? specRefs.subLPHZ->get() : 400.0f;
    p2.subQ       = specRefs.subQ != nullptr ? specRefs.subQ->get() : 0.7071f;
    p2.levelDb    = specRefs.level != nullptr ? specRefs.level->get() : -6.0f;
    p2.attackMs   = 5.0f;       // 内部振荡器幅度平滑写死默认
    p2.decayMs    = 50.0f;     // 尾巴太长用户能听出来，压到 50 ms

    auto readEqBands = [] (const EqRefs& refs, subadder::VoiceParams& vp)
    {
        for (int b = 0; b < 3; ++b)
        {
            if (refs.mode[b] != nullptr) vp.eq[b].mode   = (int) std::lround (refs.mode[b]->load());
            if (refs.freq[b] != nullptr) vp.eq[b].freqHz = refs.freq[b]->load();
            if (refs.gain[b] != nullptr) vp.eq[b].gainDb = refs.gain[b]->load();
            if (refs.q[b]    != nullptr) vp.eq[b].q      = refs.q[b]->load();
        }
    };

    readEqBands (eqRefs[0], p1);
    readEqBands (eqRefs[1], p2);

    subadder::MasterParams m;    m.compMode      = compMode != nullptr ? compMode->getIndex() : 0;
    m.masterLPOn    = masterLPOn != nullptr && masterLPOn->get();
    m.masterLPHZ    = masterLPHZ != nullptr ? masterLPHZ->get() : 2000.0f;
    m.masterGainDb  = masterGain != nullptr ? masterGain->get() : 0.0f;
    m.inputGainDb   = inputGain != nullptr ? inputGain->get() : 0.0f;
    m.clipEnabled   = clipEnabled == nullptr || clipEnabled->get();
    m.clipMode      = clipMode != nullptr ? clipMode->getIndex() : 0;
    m.ceilingDb     = ceiling != nullptr ? ceiling->get() : -0.3f;
    m.solo1         = solo1 != nullptr && solo1->get();
    m.solo2         = solo2 != nullptr && solo2->get();

    const float driveDb = harmDrive != nullptr ? harmDrive->get() : 8.0f;
    m.harmDriveDb   = driveDb;
    m.harmMode      = driveDb > 0.05f && (driveEnabled == nullptr || driveEnabled->get())
                          ? 1 + (driveMode != nullptr ? driveMode->getIndex() : 0) : 0;
    m.harmMix       = std::clamp (driveDb / 24.0f, 0.0f, 1.0f);

    m.noiseMode     = noiseMode != nullptr && (noiseEnabled == nullptr || noiseEnabled->get()) ? noiseMode->getIndex() : 0;
    m.noiseLevelDb  = noiseLevel != nullptr ? noiseLevel->get() : -30.0f;
    m.compOn        = compOn != nullptr && compOn->get();
    m.compThreshDb  = compThresh != nullptr ? compThresh->get() : -24.0f;
    m.compRatio     = compRatio != nullptr ? compRatio->get() : 4.0f;
    m.compAttackMs  = compAttack != nullptr ? compAttack->get() : 10.0f;
    m.compReleaseMs = compRelease != nullptr ? compRelease->get() : 150.0f;

    engine.setParams (p1, p2, m);
}

void SubadderAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midiMessages*/)
{
    processAudio (buffer, false);
}

void SubadderAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midiMessages*/)
{
    processAudio (buffer, true);
}

void SubadderAudioProcessor::processAudio (juce::AudioBuffer<float>& buffer, bool bypassed)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    if (n <= 0)
        return;

    pushParamsToEngine();

    // UI 点的"清削波"只在这里消费：音频线程独占这些计数器，不用锁
    if (clipResetRequested.exchange (false, std::memory_order_acquire))
    {
        clipHoldDb = 0.0f;
        compGrHoldDb = 0.0f;
        audioDisplay.clipAmountDb = 0.0f;
        audioDisplay.compGrDb = 0.0f;
        engine.getMeters().maxClipAmountDb = 0.0f;
        engine.getMeters().clipSamples = 0;
    }

    float* l = buffer.getWritePointer (0);
    float* r = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;

    const int scratch = juce::jmax (1, (int) inMono.size());

    for (int off = 0; off < n; )
    {
        const int k = juce::jmin (scratch, n - off);

        for (int i = 0; i < k; ++i)
            inMono[(size_t) i] = 0.5f * (l[off + i] + (r != nullptr ? r[off + i] : l[off + i]));

        engine.process (l + off, r != nullptr ? r + off : nullptr, k);

        // 旁路：引擎照常推进（状态、延迟都连续），输出换成等长的原始输入
        if (bypassed)
        {
            const float* tL = engine.getBypassTapL();
            const float* tR = engine.getBypassTapR();

            for (int i = 0; i < k; ++i)
            {
                l[off + i] = tL[i];

                if (r != nullptr)
                    r[off + i] = tR[i];
            }
        }

        updateSubSpectrum (engine.getSubMonitor1(), k, 1);
        updateSubSpectrum (engine.getSubMonitor2(), k, 2);
        updateDisplay (inMono.data(), k);
        publishSpectrum();

        off += k;
    }

    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
        buffer.clear (ch, 0, n);
}

juce::AudioProcessorEditor* SubadderAudioProcessor::createEditor()
{
    return new SubadderAudioEditor (*this);
}

void SubadderAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("uiScale", (double) getUiScale(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

bool SubadderAudioProcessor::isPresetTree (const juce::ValueTree& tree) const
{
    // APVTS 的根节点类型由构造时传入的名字决定（"PARAMS"），参数都是它的属性。
    // 拿它自己比，不写死字符串，以后改名也不会两边对不上。
    return tree.isValid() && tree.hasType (apvts.state.getType());
}

void SubadderAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto tree = juce::ValueTree::fromXml (*xml);

        // 类型不对（别人的 XML、损坏的文件）就保持现状，不要把工程写坏
        if (! isPresetTree (tree))
            return;

        if (tree.hasProperty ("uiScale"))
            setUiScale ((float) (double) tree.getProperty ("uiScale", 1.0));

        migrateParameterState (tree);
        apvts.replaceState (tree);
    }
}

void SubadderAudioProcessor::updateDisplay (const float* mono, int n)
{
    constexpr int N = kFftSize;

    if ((int) fftHist.size() != N)
        fftHist.assign ((size_t) N, 0.0f);

    const int shift = juce::jmin (n, N);

    if (shift == N)
    {
        std::copy (mono, mono + N, fftHist.begin());
    }
    else
    {
        std::memmove (fftHist.data(), fftHist.data() + shift, sizeof (float) * (size_t) (N - shift));
        std::copy (mono + (n - shift), mono + n, fftHist.begin() + (N - shift));
    }

    std::fill (fftWork.begin(), fftWork.end(), 0.0f);

    for (int i = 0; i < N; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * 3.14159265358979323846 * i / (N - 1));
        fftWork[(size_t) i] = (float) (fftHist[(size_t) i] * w);
    }

    fft.performFrequencyOnlyForwardTransform (fftWork.data());

    const double sr = getSampleRate() > 0.0 ? getSampleRate() : 48000.0;
    constexpr double fLo = 20.0, fHi = 500.0;

    float raw[kSpecBins] = {};
    computeLogSpectrumDb (fftWork.data(), N, sr, fLo, fHi, raw, kSpecBins);

    // 平滑状态归音频线程私有，不进锁
    for (int b = 0; b < kSpecBins; ++b)
    {
        float& s = specLocal[0][b];
        const float coeff = (raw[b] > s) ? 0.55f : 0.22f;
        s += coeff * (raw[b] - s);
    }

    const float blockSec = (float) n / (float) sr;
    const auto& em = engine.getMeters();

    audioDisplay.inPeakDb = em.inPeakDb;
    audioDisplay.outPeakDb = em.outPeakDb;
    audioDisplay.subPeakDb[0] = em.subPeakDb[0];
    audioDisplay.subPeakDb[1] = em.subPeakDb[1];

    clipHoldDb = juce::jmax (em.clipAmountDb, clipHoldDb * std::exp (-blockSec / 0.35f));
    audioDisplay.clipAmountDb = clipHoldDb;

    // GR 峰值保持（约 0.8s 缓释）
    const float grAbs = std::abs (em.compGrDb);
    compGrHoldDb = juce::jmax (grAbs, compGrHoldDb * std::exp (-blockSec / 0.8f));
    audioDisplay.compGrDb = -compGrHoldDb;

    audioDisplay.subFreq[0]  = engine.getVoice1().getCurrentFreq();
    audioDisplay.subFreq[1]  = engine.getSpectral().getDisplayFreq();
    audioDisplay.subLevel[0] = engine.getVoice1().getDisplayLevel();
    audioDisplay.subLevel[1] = engine.getSpectral().getDisplayLevel();
    audioDisplay.subMidi[0]  = engine.getVoice1().getNoteMidi();
    audioDisplay.subMidi[1]  = engine.getSpectral().getNoteMidi();
    audioDisplay.subOn[0]    = v1Refs.enabled != nullptr && v1Refs.enabled->get();
    audioDisplay.subOn[1]    = specRefs.enabled != nullptr && specRefs.enabled->get();

    // 只试锁：UI 恰好在读就跳过这一块（60 Hz 的表丢一帧看不出来），音频线程永远不等
    {
        const juce::SpinLock::ScopedTryLockType sl (displayLock);

        if (sl.isLocked())
            displayState = audioDisplay;
    }
}

void SubadderAudioProcessor::updateSubSpectrum (const float* subMono, int n, int which)
{
    constexpr int N = kFftSize;

    if (n <= 0)
        return;

    std::vector<float>& hist = (which == 2) ? subHist2 : subHist1;
    float* out = specLocal[which == 2 ? 2 : 1];

    if ((int) hist.size() != N)
        hist.assign ((size_t) N, 0.0f);

    const int shift = juce::jmin (n, N);

    if (shift == N)
    {
        std::copy (subMono, subMono + N, hist.begin());
    }
    else
    {
        std::memmove (hist.data(), hist.data() + shift, sizeof (float) * (size_t) (N - shift));
        std::copy (subMono + (n - shift), subMono + n, hist.begin() + (N - shift));
    }

    std::fill (fftWork.begin(), fftWork.end(), 0.0f);

    for (int i = 0; i < N; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * 3.14159265358979323846 * i / (N - 1));
        fftWork[(size_t) i] = (float) (hist[(size_t) i] * w);
    }

    fft.performFrequencyOnlyForwardTransform (fftWork.data());

    const double sr = getSampleRate() > 0.0 ? getSampleRate() : 48000.0;
    float raw[kSpecBins] = {};
    computeLogSpectrumDb (fftWork.data(), N, sr, kSubSpecLo, kSubSpecHi, raw, kSpecBins);

    // 平滑已在 computeLogSpectrumDb 内部完成（三次 [1 2 1]/4）
    for (int b = 0; b < kSpecBins; ++b)
    {
        const float coeff = (raw[b] > out[b]) ? 0.55f : 0.12f;
        out[b] += coeff * (raw[b] - out[b]);
    }
}

void SubadderAudioProcessor::publishSpectrum() noexcept
{
    const uint32_t s = specSeq.load (std::memory_order_relaxed);

    specSeq.store (s + 1, std::memory_order_relaxed);        // 奇数 = 正在写
    std::atomic_thread_fence (std::memory_order_release);

    for (int c = 0; c < 3; ++c)
        for (int b = 0; b < kSpecBins; ++b)
            specPub[c][b].store (specLocal[c][b], std::memory_order_relaxed);

    std::atomic_thread_fence (std::memory_order_release);
    specSeq.store (s + 2, std::memory_order_release);
}

bool SubadderAudioProcessor::readSpectrum (float* inputBins, float* sub1Bins, float* sub2Bins) const noexcept
{
    const uint32_t seq0 = specSeq.load (std::memory_order_acquire);

    if ((seq0 & 1u) != 0)
        return false;       // 正在写，这一帧不要

    for (int b = 0; b < kSpecBins; ++b)
    {
        inputBins[b] = specPub[0][b].load (std::memory_order_relaxed);
        sub1Bins[b]  = specPub[1][b].load (std::memory_order_relaxed);
        sub2Bins[b]  = specPub[2][b].load (std::memory_order_relaxed);
    }

    std::atomic_thread_fence (std::memory_order_acquire);
    return specSeq.load (std::memory_order_relaxed) == seq0;
}

SubadderAudioProcessor::Display SubadderAudioProcessor::getDisplay() const
{
    const juce::SpinLock::ScopedLockType sl (displayLock);
    return displayState;
}

void SubadderAudioProcessor::resetClipHold()
{
    // 只置请求位；计数器归音频线程所有
    clipResetRequested.store (true, std::memory_order_release);
}

// ============================================================================
// 预设数组（Default + 用户保存的 .subadder 文件）
// ============================================================================

juce::File SubadderAudioProcessor::getPresetDirectory() const
{
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("CopyMachine")
                   .getChildFile ("Subadder")
                   .getChildFile ("Presets");
    if (! dir.exists())
        dir.createDirectory();
    return dir;
}

void SubadderAudioProcessor::refreshPresetList()
{
    presets.clear();
    presets.push_back ({ "Default", juce::File{} });

    auto dir = getPresetDirectory();
    juce::Array<juce::File> files;
    dir.findChildFiles (files, juce::File::findFiles, false, "*.subadder;*.xml");
    files.sort();

    for (const auto& f : files)
        presets.push_back ({ f.getFileNameWithoutExtension(), f });

    if (currentProgram >= (int) presets.size())
        currentProgram = 0;
}

juce::StringArray SubadderAudioProcessor::getPresetNames() const
{
    juce::StringArray arr;
    for (const auto& p : presets)
        arr.add (p.name);
    return arr;
}

int SubadderAudioProcessor::getNumPrograms()
{
    return juce::jmax (1, (int) presets.size());
}

const juce::String SubadderAudioProcessor::getProgramName (int index)
{
    if (index >= 0 && index < (int) presets.size())
        return presets[(size_t) index].name;
    return "Default";
}

void SubadderAudioProcessor::setCurrentProgram (int index)
{
    selectPreset (index);
}

void SubadderAudioProcessor::selectPreset (int index)
{
    if (index < 0 || index >= (int) presets.size())
        return;

    const int prevProgram = currentProgram;
    const juce::String prevName = currentPresetName;

    const auto& entry = presets[(size_t) index];

    if (index == 0 || ! entry.file.existsAsFile())
    {
        apvts.replaceState (defaultState.createCopy());
        currentProgram = index;
        currentPresetName = entry.name;
        return;
    }

    // 文件坏了或者根本不是本插件的状态：不切换，保持当前预设不变
    if (! loadPresetFromFile (entry.file))
    {
        currentProgram = prevProgram;
        currentPresetName = prevName;
    }
}

void SubadderAudioProcessor::prevPreset()
{
    if (presets.empty())
        return;
    const int cur = juce::jmax (0, currentProgram);
    const int next = (cur - 1 + (int) presets.size()) % (int) presets.size();
    selectPreset (next);
}

void SubadderAudioProcessor::nextPreset()
{
    if (presets.empty())
        return;
    const int cur = juce::jmax (0, currentProgram);
    const int next = (cur + 1) % (int) presets.size();
    selectPreset (next);
}

bool SubadderAudioProcessor::savePresetToFile (const juce::File& file)
{
    auto target = file;
    if (target.getFileExtension().isEmpty())
        target = target.withFileExtension (".subadder");

    auto state = apvts.copyState();
    auto xml = state.createXml();
    if (xml == nullptr)
        return false;

    if (! xml->writeTo (target))
        return false;

    refreshPresetList();
    currentPresetName = target.getFileNameWithoutExtension();

    // 存到预设目录外时数组里没有它：索引置 -1，否则界面会拿旧索引把新名字盖掉
    currentProgram = -1;

    for (int i = 0; i < (int) presets.size(); ++i)
    {
        if (presets[(size_t) i].file == target)
        {
            currentProgram = i;
            break;
        }
    }

    return true;
}

bool SubadderAudioProcessor::loadPresetFromFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr)
        return false;

    auto tree = juce::ValueTree::fromXml (*xml);

    // 合法但无关的 XML（别的插件的预设、手改坏的）不能当预设收进来
    if (! isPresetTree (tree))
        return false;

    migrateParameterState (tree);
    apvts.replaceState (tree);
    currentPresetName = file.getFileNameWithoutExtension();

    for (int i = 0; i < (int) presets.size(); ++i)
    {
        if (presets[(size_t) i].file == file)
        {
            currentProgram = i;
            return true;
        }
    }

    currentProgram = -1;
    return true;
}

void SubadderAudioProcessor::resetToDefault()
{
    currentProgram = 0;
    currentPresetName = "Default";
    apvts.replaceState (defaultState.createCopy());
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SubadderAudioProcessor();
}
