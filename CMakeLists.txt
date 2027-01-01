cmake_minimum_required(VERSION 3.16)

# Minimum macOS the build runs on. Must be set before project(): otherwise CMake
# stamps the build machine's own OS version as the minimum, which blocks anyone
# on an earlier release ("can't use this version of the application with this
# version of macOS"). Override with -DCMAKE_OSX_DEPLOYMENT_TARGET=...
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS version" FORCE)
endif()

# C / Objective-C(++) are needed by JUCE on macOS (.c and .mm sources).
project(voice_control VERSION 0.1.1 LANGUAGES C CXX OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Portable, JUCE-free audio engine. Reusable from CLI, JUCE, or a backend.
add_library(vc_core STATIC
    core/Biquad.cpp
    core/Compressor.cpp
    core/DeEsser.cpp
    core/Ducker.cpp
    core/Eq.cpp
    core/EqSection.cpp
    core/Limiter.cpp
    core/LiveLimiter.cpp
    core/LiveVoiceChain.cpp
    core/LoudnessNormalizer.cpp
    core/PitchDetector.cpp
    core/SpectrumAnalyzer.cpp
    core/VoiceChain.cpp
    core/WavIo.cpp
)
target_include_directories(vc_core PUBLIC core)

# Video layer: thin wrapper over the ffmpeg CLI.
add_library(vc_video STATIC
    video/FFmpeg.cpp
)
target_include_directories(vc_video PUBLIC video)

# ---- Native DeepFilterNet inference (Rust crate, built via cargo-c) ----
# The deep_filter crate's `capi` feature emits a C static lib (libdeepfilter.a)
# plus a generated header. We build it once with `cargo cbuild` and link it into
# the real-time denoiser (vc_denoise). Requires a Rust toolchain + cargo-c.

find_program(CARGO_EXECUTABLE cargo REQUIRED
    HINTS /opt/homebrew/bin /usr/local/bin $ENV{HOME}/.cargo/bin)

# `cargo cbuild` (from cargo-c) is a subcommand binary cargo finds via PATH.
# Xcode runs build phases with a stripped PATH that omits Homebrew/cargo dirs,
# so bake the cargo bin dir onto PATH for the build rule below.
get_filename_component(CARGO_BIN_DIR "${CARGO_EXECUTABLE}" DIRECTORY)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    set(DF_RUST_TARGET "aarch64-apple-darwin")
else()
    set(DF_RUST_TARGET "x86_64-apple-darwin")
endif()

set(DF_DIR "${CMAKE_SOURCE_DIR}/third_party/DeepFilterNet")
set(DF_MANIFEST "${DF_DIR}/libDF/Cargo.toml")
set(DF_OUT "${CMAKE_BINARY_DIR}/rust-target/${DF_RUST_TARGET}/release")
set(DF_STATIC "${DF_OUT}/libdeepfilter.a")
set(DF_INCLUDE "${DF_OUT}/include/deep_filter")

add_custom_command(
    OUTPUT ${DF_STATIC}
    COMMAND ${CMAKE_COMMAND} -E env "PATH=$ENV{PATH}:${CARGO_BIN_DIR}" "MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}" "CARGO_TARGET_DIR=${CMAKE_BINARY_DIR}/rust-target"
            ${CARGO_EXECUTABLE} cbuild --locked --release --no-default-features
            --features capi --manifest-path ${DF_MANIFEST}
    DEPENDS ${DF_MANIFEST} ${DF_DIR}/Cargo.lock ${DF_DIR}/libDF/src/capi.rs
    WORKING_DIRECTORY ${DF_DIR}
    COMMENT "Building native DeepFilterNet (libdeepfilter.a)"
    VERBATIM)
add_custom_target(deepfilter_build DEPENDS ${DF_STATIC})

# Real-time denoiser: thin C++ wrapper + progressive streaming worker.
add_library(vc_denoise STATIC
    core/Denoiser.cpp
    core/DenoiseStreamer.cpp
)
add_dependencies(vc_denoise deepfilter_build)
target_include_directories(vc_denoise PUBLIC core PRIVATE ${DF_INCLUDE})
target_link_libraries(vc_denoise PUBLIC vc_core PRIVATE ${DF_STATIC} "-liconv")

# CLI driver — headless front-end over the same engine (handy for batch/tests).
add_executable(voice-control app/main.cpp)
target_link_libraries(voice-control PRIVATE vc_core vc_video)

add_executable(vc-dsp-tests tests/DspBehaviorTests.cpp)
target_link_libraries(vc-dsp-tests PRIVATE vc_core)
enable_testing()
add_test(NAME dsp COMMAND vc-dsp-tests)

# Dev-only: measure the native denoiser's net delay (sets DenoiseStreamer::delayHops_).
add_executable(denoise-calib tests/DenoiseCalib.cpp)
target_link_libraries(denoise-calib PRIVATE vc_denoise)

# JUCE desktop app (drag/drop, A/B preview, export).
option(VC_BUILD_APP "Build the JUCE desktop app" ON)
if(VC_BUILD_APP)
    add_subdirectory(third_party/JUCE)

    juce_add_gui_app(voice-control-app
        VERSION ${PROJECT_VERSION}
        PRODUCT_NAME "Voice Control"
        COMPANY_NAME "VoiceControl")

    # Sign with the Apple Development identity so the code signature is stable
    # across rebuilds — macOS then remembers mic/accessibility grants instead of
    # re-prompting. Baked in here so it survives Xcode-project regeneration.
    set_target_properties(voice-control-app PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "2SBVUZX3N7")

    target_sources(voice-control-app PRIVATE
        desktop-juce/Main.cpp
        desktop-juce/MainComponent.cpp
        desktop-juce/ExportComponent.cpp
        desktop-juce/FileDropComponent.cpp
        desktop-juce/MusicTimeline.cpp
        desktop-juce/NeuralNetworkPanel.cpp
        desktop-juce/PreviewPlayer.cpp
        desktop-juce/ProcessingEngine.cpp
        desktop-juce/SettingsComponent.cpp
        desktop-juce/SpectrumView.cpp
        desktop-juce/VoiceKnobs.cpp)

    target_compile_definitions(voice-control-app PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_APPLICATION_NAME_STRING="Voice Control"
        JUCE_APPLICATION_VERSION_STRING="${PROJECT_VERSION}")

    target_link_libraries(voice-control-app PRIVATE
        vc_core
        vc_video
        vc_denoise
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

    set(MEDIA_DIR "${CMAKE_SOURCE_DIR}/build/media")
    set(DEEPFILTER_MODEL "${DF_DIR}/models/DeepFilterNet3_onnx.tar.gz")
    set_property(TARGET voice-control-app APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/scripts/bundle_ffmpeg_macos.sh" "${DEEPFILTER_MODEL}")
    if(EXISTS "${MEDIA_DIR}/ffmpeg")
        set_property(TARGET voice-control-app APPEND PROPERTY LINK_DEPENDS "${MEDIA_DIR}/ffmpeg")
    endif()
    add_custom_command(TARGET voice-control-app POST_BUILD
        COMMAND /bin/bash "${CMAKE_SOURCE_DIR}/scripts/bundle_ffmpeg_macos.sh"
            "${MEDIA_DIR}" "$<TARGET_FILE_DIR:voice-control-app>/../Resources"
        VERBATIM)
endif()

add_executable(vc-export-tests tests/ExportTests.cpp)
target_link_libraries(vc-export-tests PRIVATE vc_video)
add_test(NAME export-safety COMMAND vc-export-tests)
if(VC_BUILD_APP)
    set(BUNDLED_FFMPEG "$<TARGET_FILE_DIR:voice-control-app>/../Resources/ffmpeg")
    # A one-second synthetic VP8/Opus clip exercises both stream copy and transcoding.
    add_test(NAME media-roundtrip COMMAND vc-export-tests "${BUNDLED_FFMPEG}"
        "${CMAKE_SOURCE_DIR}/tests/fixture.webm")
endif()

if(VC_BUILD_APP)
    add_executable(vc-denoise-smoke tests/DenoiseSmoke.cpp)
    target_link_libraries(vc-denoise-smoke PRIVATE vc_denoise)
    add_test(NAME bundled-denoise COMMAND vc-denoise-smoke
        "$<TARGET_FILE_DIR:voice-control-app>/../Resources/models/DeepFilterNet3_onnx.tar.gz")
    set_tests_properties(bundled-denoise PROPERTIES TIMEOUT 30)
endif()
