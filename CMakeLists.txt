cmake_minimum_required(VERSION 3.22)

# iPhone / iPad build (needs a Mac with Xcode):
#   cmake -S . -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS
#   cmake --build build-ios --config Release -- -sdk iphoneos CODE_SIGNING_ALLOWED=NO
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(CHANCO_IOS TRUE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING "Minimum iOS version")
else()
    set(CHANCO_IOS FALSE)
    # macOS: universal binary (Apple Silicon + Intel). Must be set before project(); ignored elsewhere.
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS architectures")
endif()

project(Chanco VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    # Static runtime so the .exe runs without installing the VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---------------------------------------------------------------------------
# JUCE: use a local checkout if -DJUCE_DIR=... is given, otherwise download it.
# ---------------------------------------------------------------------------
set(JUCE_DIR "" CACHE PATH "Path to an existing JUCE checkout (optional)")

if(JUCE_DIR)
    add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.12
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# ---------------------------------------------------------------------------
# AI stem separation: demucs.cpp (MIT, vendored in ThirdParty/) + Eigen (MPL2)
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(eigen
    GIT_REPOSITORY https://gitlab.com/libeigen/eigen.git
    GIT_TAG        3.4.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  do-not-configure)   # headers only
FetchContent_MakeAvailable(eigen)

file(GLOB DEMUCS_SOURCES ThirdParty/demucs.cpp/src/*.cpp)
add_library(demucs STATIC ${DEMUCS_SOURCES})
target_include_directories(demucs SYSTEM PUBLIC ThirdParty/demucs.cpp/src ${eigen_SOURCE_DIR})
target_compile_definitions(demucs PUBLIC EIGEN_MPL2_ONLY PRIVATE NDEBUG)
target_compile_features(demucs PUBLIC cxx_std_17)
set_target_properties(demucs PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(demucs PRIVATE /O2 /bigobj /W0 /EHsc)
else()
    target_compile_options(demucs PRIVATE -O3 -w)
endif()

set(CHANCO_CORE_SOURCES
    Source/AI/StemSeparation.cpp
    Source/Session.cpp
    Source/Model/Project.cpp
    Source/Audio/SampleData.cpp
    Source/Audio/SampleEditing.cpp
    Source/Audio/Slicing.cpp
    Source/Audio/PitchAnalysis.cpp
    Source/Audio/EffectChain.cpp
    Source/Audio/Channel.cpp
    Source/Audio/AudioEngine.cpp
    Source/Audio/PluginManager.cpp)

set(CHANCO_UI_SOURCES
    Source/UI/Theme.cpp
    Source/UI/Touch.cpp
    Source/UI/AppFiles.cpp
    Source/UI/WindowPlacement.cpp
    Source/UI/PluginWindows.cpp
    Source/UI/TransportBar.cpp
    Source/UI/PatternList.cpp
    Source/UI/ChannelSettings.cpp
    Source/UI/PitchView.cpp
    Source/UI/SampleEditor.cpp
    Source/UI/Sampler.cpp
    Source/UI/StepGrid.cpp
    Source/UI/PianoRoll.cpp
    Source/UI/PatternEditor.cpp
    Source/UI/SongEditor.cpp
    Source/UI/MainComponent.cpp)

# VST3 hosting is switched off by JUCE on iOS; there the app hosts AUv3 plug-ins instead.
set(CHANCO_DEFINITIONS
    JUCE_WEB_BROWSER=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1)

if(CHANCO_IOS)
    list(APPEND CHANCO_DEFINITIONS JUCE_CONTENT_SHARING=1)   # the share sheet for exported files
endif()

# JACK support on Linux (libjack is loaded at run time; only the headers are needed to build)
if(UNIX AND NOT APPLE)
    find_path(JACK_INCLUDE_DIR jack/jack.h)
    if(JACK_INCLUDE_DIR)
        list(APPEND CHANCO_DEFINITIONS JUCE_JACK=1)
    endif()
endif()

set(CHANCO_JUCE_MODULES
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_audio_devices
    juce::juce_dsp
    juce::juce_gui_extra)

# The iPhone / iPad app keeps the ID it was first published with (as "myDAW"): a new ID would
# install a second app, without the projects saved so far, and SideStore would not update it.
if(CHANCO_IOS)
    set(CHANCO_BUNDLE_ID "com.mydaw.app")
else()
    set(CHANCO_BUNDLE_ID "com.chanco.app")
endif()

# A build number that grows with every CI build (CFBundleVersion), so SideStore sees new builds
# of the same version as updates. Defaults to the version.
set(CHANCO_BUILD_NUMBER "${PROJECT_VERSION}" CACHE STRING "Build number (CFBundleVersion on Apple platforms)")

juce_add_gui_app(Chanco
    PRODUCT_NAME "Chanco"
    COMPANY_NAME "Chanco"
    BUNDLE_ID "${CHANCO_BUNDLE_ID}"
    VERSION ${PROJECT_VERSION}
    BUILD_VERSION ${CHANCO_BUILD_NUMBER}
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/docs/icon.png"
    NEEDS_CURL TRUE                    # model download on Linux
    MICROPHONE_PERMISSION_ENABLED FALSE
    # iOS: landscape on iPhone (the editors need the width), any orientation on iPad;
    # projects, samples and exports live in the app's Documents folder, which the
    # Files app shows under "On My iPhone > Chanco".
    IPHONE_SCREEN_ORIENTATIONS UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    IPAD_SCREEN_ORIENTATIONS UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown
                             UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    TARGETED_DEVICE_FAMILY "1,2"
    FILE_SHARING_ENABLED TRUE
    DOCUMENT_BROWSER_ENABLED TRUE
    STATUS_BAR_HIDDEN TRUE
    REQUIRES_FULL_SCREEN TRUE
    PLIST_TO_MERGE "<plist><dict><key>LSSupportsOpeningDocumentsInPlace</key><true/></dict></plist>")

target_sources(Chanco PRIVATE ${CHANCO_CORE_SOURCES} ${CHANCO_UI_SOURCES} Source/Main.cpp)

target_include_directories(Chanco PRIVATE Source)

target_compile_definitions(Chanco PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Chanco,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Chanco,JUCE_VERSION>"
    ${CHANCO_DEFINITIONS})

target_link_libraries(Chanco
    PRIVATE
        demucs
        ${CHANCO_JUCE_MODULES}
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Integration tests (engine, sampler, plug-in hosting, file formats)
# ---------------------------------------------------------------------------
option(CHANCO_BUILD_TESTS "Build the Chanco integration tests" OFF)

if(CHANCO_BUILD_TESTS AND CHANCO_IOS)
    message(STATUS "The integration tests are a command-line app and are not built for iOS")
endif()

if(CHANCO_BUILD_TESTS AND NOT CHANCO_IOS)
    juce_add_console_app(ChancoTests PRODUCT_NAME "ChancoTests" NEEDS_CURL TRUE)
    target_sources(ChancoTests PRIVATE ${CHANCO_CORE_SOURCES} Tests/IntegrationTests.cpp)
    target_include_directories(ChancoTests PRIVATE Source)
    target_compile_definitions(ChancoTests PRIVATE ${CHANCO_DEFINITIONS})
    target_link_libraries(ChancoTests
        PRIVATE demucs ${CHANCO_JUCE_MODULES}
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()
