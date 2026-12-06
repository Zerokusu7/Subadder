// processor 冒烟 + 回归测试：直接实例化插件处理器，跑音频，不进宿主。
// 目的：把"宿主里一处理就崩 / 出了某类回归"变成可控的进程内判据。
// 位置：Tests/ProcessorSmoke.cpp；由 CMake 目标 SubadderSmoke 编译。
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/UI/Controls.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

static int g_fail = 0;

static void check (bool ok, const char* name, const std::string& detail)
{
    std::printf ("%s  %-26s %s\n", ok ? "PASS" : "FAIL", name, detail.c_str());

    if (! ok)
        ++g_fail;
}

static std::string f2s (double v, int prec = 4)
{
    char buf[64];
    std::snprintf (buf, sizeof (buf), "%.*f", prec, v);
    return buf;
}

static void setP (SubadderAudioProcessor& proc, const char* id, float v)
{
    if (auto* p = proc.apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (v));
}

static void fillTone (juce::AudioBuffer<float>& b, long long& sampleIdx, double freq, float amp, double fs)
{
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
    {
        auto* d = b.getWritePointer (ch);

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = (double) (sampleIdx + i) / fs;
            d[i] = amp * (float) std::sin (2.0 * 3.14159265358979323846 * freq * t);
        }
    }

    sampleIdx += b.getNumSamples();
}

// 频谱快照读一次（无锁接口）
struct SpecRead
{
    float in[SubadderAudioProcessor::kSpectrumBins] {};
    float s1[SubadderAudioProcessor::kSpectrumBins] {};
    float s2[SubadderAudioProcessor::kSpectrumBins] {};
    bool ok = false;
};

static SpecRead readSpec (const SubadderAudioProcessor& proc)
{
    SpecRead r;
    r.ok = proc.readSpectrum (r.in, r.s1, r.s2);
    return r;
}

