cmake_minimum_required(VERSION 3.22)

project(Subadder VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 本机已有的 JUCE 8.0.12（不走网络）
set(SUBBADER_JUCE_DIR "D:/_Vst_Self_Discover/JUCE" CACHE PATH "Path to JUCE")
if(NOT EXISTS "${SUBBADER_JUCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "JUCE not found at ${SUBBADER_JUCE_DIR}")
endif()
add_subdirectory("${SUBBADER_JUCE_DIR}" JUCE)

juce_add_binary_data(SubadderHardware
    HEADER_NAME SubadderHardwareData.h
    NAMESPACE SubadderHardwareData
    SOURCES
        Assets/Hardware/knob-grip.png
        Assets/Hardware/knob-paddle.png
        Assets/Hardware/octave-rail.png
        Assets/Hardware/toggle-up.png
        Assets/Hardware/toggle-down.png
        Assets/Hardware/subadder-logo-s075.png
        Assets/Hardware/subadder-logo-s100.png
        Assets/Hardware/subadder-logo-s150.png
        Assets/Hardware/instrument.jpg
)

juce_add_plugin(Subadder
    PRODUCT_NAME            "Subadder"
    COMPANY_NAME            "CopyMachine"
    BUNDLE_ID               "com.copymachine.subadder"
    PLUGIN_MANUFACTURER_CODE CpMh
    PLUGIN_CODE             SbAd
    FORMATS                 VST3 Standalone
    IS_SYNTH                FALSE
    NEEDS_MIDI_INPUT        FALSE
    NEEDS_MIDI_OUTPUT       FALSE
    IS_MIDI_EFFECT          FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_CATEGORY         "Fx"
    VERSION                 ${PROJECT_VERSION}
)

juce_generate_juce_header(Subadder)

target_sources(Subadder PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
)

target_compile_definitions(Subadder PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
)

target_link_libraries(Subadder PRIVATE
    SubadderHardware
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags
)

# 源码是 UTF-8 无 BOM，且注释含中文；MSVC 默认按代码页 936 读会报 C4819 并错解语法。
if(MSVC)
    target_compile_options(Subadder PRIVATE /utf-8)
endif()

# 离线验收测试台：纯 C++，不依赖 JUCE，直接链接 Source/Dsp 的引擎
add_executable(SubadderTests Tests/OfflineTests.cpp)
target_include_directories(SubadderTests PRIVATE Source)
set_target_properties(SubadderTests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if(MSVC)
    target_compile_options(SubadderTests PRIVATE /utf-8)
endif()

# processor 冒烟测试：不进宿主，直接跑音频处理
juce_add_console_app(SubadderSmoke PRODUCT_NAME "SubadderSmoke")
juce_generate_juce_header(SubadderSmoke)
target_sources(SubadderSmoke PRIVATE
    Tests/ProcessorSmoke.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
)
target_compile_definitions(SubadderSmoke PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_REPORT_APP_USAGE=0
    JUCE_MODAL_LOOPS_PERMITTED=1
)
target_link_libraries(SubadderSmoke PRIVATE
    SubadderHardware
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
)
if(MSVC)
    target_compile_options(SubadderSmoke PRIVATE /utf-8)
endif()

# 独立 UI 预览器（免编 VST3 / 免开宿主，自带可开关测试信号，用于直观调界面）
juce_add_gui_app(SubadderUIPreview
    PRODUCT_NAME "SubadderUIPreview"
    COMPANY_NAME "CopyMachine"
    VERSION      ${PROJECT_VERSION}
)
juce_generate_juce_header(SubadderUIPreview)
target_sources(SubadderUIPreview PRIVATE
    tools/UiPreviewMain.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
)
target_compile_definitions(SubadderUIPreview PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
)
target_link_libraries(SubadderUIPreview PRIVATE
    SubadderHardware
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags
)
if(MSVC)
    target_compile_options(SubadderUIPreview PRIVATE /utf-8)
endif()
