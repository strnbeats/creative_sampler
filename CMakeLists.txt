cmake_minimum_required(VERSION 3.22)

project(CreativeSampler VERSION 0.1.0 LANGUAGES C CXX)

option(CREATIVE_SAMPLER_USE_UI_V2 "Load the interactive React UI-v2 in the plugin editor" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_program(NPM_EXECUTABLE npm REQUIRED)
if(WIN32)
    # Node for Windows exposes npm as a .cmd shim. Use its command interpreter
    # explicitly; CMake only made .bat/.cmd execute_process handling reliable in 4.0.
    set(NPM_COMMAND cmd /c npm)
else()
    set(NPM_COMMAND "${NPM_EXECUTABLE}")
endif()

execute_process(COMMAND ${NPM_COMMAND} run build
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/web-ui"
    RESULT_VARIABLE WEB_UI_BUILD_RESULT
    OUTPUT_VARIABLE WEB_UI_BUILD_OUTPUT
    ERROR_VARIABLE WEB_UI_BUILD_ERROR)
if (NOT WEB_UI_BUILD_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Creative Sampler Web UI production build failed (result: ${WEB_UI_BUILD_RESULT})\n"
        "stdout:\n${WEB_UI_BUILD_OUTPUT}\n"
        "stderr:\n${WEB_UI_BUILD_ERROR}")
endif()
execute_process(COMMAND ${NPM_COMMAND} run build:v2
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/web-ui"
    RESULT_VARIABLE WEB_UI_V2_BUILD_RESULT
    OUTPUT_VARIABLE WEB_UI_V2_BUILD_OUTPUT
    ERROR_VARIABLE WEB_UI_V2_BUILD_ERROR)
if (NOT WEB_UI_V2_BUILD_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Creative Sampler UI-v2 production build failed (result: ${WEB_UI_V2_BUILD_RESULT})\n"
        "stdout:\n${WEB_UI_V2_BUILD_OUTPUT}\n"
        "stderr:\n${WEB_UI_V2_BUILD_ERROR}")
endif()

# JUCE can be supplied either as an installed CMake package or as a source tree.
if (DEFINED JUCE_SOURCE_DIR AND EXISTS "${JUCE_SOURCE_DIR}/CMakeLists.txt")
    add_subdirectory("${JUCE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
else()
    find_package(JUCE CONFIG REQUIRED)
endif()

juce_add_plugin(CreativeSampler
    COMPANY_NAME "Creative Sampler"
    BUNDLE_ID "audio.creativesampler.plugin"
    PLUGIN_MANUFACTURER_CODE CrSm
    PLUGIN_CODE CrS1
    PRODUCT_NAME "Creative Sampler"
    DESCRIPTION "Turn samples into instruments"
    VERSION ${PROJECT_VERSION}
    FORMATS VST3 Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    NEEDS_WEBVIEW2 TRUE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
)

juce_add_binary_data(CreativeSamplerWebUI SOURCES web-ui/dist/index.html)
juce_add_binary_data(CreativeSamplerWebUIV2
    NAMESPACE BinaryDataV2
    HEADER_NAME BinaryDataV2.h
    SOURCES web-ui/dist-v2/index.html)

juce_generate_juce_header(CreativeSampler)

target_sources(CreativeSampler PRIVATE
    src/analysis/AnalysisCoordinator.cpp
    src/analysis/AnalysisTypes.cpp
    src/analysis/BPMAnalyzer.cpp
    src/analysis/KeyAnalyzer.cpp
    src/analysis/TransientAnalyzer.cpp
    src/auto_slicing/AutoSlicePlanner.cpp
    src/auto_slicing/ConservativePrototype.cpp
    src/auto_slicing/NativeConservative.cpp
    src/auto_slicing/AutoSliceSession.cpp
    src/auto_slicing/SliceQualityDiagnostics.cpp
    src/auto_slicing/BeatGridEstimator.cpp
    src/dsp/BandlimitedResampler.cpp
    src/dsp/ADSREnvelope.cpp
    src/dsp/BasicFxProcessor.cpp
    src/dsp/FxEngineSchema.cpp
    src/dsp/FxFactoryPresets.cpp
    src/dsp/FxModules.cpp
    src/dsp/FxChainRuntime.cpp
    src/dsp/FxVoicePool.cpp
    src/dsp/StatefulFxModules.cpp
    src/sample/SampleStorage.cpp
    src/slice/SliceEngine.cpp
    src/import/AudioImportService.cpp
    src/playback/SamplePlaybackEngine.cpp
    src/playback/SlicePlaybackSnapshot.cpp
    src/playback/SliceVoice.cpp
    src/playback/SlicePlaybackEngine.cpp
    src/waveform/WaveformData.cpp
    src/plugin/PluginProcessor.cpp
    src/plugin/PluginEditor.cpp
    src/ui/SliceParametersPanel.cpp
    src/ui/WaveformEditorComponent.cpp
)

target_include_directories(CreativeSampler PRIVATE src)
target_compile_definitions(CreativeSampler PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)
if (WIN32)
    # NEEDS_WEBVIEW2 finds and links the SDK; this definition enables JUCE's
    # WebView2 API (including the resource provider) and static loader path.
    target_compile_definitions(CreativeSampler PUBLIC
        JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    )
endif()
if (CREATIVE_SAMPLER_USE_UI_V2)
    target_compile_definitions(CreativeSampler PRIVATE CREATIVE_SAMPLER_USE_UI_V2=1)
else()
    target_compile_definitions(CreativeSampler PRIVATE CREATIVE_SAMPLER_USE_UI_V2=0)
endif()

target_link_libraries(CreativeSampler PRIVATE
    CreativeSamplerWebUI
    CreativeSamplerWebUIV2
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_gui_basics
    juce::juce_gui_extra
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags
)

include(CTest)
if (BUILD_TESTING)
    juce_add_console_app(CreativeSamplerTests PRODUCT_NAME "Creative Sampler Tests")
    juce_generate_juce_header(CreativeSamplerTests)
    target_sources(CreativeSamplerTests PRIVATE
        src/ui/SliceParametersPanel.cpp
        tests/SliceParametersPanelTests.cpp
        tests/TestMain.cpp
        tests/AnalysisInfrastructureTests.cpp
        tests/AutoSlicePlannerTests.cpp
        tests/BeatGridEstimatorTests.cpp
        tests/HybridSlicePlannerTests.cpp
        tests/BPMAnalyzerTests.cpp
        tests/KeyAnalyzerTests.cpp
        tests/TransientAnalyzerTests.cpp
        tests/SliceEngineTests.cpp
        tests/WorkspaceSliceStateTests.cpp
        tests/UiV2SliceParameterCommandTests.cpp
        tests/UiV2SliceEditCommandTests.cpp
        tests/UiV2TransportCommandTests.cpp
        tests/SlicePlaybackEngineTests.cpp
        tests/ADSREnvelopeTests.cpp
        tests/SampleEngineTests.cpp
        tests/BasicFxProcessorTests.cpp
        tests/FxEngineSchemaTests.cpp
        tests/FxFactoryPresetTests.cpp
        tests/FxModuleTests.cpp
        tests/FxChainRuntimeTests.cpp
        tests/FxVoicePoolTests.cpp
        src/analysis/AnalysisCoordinator.cpp
        src/analysis/AnalysisTypes.cpp
        src/analysis/BPMAnalyzer.cpp
        src/analysis/KeyAnalyzer.cpp
        src/analysis/TransientAnalyzer.cpp
        src/auto_slicing/AutoSlicePlanner.cpp
        src/auto_slicing/SliceQualityDiagnostics.cpp
        src/auto_slicing/BeatGridEstimator.cpp
        src/dsp/BandlimitedResampler.cpp
        src/dsp/ADSREnvelope.cpp
        src/dsp/BasicFxProcessor.cpp
        src/dsp/FxEngineSchema.cpp
        src/dsp/FxFactoryPresets.cpp
        src/dsp/FxModules.cpp
        src/dsp/FxChainRuntime.cpp
        src/dsp/FxVoicePool.cpp
        src/dsp/StatefulFxModules.cpp
        src/sample/SampleStorage.cpp
        src/slice/SliceEngine.cpp
        src/import/AudioImportService.cpp
        src/playback/SamplePlaybackEngine.cpp
        src/playback/SlicePlaybackSnapshot.cpp
        src/playback/SliceVoice.cpp
        src/playback/SlicePlaybackEngine.cpp
        src/waveform/WaveformData.cpp
    )
    target_include_directories(CreativeSamplerTests PRIVATE src)
    target_compile_definitions(CreativeSamplerTests PRIVATE JUCE_UNIT_TESTS=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(CreativeSamplerTests PRIVATE
        juce::juce_gui_basics
        juce::juce_audio_formats
        juce::juce_audio_basics
        juce::juce_dsp
        juce::juce_data_structures
        juce::juce_core
        juce::juce_events
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
    )
    add_test(NAME CreativeSamplerTests COMMAND CreativeSamplerTests)
    add_test(NAME AutoSlicePlannerTests COMMAND CreativeSamplerTests --auto-slicing-test)
    add_test(NAME BeatGridEstimatorTests COMMAND CreativeSamplerTests --beat-grid-test)
    add_test(NAME HybridSlicePlannerTests COMMAND CreativeSamplerTests --hybrid-slicing-test)
    add_test(NAME FxEngineSchemaTests COMMAND CreativeSamplerTests --fx-engine-schema-test)
    add_test(NAME FxFactoryPresetTests COMMAND CreativeSamplerTests --fx-factory-preset-test)
    add_test(NAME FxModuleTests COMMAND CreativeSamplerTests --fx-module-test)
    add_test(NAME FxChainRuntimeTests COMMAND CreativeSamplerTests --fx-chain-runtime-test)
    add_test(NAME FxVoicePoolTests COMMAND CreativeSamplerTests --fx-voice-pool-test)
    add_test(NAME SlicePlaybackEngineTests COMMAND CreativeSamplerTests --slice-playback-test)

    add_executable(Fx7PluginStateTests tests/Fx7PluginStateTests.cpp tests/Fx7PluginStateMain.cpp)
    target_include_directories(Fx7PluginStateTests PRIVATE src)
    target_compile_definitions(Fx7PluginStateTests PRIVATE JUCE_UNIT_TESTS=1)
    target_link_libraries(Fx7PluginStateTests PRIVATE
        CreativeSampler
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_gui_extra
        juce::juce_core
        juce::juce_events
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
    )
    if (WIN32)
        # The plug-in's WebView2 dependency is private to CreativeSampler.
        # This test executable also compiles JUCE's WebView-enabled modules,
        # so it must link the SDK interface target directly.
        target_link_libraries(Fx7PluginStateTests PRIVATE juce::juce_webview2)
    endif()
    add_test(NAME Fx7PluginEnvelopeStateTests COMMAND Fx7PluginStateTests)
endif()

juce_add_console_app(AutoSlicingValidationRunner PRODUCT_NAME "Auto Slicing Validation Runner")
juce_generate_juce_header(AutoSlicingValidationRunner)
target_sources(AutoSlicingValidationRunner PRIVATE
    tools/auto_slicing_validation/main.cpp
    src/analysis/AnalysisTypes.cpp
    src/analysis/BPMAnalyzer.cpp
    src/analysis/TransientAnalyzer.cpp
    src/auto_slicing/AutoSlicePlanner.cpp
    src/auto_slicing/SliceQualityDiagnostics.cpp
    src/auto_slicing/ConservativePrototype.cpp
    src/auto_slicing/NativeConservative.cpp
    src/auto_slicing/BeatGridEstimator.cpp
    src/import/AudioImportService.cpp
    src/sample/SampleStorage.cpp
    src/waveform/WaveformData.cpp
)
target_include_directories(AutoSlicingValidationRunner PRIVATE src)
target_compile_definitions(AutoSlicingValidationRunner PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(AutoSlicingValidationRunner PRIVATE
    juce::juce_audio_formats
    juce::juce_audio_basics
    juce::juce_dsp
    juce::juce_events
    juce::juce_core
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags
)
if (BUILD_TESTING)
    add_test(NAME AutoSlicingValidationRunnerHelp COMMAND AutoSlicingValidationRunner --help)
endif()

# Offline replay for the reference C.20 candidate pool.
add_executable(ConservativePrototypeReplay
    tools/auto_slicing_validation/c20_replay.cpp
    src/auto_slicing/ConservativePrototype.cpp
    src/auto_slicing/AutoSlicePlanner.cpp
    src/auto_slicing/BeatGridEstimator.cpp
    src/analysis/AnalysisTypes.cpp
)
target_include_directories(ConservativePrototypeReplay PRIVATE src)
target_compile_definitions(ConservativePrototypeReplay PRIVATE JUCE_USE_CURL=0)
target_link_libraries(ConservativePrototypeReplay PRIVATE juce::juce_audio_basics)
if (BUILD_TESTING)
    add_test(NAME ConservativePrototypeTests COMMAND ConservativePrototypeReplay --self-test)
else()
    set_target_properties(ConservativePrototypeReplay PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()

if (BUILD_TESTING)
    add_executable(SliceQualityDiagnosticsTests
        tests/SliceQualityDiagnosticsTests.cpp
        src/auto_slicing/SliceQualityDiagnostics.cpp
        src/auto_slicing/AutoSlicePlanner.cpp
        src/auto_slicing/BeatGridEstimator.cpp
        src/analysis/AnalysisTypes.cpp
    )
    target_include_directories(SliceQualityDiagnosticsTests PRIVATE src)
    target_compile_definitions(SliceQualityDiagnosticsTests PRIVATE JUCE_USE_CURL=0)
    target_link_libraries(SliceQualityDiagnosticsTests PRIVATE juce::juce_audio_basics)
    add_test(NAME SliceQualityDiagnosticsTests COMMAND SliceQualityDiagnosticsTests)

    add_executable(NativeConservativeIntegrationTests
        tests/C21IntegrationTests.cpp
        src/analysis/AnalysisTypes.cpp
        src/auto_slicing/AutoSlicePlanner.cpp
        src/auto_slicing/BeatGridEstimator.cpp
        src/auto_slicing/ConservativePrototype.cpp
        src/auto_slicing/NativeConservative.cpp
        src/auto_slicing/AutoSliceSession.cpp
        src/dsp/ADSREnvelope.cpp
        src/dsp/BandlimitedResampler.cpp
        src/dsp/BasicFxProcessor.cpp
        src/dsp/FxEngineSchema.cpp
        src/dsp/FxModules.cpp
        src/dsp/FxVoicePool.cpp
        src/dsp/StatefulFxModules.cpp
        src/playback/SlicePlaybackEngine.cpp
        src/playback/SlicePlaybackSnapshot.cpp
        src/playback/SliceVoice.cpp
        src/sample/SampleStorage.cpp
        src/slice/SliceEngine.cpp
    )
    target_include_directories(NativeConservativeIntegrationTests PRIVATE src)
    target_compile_definitions(NativeConservativeIntegrationTests PRIVATE JUCE_USE_CURL=0)
    target_link_libraries(NativeConservativeIntegrationTests PRIVATE
        juce::juce_audio_basics
        juce::juce_data_structures
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
    )
    add_test(NAME NativeConservativeIntegrationTests COMMAND NativeConservativeIntegrationTests)
endif()