int main()
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    juce::ScopedJuceInitialiser_GUI guiInit;   // 组件测试要用消息管理器

    std::printf ("step1: before ctor\n");
    SubadderAudioProcessor proc;
    std::printf ("step2: ctor ok\n");

    proc.prepareToPlay (48000.0, 512);
    std::printf ("step3: prepare ok\n");

    const int latency = proc.getLatencySamples();
    std::printf ("prepared, latency=%d\n", latency);
    check (latency > 0, "latency", "上报 " + f2s (latency, 0) + " 采样");
    check (proc.getTailLengthSeconds() > 0.5, "tail",
           "尾音 " + f2s (proc.getTailLengthSeconds(), 2) + " s（0 会被导出按尾音截断）");

    {
        auto* snap = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter ("v1_snap"));
        check (snap != nullptr && snap->choices.size() == 2
                   && snap->choices[0] == "FREQ" && snap->choices[1] == "Note",
               "snap-choices", "宿主提供 FREQ 和 Note 两档");
        check (proc.apvts.getParameter ("v1_keyRoot") == nullptr,
               "key-root-removed", "宿主不再暴露 v1_keyRoot");

        auto legacy = proc.apvts.copyState();
        for (const auto* id : { "noiseEnabled", "driveEnabled", "clipEnabled", "driveMode" })
        {
            const auto param = legacy.getChildWithProperty ("id", id);
            if (param.isValid()) legacy.removeChild (param, nullptr);
        }
        auto oldSnap = legacy.getChildWithProperty ("id", "v1_snap");
        check (oldSnap.isValid(), "legacy-snap-child", "找到旧 PARAMS 参数节点");
        oldSnap.setProperty ("value", 2.0, nullptr);
        juce::ValueTree oldKey ("PARAM");
        oldKey.setProperty ("id", "v1_keyRoot", nullptr);
        oldKey.setProperty ("value", 5.0, nullptr);
        legacy.addChild (oldKey, -1, nullptr);
        if (auto xml = legacy.createXml())
        {
            juce::MemoryBlock data;
            juce::AudioProcessor::copyXmlToBinary (*xml, data);
            setP (proc, "v1_snap", 0.0f);
            setP (proc, "noiseEnabled", 0.0f);
            setP (proc, "driveEnabled", 0.0f);
            setP (proc, "clipEnabled", 0.0f);
            setP (proc, "driveMode", 3.0f);
            proc.setStateInformation (data.getData(), (int) data.getSize());
            check (proc.apvts.getRawParameterValue ("noiseEnabled")->load() == 1.0f
                   && proc.apvts.getRawParameterValue ("driveEnabled")->load() == 1.0f
                   && proc.apvts.getRawParameterValue ("clipEnabled")->load() == 1.0f
                   && proc.apvts.getRawParameterValue ("driveMode")->load() == 0.0f,
                   "legacy-fx-state", "旧工程保留原 FX 开关行为与 Tube 模式");
            auto* value = proc.apvts.getRawParameterValue ("v1_snap");
            check (value != nullptr && value->load() == 1.0f,
                   "legacy-host-snap", "宿主旧 KEY 档迁移到 Note");

            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("subadder_legacy_snap_test.subadder");
            const bool written = xml->writeTo (file);
            setP (proc, "v1_snap", 0.0f);
            const bool loaded = written && proc.loadPresetFromFile (file);
            check (loaded && value != nullptr && value->load() == 1.0f,
                   "legacy-preset-snap", "预设旧 KEY 档迁移到 Note");
            file.deleteFile();
        }
        else check (false, "legacy-state-xml", "旧状态序列化失败");
        setP (proc, "v1_snap", 0.0f);
    }

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    for (int block = 0; block < 50; ++block)
    {
        buffer.clear();

        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);

            for (int i = 0; i < 512; ++i)
            {
                const double t = (block * 512 + i) / 48000.0;
                d[i] = 0.2f * (float) std::sin (2.0 * 3.14159265358979 * 60.0 * t);
            }
        }

        proc.processBlock (buffer, midi);

        if (block == 0 || block == 49)
        {
            juce::MemoryBlock state;
            proc.getStateInformation (state);
            std::printf ("block %2d  out peak %.4f  state %d bytes\n", block,
                         (double) buffer.getMagnitude (0, 512), (int) state.getSize());
        }
    }

    // 再试几个不同的块长，覆盖分段处理
    for (int n : { 1, 32, 511, 1024, 2048, 4096 })
    {
        juce::AudioBuffer<float> b (2, n);
        b.clear();
        proc.processBlock (b, midi);
        std::printf ("blocksize %5d ok\n", n);
    }

    // 状态读写
    {
        juce::MemoryBlock state;
        proc.getStateInformation (state);
        proc.setStateInformation (state.getData(), (int) state.getSize());
        std::printf ("state roundtrip ok (%d bytes)\n", (int) state.getSize());
        check (state.getSize() > 0, "state-roundtrip", "写回成功");
    }

    // 频谱监视器：喂 60 Hz 正弦，看峰值 bin 是否落在 60 Hz 附近
    {
        juce::AudioBuffer<float> b (2, 512);

        for (int blk = 0; blk < 200; ++blk)
        {
            for (int ch = 0; ch < 2; ++ch)
            {
                auto* d = b.getWritePointer (ch);
                for (int i = 0; i < 512; ++i)
                    d[i] = 0.3f * (float) std::sin (2.0 * 3.14159265358979 * 60.0 * (blk * 512 + i) / 48000.0);
            }

            proc.processBlock (b, midi);
        }

        const auto spec = readSpec (proc);
        int argmax = 0;

        for (int i = 1; i < SubadderAudioProcessor::kSpectrumBins; ++i)
            if (spec.in[i] > spec.in[argmax]) argmax = i;

        const double fPeak = 20.0 * std::pow (500.0 / 20.0,
                                              (double) argmax / (double) (SubadderAudioProcessor::kSpectrumBins - 1));

        std::printf ("spectrum: peak at bin %d = %.1f Hz, %.1f dB\n", argmax, fPeak, (double) spec.in[argmax]);
        check (spec.ok, "spectrum-read", "无锁快照可读");
        check (std::abs (fPeak - 60.0) < 12.0, "spectrum-peak", "峰位 " + f2s (fPeak, 1) + " Hz（期望 60）");
    }

    // SUB 2（频谱下移）走插件参数路径：110 Hz 输入应出 55 Hz
    {
        proc.prepareToPlay (48000.0, 512);

        setP (proc, "v2_enabled", 1.0f);
        setP (proc, "v2_band", 0.6f);
        setP (proc, "v2_voices", 6.0f);
        setP (proc, "v2_level", -6.0f);
        setP (proc, "v2_subLPOn", 0.0f);
        setP (proc, "v1_enabled", 0.0f);

        auto runOct = [&] (int octIndex)
        {
            setP (proc, "v2_oct", (float) octIndex);

            juce::AudioBuffer<float> b (2, 512);
            std::vector<float> out;
            out.reserve (512 * 300);

            for (int blk = 0; blk < 300; ++blk)
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    auto* d = b.getWritePointer (ch);
                    for (int i = 0; i < 512; ++i)
                    {
                        const double t = (blk * 512 + i) / 48000.0;
                        const double saw = std::sin (2.0 * 3.14159265358979 * 55.0 * t)
                                         + 0.5  * std::sin (2.0 * 3.14159265358979 * 110.0 * t)
                                         + 0.33 * std::sin (2.0 * 3.14159265358979 * 165.0 * t)
                                         + 0.25 * std::sin (2.0 * 3.14159265358979 * 220.0 * t)
                                         + 0.2  * std::sin (2.0 * 3.14159265358979 * 275.0 * t);
                        d[i] = (float) (0.15 * saw);
                    }
                }

                proc.processBlock (b, midi);

                if (blk > 200)
                    for (int i = 0; i < 512; ++i)
                    {
                        // 干路按上报延迟对齐后再减，否则残留的就是输入自己
                        const double t = (double) (blk * 512 + i - latency) / 48000.0;
                        const double dry = (t >= 0.0)
                            ? 0.15 * (std::sin (2.0 * 3.14159265358979 * 55.0 * t)
                                    + 0.5  * std::sin (2.0 * 3.14159265358979 * 110.0 * t)
                                    + 0.33 * std::sin (2.0 * 3.14159265358979 * 165.0 * t)
                                    + 0.25 * std::sin (2.0 * 3.14159265358979 * 220.0 * t)
                                    + 0.2  * std::sin (2.0 * 3.14159265358979 * 275.0 * t))
                            : 0.0;
                        out.push_back (b.getReadPointer (0)[i] - (float) dry);
                    }
            }

            double best = -1.0e9, bestF = 0.0;

            for (double fr = 20.0; fr <= 220.0; fr += 0.5)
            {
                const double w = 2.0 * 3.14159265358979 * fr / 48000.0;
                double re = 0.0, im = 0.0;

                for (size_t i = 0; i < out.size(); ++i)
                {
                    re += out[i] * std::cos (w * (double) i);
                    im -= out[i] * std::sin (w * (double) i);
                }

                const double mag = std::sqrt (re * re + im * im) * 2.0 / (double) out.size();

                if (mag > best) { best = mag; bestF = fr; }
            }

            std::printf ("SUB2 oct=%d 输出主频 %.1f Hz，幅度 %.5f\n", octIndex, bestF, best);
            return bestF;
        };

        const double got[3] = { runOct (0), runOct (1), runOct (2) };
        const double want[3] = { 55.0, 27.5, 110.0 };

        for (int k = 0; k < 3; ++k)
            check (std::abs (got[k] - want[k]) <= 3.0, "sub2-oct",
                   "oct" + std::to_string (k) + " 实测 " + f2s (got[k], 1) + " Hz（期望 " + f2s (want[k], 1) + "）");

        // SUB 总线频谱：最后一次是 ÷1，峰应落在 110 Hz
        const auto spec = readSpec (proc);
        int argmax = 0;

        for (int i = 1; i < SubadderAudioProcessor::kSpectrumBins; ++i)
            if (spec.s2[i] > spec.s2[argmax]) argmax = i;

        const double fPeak = 20.0 * std::pow (1000.0 / 20.0,
                                              (double) argmax / (double) (SubadderAudioProcessor::kSpectrumBins - 1));

        std::printf ("sub spectrum: peak bin %d = %.1f Hz, %.1f dB\n", argmax, fPeak, (double) spec.s2[argmax]);
        check (std::abs (fPeak - 110.0) <= 8.0, "sub-spectrum-peak", "峰位 " + f2s (fPeak, 1) + " Hz");
    }

    // 噪声与压缩走插件参数路径
    {
        proc.prepareToPlay (48000.0, 512);

        setP (proc, "v1_enabled", 0.0f);
        setP (proc, "v2_enabled", 0.0f);
        setP (proc, "compOn", 0.0f);
        setP (proc, "noiseMode", 0.0f);
        setP (proc, "noiseLevel", -20.0f);

        juce::AudioBuffer<float> b (2, 512);
        juce::MidiBuffer midi2;

        auto runSilence = [&] (double& rmsOut)
        {
            double acc = 0.0;
            int cnt = 0;

            for (int blk = 0; blk < 120; ++blk)
            {
                b.clear();
                proc.processBlock (b, midi2);

                if (blk > 60)
                {
                    for (int i = 0; i < 512; ++i)
                    {
                        const double v = b.getReadPointer (0)[i];
                        acc += v * v;
                        ++cnt;
                    }
                }
            }

            rmsOut = std::sqrt (acc / std::max (1, cnt));
        };

        double rmsOff = 0.0, rmsOn = 0.0;
        runSilence (rmsOff);
        setP (proc, "noiseMode", 1.0f);
        runSilence (rmsOn);

        std::printf ("noise via APVTS: off=%.6f on=%.6f\n", rmsOff, rmsOn);
        check (rmsOn > 5.0e-4 && rmsOn > rmsOff * 10.0, "noise-param", "off=" + f2s (rmsOff, 6) + " on=" + f2s (rmsOn, 6));

        // 压缩：用 SUB1 的 50 Hz，比较压缩前后
        setP (proc, "noiseMode", 0.0f);
        setP (proc, "v1_enabled", 1.0f);
        setP (proc, "v1_level", -3.0f);
        setP (proc, "compThresh", -30.0f);
        setP (proc, "compRatio", 8.0f);

        auto runTone = [&] (bool compOn, double& peakOut)
        {
            setP (proc, "compOn", compOn ? 1.0f : 0.0f);
            float pk = 0.0f;

            for (int blk = 0; blk < 200; ++blk)
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    auto* d = b.getWritePointer (ch);
                    for (int i = 0; i < 512; ++i)
                    {
                        const double tt = (blk * 512 + i) / 48000.0;
                        d[i] = 0.3f * (float) std::sin (2.0 * 3.14159265358979 * 50.0 * tt);
                    }
                }

                proc.processBlock (b, midi2);

                if (blk > 150)
                    pk = std::max (pk, b.getMagnitude (0, 512));
            }

            peakOut = pk;
        };

        double pkNo = 0.0, pkYes = 0.0;
        runTone (false, pkNo);
        runTone (true, pkYes);

        std::printf ("comp via APVTS: off=%.4f on=%.4f\n", pkNo, pkYes);
        check (pkYes < pkNo * 0.6, "comp-param", "off=" + f2s (pkNo, 4) + " on=" + f2s (pkYes, 4));

        subadder::CompHistorySample histBuf[256];
        const int popped = proc.popCompHistory (histBuf, 256);
        float minGr = 0.0f;

        for (int i = 0; i < popped; ++i)
            minGr = std::min (minGr, histBuf[i].grDb);

        std::printf ("comp history popped=%d minGr=%.2f dB dispGr=%.2f dB\n",
                     popped, (double) minGr, (double) proc.getDisplay().compGrDb);
        check (popped > 0 && minGr < -1.0f, "comp-history", "popped=" + f2s (popped, 0) + " minGr=" + f2s (minGr, 2));

        setP (proc, "compOn", 0.0f);
        setP (proc, "v1_enabled", 0.0f);
    }

    // ========================================================================
    // 回归 1：旁路延迟与透明性（48 kHz），开关前后时序一致
    // ========================================================================
    {
        SubadderAudioProcessor a, b;
        a.prepareToPlay (48000.0, 512);
        b.prepareToPlay (48000.0, 512);

        const int lat = a.getLatencySamples();
        const int blocks = 12;
        const int n = blocks * 512;

        std::vector<float> in ((size_t) n, 0.0f);

        for (int i = 0; i < n; ++i)
            in[(size_t) i] = 0.3f * (float) std::sin (2.0 * 3.14159265358979 * 100.0 * i / 48000.0);

        std::vector<float> outNormal ((size_t) n, 0.0f), outBypass ((size_t) n, 0.0f);

        auto runInto = [&] (SubadderAudioProcessor& p, std::vector<float>& dst, bool bypassed)
        {
            for (int blk = 0; blk < blocks; ++blk)
            {
                juce::AudioBuffer<float> buf (2, 512);

                for (int ch = 0; ch < 2; ++ch)
                {
                    auto* d = buf.getWritePointer (ch);
                    for (int i = 0; i < 512; ++i)
                        d[i] = in[(size_t) (blk * 512 + i)];
                }

                if (bypassed)
                    p.processBlockBypassed (buf, midi);
                else
                    p.processBlock (buf, midi);

                for (int i = 0; i < 512; ++i)
                    dst[(size_t) (blk * 512 + i)] = buf.getReadPointer (0)[i];
            }
        };

        // 两条 sub 都关、压缩关：正常路径本身就是"延迟后的干路"
        for (auto* p : { &a, &b })
        {
            setP (*p, "v1_enabled", 0.0f);
            setP (*p, "v2_enabled", 0.0f);
            setP (*p, "noiseMode", 0.0f);
            setP (*p, "compOn", 0.0f);
        }

        runInto (a, outNormal, false);
        runInto (b, outBypass, true);

        double maxDiff = 0.0;
        double bypassVsDelayed = 0.0;

        for (int i = lat; i < n; ++i)
        {
            maxDiff = std::max (maxDiff, std::abs ((double) outBypass[(size_t) i] - outNormal[(size_t) i]));
            bypassVsDelayed = std::max (bypassVsDelayed,
                                        std::abs ((double) outBypass[(size_t) i] - (double) in[(size_t) (i - lat)]));
        }

        check (bypassVsDelayed < 1.0e-6, "bypass-latency",
               "旁路 = 输入延迟 " + f2s (lat, 0) + " 采样，maxDiff=" + f2s (bypassVsDelayed, 9));
        check (maxDiff < 1.0e-6, "bypass-vs-normal",
               "旁路与正常处理逐采样一致，maxDiff=" + f2s (maxDiff, 9));

        // 开关连续性：先正常跑一段，再切旁路，输出应恰好接上"延迟输入"
        SubadderAudioProcessor c;
        c.prepareToPlay (48000.0, 512);
        setP (c, "v1_enabled", 0.0f);
        setP (c, "v2_enabled", 0.0f);

        std::vector<float> outSwitch ((size_t) n, 0.0f);
        double switchMaxDiff = 0.0;

        for (int blk = 0; blk < blocks; ++blk)
        {
            juce::AudioBuffer<float> buf (2, 512);

            for (int ch = 0; ch < 2; ++ch)
            {
                auto* d = buf.getWritePointer (ch);
                for (int i = 0; i < 512; ++i)
                    d[i] = in[(size_t) (blk * 512 + i)];
            }

            if (blk < 5)
                c.processBlock (buf, midi);
            else
                c.processBlockBypassed (buf, midi);

            for (int i = 0; i < 512; ++i)
            {
                const int idx = blk * 512 + i;
                outSwitch[(size_t) idx] = buf.getReadPointer (0)[i];

                if (idx >= lat)
                    switchMaxDiff = std::max (switchMaxDiff,
                                              std::abs ((double) outSwitch[(size_t) idx] - (double) in[(size_t) (idx - lat)]));
            }
        }

        check (switchMaxDiff < 1.0e-6, "bypass-switch",
               "正常→旁路不跳，maxDiff=" + f2s (switchMaxDiff, 9));

        // 宿主 reset（VST3 setProcessing(false) 走这条路）之后不能残留旧延迟内容
        SubadderAudioProcessor d;
        d.prepareToPlay (48000.0, 512);
        setP (d, "v1_enabled", 1.0f);
        setP (d, "v1_level", 0.0f);

        long long idx = 0;
        for (int blk = 0; blk < 40; ++blk)
        {
            juce::AudioBuffer<float> buf (2, 512);
            fillTone (buf, idx, 60.0, 0.5f, 48000.0);
            d.processBlock (buf, midi);
        }

        d.reset();      // 只置请求位，音频线程下一块消费

        float residual = 0.0f;

        for (int blk = 0; blk < 20; ++blk)
        {
            juce::AudioBuffer<float> buf (2, 512);
            buf.clear();
            d.processBlock (buf, midi);

            if (blk > 2)
                residual = std::max (residual, buf.getMagnitude (0, 512));
        }

        check (residual < 1.0e-5f, "reset-tail",
               "reset 后静音输入残余 " + f2s (20.0 * std::log10 (std::max (1.0e-12, (double) residual)), 1) + " dBFS");

        // 削波清零：UI 只置位，音频线程消费
        d.resetClipHold();
        juce::AudioBuffer<float> cb (2, 512);
        cb.clear();
        d.processBlock (cb, midi);
        check (d.getDisplay().clipAmountDb <= 0.0f && d.engine.getMeters().clipSamples == 0,
               "clip-reset", "清零后 clipAmountDb=0、clipSamples=0");
    }

    {
        auto output = [] (float ratio) {
            SubadderAudioProcessor p;
            setP (p, "v1_enabled", 0.0f);
            setP (p, "v2_enabled", 0.0f);
            setP (p, "clipEnabled", 0.0f);
            setP (p, "compOn", 1.0f);
            setP (p, "compMode", 1.0f);
            setP (p, "compThresh", -24.0f);
            setP (p, "compAttack", 1.0f);
            setP (p, "compRatio", ratio);
            p.prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> b (2, 512);
            juce::MidiBuffer midi;
            for (int i = 0; i < 40; ++i)
            {
                for (int ch = 0; ch < 2; ++ch)
                    std::fill_n (b.getWritePointer (ch), 512, 0.125f);
                p.processBlock (b, midi);
            }
            return b.getSample (0, 511);
        };
        const auto unity = output (1.0f);
        const auto soft = output (0.5f);
        const auto compressed = output (2.0f);
        const auto overThreshold = 0.125f / std::pow (10.0f, -24.0f / 20.0f);
        check (std::abs (unity - 0.125f) < 0.001f
                   && std::abs (soft - unity * overThreshold) < 0.002f
                   && std::abs (compressed - unity / std::sqrt (overThreshold)) < 0.002f,
               "ratio-0.5-expansion", "0.5:1 output " + f2s (soft)
                   + "; 1:1 " + f2s (unity) + "; 2:1 " + f2s (compressed));
    }

    {
        auto render = [] (const char* gate, bool enabled, int mode)
        {
            SubadderAudioProcessor p;
            const bool drive = juce::String (gate) == "driveEnabled";
            const bool noise = juce::String (gate) == "noiseEnabled";
            setP (p, "v1_enabled", drive ? 1.0f : 0.0f);
            setP (p, "v1_level", 0.0f);
            setP (p, "v2_enabled", 0.0f);
            setP (p, "noiseMode", noise ? (float) mode : 0.0f);
            setP (p, "noiseLevel", -18.0f);
            setP (p, "driveMode", drive ? (float) mode : 0.0f);
            setP (p, "harmDrive", drive ? 18.0f : 0.0f);
            setP (p, "clipMode", 1.0f);
            setP (p, "ceiling", -6.0f);
            setP (p, "clipEnabled", 0.0f);
            setP (p, gate, enabled ? 1.0f : 0.0f);
            p.prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> b (2, 512);
            juce::MidiBuffer midi;
            long long sample = 0;
            for (int i = 0; i < 28; ++i)
            {
                fillTone (b, sample, 50.0, noise ? 0.0f : (drive ? 0.23f : 0.8f), 48000.0);
                p.processBlock (b, midi);
            }
            const auto* tail = b.getReadPointer (0);
            return std::vector<float> (tail, tail + 512);
        };
        auto rms = [] (const std::vector<float>& a, const std::vector<float>& b) {
            double energy = 0.0;
            for (size_t i = 0; i < a.size(); ++i) { const double d = a[i] - b[i]; energy += d * d; }
            return std::sqrt (energy / (double) a.size());
        };
        const auto bypass = render ("clipEnabled", false, 0);
        const auto clipped = render ("clipEnabled", true, 0);
        const std::vector<float> silence (512, 0.0f);
        auto peak = [] (const std::vector<float>& a) { float p = 0.0f; for (float v : a) p = std::max (p, std::abs (v)); return p; };
        check (peak (bypass) > 0.75f && peak (clipped) < 0.52f,
               "clip-lever-dsp", "旁路峰值 " + f2s (peak (bypass)) + "，开启峰值 " + f2s (peak (clipped)));
        check (rms (render ("noiseEnabled", false, 3), silence) < 0.00001
                   && rms (render ("noiseEnabled", true, 3), silence) > 0.0001,
               "noise-lever-dsp", "关闭静音，打开实际生成 Brown 噪声");
        std::vector<std::vector<float>> shapes;
        shapes.push_back (render ("driveEnabled", false, 0));
        bool distinct = true;
        for (int mode = 0; mode < 5; ++mode)
        {
            auto out = render ("driveEnabled", true, mode);
            for (const auto& previous : shapes) distinct = distinct && rms (out, previous) > 0.0001;
            shapes.push_back (std::move (out));
        }
        check (distinct, "drive-types-dsp", "五种曲线的输出互不相同，并与旁路不同");
    }

    // ========================================================================
    // 回归 2：Tube Drive 0 ↔ 非 0 切换不跳、延迟不变
    // ========================================================================
    {
        SubadderAudioProcessor p;
        p.prepareToPlay (48000.0, 512);

        setP (p, "v1_enabled", 1.0f);
        setP (p, "v1_freq", 50.0f);
        setP (p, "v1_level", 0.0f);
        setP (p, "v2_enabled", 0.0f);
        setP (p, "harmDrive", 0.0f);

        long long si = 0;
        std::vector<float> out;

        auto run = [&] (int nBlocks)
        {
            for (int blk = 0; blk < nBlocks; ++blk)
            {
                juce::AudioBuffer<float> buf (2, 512);
                fillTone (buf, si, 60.0, 0.5f, 48000.0);
                p.processBlock (buf, midi);

                for (int i = 0; i < 512; ++i)
                    out.push_back (buf.getReadPointer (0)[i]);
            }
        };

        run (40);                       // Drive = 0
        setP (p, "harmDrive", 12.0f);
        const int switchAt = (int) out.size();
        run (40);                       // Drive = 12
        setP (p, "harmDrive", 0.0f);
        run (40);                       // 再关回去

        auto maxDelta = [&] (int from, int to)
        {
            float m = 0.0f;
            for (int i = std::max (1, from); i < to; ++i)
                m = std::max (m, std::abs (out[(size_t) i] - out[(size_t) (i - 1)]));
            return m;
        };

        const float steady = std::max (maxDelta (2000, switchAt - 1), maxDelta (switchAt + 2000, switchAt + 8000));
        const float around = maxDelta (switchAt - 400, switchAt + 1400);

        check (around < steady * 1.8f + 0.01f, "tube-switch",
               "切换处最大步进 " + f2s (around, 4) + " vs 稳态 " + f2s (steady, 4));
        check (p.getLatencySamples() == latency, "tube-latency",
               "延迟保持 " + f2s (p.getLatencySamples(), 0));
    }

    // ========================================================================
    // 回归 3：SUB 关闭再打开不吐旧音
    // ========================================================================
    {
        SubadderAudioProcessor p;
        p.prepareToPlay (48000.0, 512);

        setP (p, "v1_enabled", 1.0f);
        setP (p, "v1_freq", 50.0f);
        setP (p, "v1_level", -3.0f);
        setP (p, "v1_decay", 150.0f);
        setP (p, "v2_enabled", 0.0f);

        long long si = 0;
        float steadyPeak = 0.0f;

        auto run = [&] (int nBlocks, bool measure)
        {
            float pk = 0.0f;

            for (int blk = 0; blk < nBlocks; ++blk)
            {
                juce::AudioBuffer<float> buf (2, 512);
                fillTone (buf, si, 60.0, 0.5f, 48000.0);
                p.processBlock (buf, midi);

                if (measure)
                    for (int i = 0; i < 512; ++i)
                        pk = std::max (pk, std::abs (buf.getReadPointer (0)[i]));
            }

            return pk;
        };

        steadyPeak = run (60, true);
        setP (p, "v1_enabled", 0.0f);
        run (40, false);
        setP (p, "v1_enabled", 1.0f);
        const float reopenPeak = run (10, true);

        check (reopenPeak < steadyPeak * 1.5f + 0.02f, "sub-reopen",
               "重开峰值 " + f2s (reopenPeak, 4) + " vs 稳态 " + f2s (steadyPeak, 4));

        // 电平到底同理
        setP (p, "v1_level", -60.0f);
        run (30, false);
        setP (p, "v1_level", -3.0f);
        const float reopenPeak2 = run (10, true);

        check (reopenPeak2 < steadyPeak * 1.5f + 0.02f, "sub-level-reopen",
               "电平回开峰值 " + f2s (reopenPeak2, 4));
    }

    // ========================================================================
    // 回归 4：独听时噪声静音、干路不再触发压缩
    // ========================================================================
    {
        SubadderAudioProcessor p;
        p.prepareToPlay (48000.0, 512);

        setP (p, "v1_enabled", 0.0f);
        setP (p, "v2_enabled", 0.0f);
        setP (p, "noiseMode", 1.0f);
        setP (p, "noiseLevel", -20.0f);
        setP (p, "solo1", 1.0f);
        setP (p, "compOn", 0.0f);

        long long si = 0;
        float pk = 0.0f;

        for (int blk = 0; blk < 60; ++blk)
        {
            juce::AudioBuffer<float> buf (2, 512);
            fillTone (buf, si, 60.0, 0.5f, 48000.0);
            p.processBlock (buf, midi);

            if (blk > 30)
                pk = std::max (pk, buf.getMagnitude (0, 512));
        }

        check (pk < 1.0e-4f, "solo-noise-muted",
               "独听 + 无 sub 时输出峰值 " + f2s (pk, 8));

        // 正常模式（不独听）噪声必须还在
        setP (p, "solo1", 0.0f);
        pk = 0.0f;

        for (int blk = 0; blk < 60; ++blk)
        {
            juce::AudioBuffer<float> buf (2, 512);
            buf.clear();
            p.processBlock (buf, midi);

            if (blk > 30)
                pk = std::max (pk, buf.getMagnitude (0, 512));
        }

        check (pk > 1.0e-4f, "noise-still-on", "取消独听后噪声峰值 " + f2s (pk, 6));
    }

    // ========================================================================
    // 回归 5：SUB2 Width 在没有编辑器时也能生效（只动 v2_band）
    // ========================================================================
    {
        SubadderAudioProcessor p;
        p.prepareToPlay (48000.0, 512);

        setP (p, "v2_enabled", 1.0f);
        setP (p, "v2_bandLo", 71.0f);
        setP (p, "v2_bandHi", 142.0f);
        setP (p, "v2_band", 1.0f);

        juce::AudioBuffer<float> buf (2, 512);
        buf.clear();
        p.processBlock (buf, midi);

        const float lo0 = p.getEffectiveBandLo();
        const float hi0 = p.getEffectiveBandHi();

        setP (p, "v2_band", 2.0f);      // 只有 Width 变化（模拟宿主自动化）
        buf.clear();
        p.processBlock (buf, midi);

        const float lo1 = p.getEffectiveBandLo();
        const float hi1 = p.getEffectiveBandHi();

        const float centre = std::sqrt (lo0 * hi0);
        const float wantLo = centre * 0.5f;
        const float wantHi = centre * 2.0f;

        check (std::abs (lo0 - 71.0f) < 0.5f && std::abs (hi0 - 142.0f) < 0.5f, "width-base",
               "初始带 " + f2s (lo0, 1) + "–" + f2s (hi0, 1) + " Hz");
        check (std::abs (lo1 - wantLo) < 1.0f && std::abs (hi1 - wantHi) < 1.0f, "width-automation",
               "只自动化 Width 后 " + f2s (lo1, 1) + "–" + f2s (hi1, 1) + " Hz（期望 "
               + f2s (wantLo, 1) + "–" + f2s (wantHi, 1) + "）");

        // 旧工程里 lo/hi 与 band 不一致时，以 lo/hi 为准（导入不改声音）
        SubadderAudioProcessor q;
        q.prepareToPlay (48000.0, 512);
        setP (q, "v2_bandLo", 40.0f);
        setP (q, "v2_bandHi", 300.0f);
        setP (q, "v2_band", 0.6f);      // 故意和边沿不一致
        buf.clear();
        q.processBlock (buf, midi);

        check (std::abs (q.getEffectiveBandLo() - 40.0f) < 0.5f && std::abs (q.getEffectiveBandHi() - 300.0f) < 0.5f,
               "width-legacy", "旧状态按 lo/hi 保留：" + f2s (q.getEffectiveBandLo(), 1) + "–"
               + f2s (q.getEffectiveBandHi(), 1) + " Hz");
    }

    // ========================================================================
    // 回归 6：预设必须校验根节点，坏文件不改当前状态
    // ========================================================================
    {
        SubadderAudioProcessor p;
        p.prepareToPlay (48000.0, 512);

        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
        auto bad = dir.getChildFile ("subadder_bad_preset.xml");
        auto good = dir.getChildFile ("subadder_good_preset.subadder");

        bad.replaceWithText ("<FOO bar=\"1\"/>\n");

        const bool badOk = p.loadPresetFromFile (bad);
        check (! badOk, "preset-reject", "无关 XML 被拒绝");

        setP (p, "v1_level", -8.0f);
        const bool saved = p.savePresetToFile (good);
        check (saved && good.existsAsFile(), "preset-save", "保存成功");

        setP (p, "v1_level", -30.0f);
        const bool loaded = p.loadPresetFromFile (good);

        if (auto* lv = p.apvts.getRawParameterValue ("v1_level"))
            check (loaded && std::abs (lv->load() - (-8.0f)) < 0.2f, "preset-load",
                   "读回电平 " + f2s (lv->load(), 2) + " dB（期望 -8）");
        else
            check (false, "preset-load", "v1_level 参数缺失");

        check (p.getCurrentProgram() >= 0, "preset-program-index", "宿主读到的 program 索引合法");

        bad.deleteFile();
        good.deleteFile();
    }

    // ========================================================================
    // 回归 7：数值气泡按实例分发（两个宿主、销毁其中一个、旋钮仍打到自己的宿主）
    // ========================================================================
    {
        struct TestHost : juce::Component, subui::ValueBubbleHost
        {
            void showValueBubbleText (const juce::String& t, juce::Component* s) override
            {
                ++shown;
                lastText = t;
                lastSource = s;
            }

            void hideValueBubble() override { ++hidden; }

            int shown = 0, hidden = 0;
            juce::String lastText;
            juce::Component* lastSource = nullptr;
        };

        auto hostA = std::make_unique<TestHost>();
        auto hostB = std::make_unique<TestHost>();

        auto* knobA = new subui::RotaryKnob ("LEVEL", juce::Colours::white, " dB", 1);
        hostA->addAndMakeVisible (knobA);

        knobA->getSlider().onDragStart();

        check (hostA->shown == 1 && hostB->shown == 0, "bubble-instance",
               "拖 A 的旋钮只打到 A（A=" + std::to_string (hostA->shown) + " B=" + std::to_string (hostB->shown) + "）");
        check (hostA->lastSource == knobA, "bubble-source", "气泡来源是旋钮本身");

        // 关掉 B，再拖 A：旧实现（全局钩子）这里会访问已销毁的 B
        hostB.reset();
        knobA->getSlider().onDragEnd();
        knobA->getSlider().onDragStart();

        check (hostA->shown == 2 && hostA->hidden == 1, "bubble-after-close",
               "另一个实例关掉后仍只作用于自己（shown=" + std::to_string (hostA->shown)
               + " hidden=" + std::to_string (hostA->hidden) + "）");
    }

    // ========================================================================
    // 回归 8：硬件贴图只由存活的编辑器共享，最后一个编辑器关掉即释放
    // （FL Studio 在 DLL 卸载阶段清理 GPU 资源会卡死；这里验证所有权，不替代真宿主卸载）
    // ========================================================================
    {
        using subui::hardware::SharedImages;
        const auto cache = [] { return SharedImages::getSharedObjectWithoutCreating(); };

        SubadderAudioProcessor first, second;   // 保持两个处理器活着，跨编辑器销毁
        const bool initiallyEmpty = ! cache();

        std::unique_ptr<juce::AudioProcessorEditor> editor1 (first.createEditorIfNeeded());
        std::unique_ptr<juce::AudioProcessorEditor> editor2 (second.createEditorIfNeeded());

        const auto allImagesValid = [&] {
            const auto shared = cache();
            if (! shared) return false;
            const auto& images = shared->get();
            return images.grip.isValid() && images.paddle.isValid()
                && images.up.isValid() && images.down.isValid() && images.rail.isValid()
                && images.instrument.isValid() && images.logo075.isValid()
                && images.logo100.isValid() && images.logo150.isValid();
        };

        const bool decoded = editor1 != nullptr && editor2 != nullptr && allImagesValid();
        editor1.reset();
        const bool survivesFirstClose = allImagesValid();
        editor2.reset();
        const bool releasedAfterLast = ! cache();

        check (initiallyEmpty && decoded && survivesFirstClose && releasedAfterLast, "hardware-image-lifetime",
               "九张图在编辑器打开时全部有效，关掉第一个仍有效，关掉最后一个即释放");
    }

    // 单声道
    proc.prepareToPlay (48000.0, 256);
    juce::AudioBuffer<float> mono (1, 256);
    mono.clear();
    proc.processBlock (mono, midi);
    std::printf ("mono ok\n");

    proc.releaseResources();

    if (g_fail == 0)
    {
        std::printf ("ALL OK\n");
        return 0;
    }

    std::printf ("SMOKE FAILED: %d check(s)\n", g_fail);
    return 1;
}
