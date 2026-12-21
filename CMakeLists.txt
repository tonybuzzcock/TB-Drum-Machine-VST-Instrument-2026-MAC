# TB Drum Machine (instrument plugin) for current Macs: CLAP, VST3 and AU
# (AUv2), universal (Apple Silicon + Intel), macOS 11 and later.
#
# The plugin is written once as a CLAP (Source/Plugin) and clap-wrapper builds
# the VST3 and AU from the same code. Dependencies (CLAP SDK, VST3 SDK, Apple
# AudioUnitSDK) are downloaded from GitHub at configure time.
#
#   cmake -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release
#
# On Linux only the CLAP and the tests are built (for CI and development).

cmake_minimum_required(VERSION 3.21)

set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "Minimum macOS")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")

project(TBDrumMachine VERSION 1.0.0 LANGUAGES C CXX)
if (APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

# ---- clap-wrapper (and through it the CLAP, VST3 and AudioUnit SDKs) ----
set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES TRUE CACHE BOOL "Download the plugin SDKs")
set(CLAP_WRAPPER_BUILD_TESTS OFF CACHE BOOL "")
include(FetchContent)
FetchContent_Declare(clap-wrapper
    GIT_REPOSITORY https://github.com/free-audio/clap-wrapper.git
    GIT_TAG        v0.17.0
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(clap-wrapper)

find_package(Threads REQUIRED)

# ---- The engine (the stand-alone app's, plus following the DAW) ----
set(ENGINE_SOURCES
    Source/Engine/Engine.cpp
    Source/Engine/Wav.cpp
    Source/Engine/Export.cpp
    Source/Engine/Master.cpp)

add_library(tbdm-impl STATIC
    ${ENGINE_SOURCES}
    Source/Plugin/PluginCore.cpp
    Source/Plugin/DrumMachineClap.cpp)
target_include_directories(tbdm-impl PUBLIC Source/Plugin Source/Engine)
target_link_libraries(tbdm-impl PUBLIC clap Threads::Threads)

if (APPLE)
    target_sources(tbdm-impl PRIVATE Source/Plugin/MainView.mm Source/Plugin/EditorGlue.mm)
    set_source_files_properties(Source/Plugin/MainView.mm Source/Plugin/EditorGlue.mm PROPERTIES
        COMPILE_FLAGS "-fno-objc-arc -Wno-deprecated-declarations -Werror=unguarded-availability -Werror=unguarded-availability-new")
    target_link_libraries(tbdm-impl PUBLIC "-framework Cocoa")
endif()

if (APPLE)
    set(TBDM_FORMATS CLAP VST3 AUV2)
else()
    set(TBDM_FORMATS CLAP)
endif()

make_clapfirst_plugins(
    TARGET_NAME       TBDrumMachine
    IMPL_TARGET       tbdm-impl
    OUTPUT_NAME       "TB Drum Machine"
    ENTRY_SOURCE      Source/Plugin/ClapEntry.cpp
    BUNDLE_IDENTIFIER "com.tonybuzzcock.tb-drum-machine-instrument"
    BUNDLE_VERSION    ${PROJECT_VERSION}
    COPY_AFTER_BUILD  FALSE
    PLUGIN_FORMATS    ${TBDM_FORMATS}
    ASSET_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins

    AUV2_MANUFACTURER_NAME "TB"
    AUV2_MANUFACTURER_CODE "TBel"
    AUV2_SUBTYPE_CODE      "TBdV"
    AUV2_INSTRUMENT_TYPE   "aumu"
)

# ---- Tests ----
add_executable(engine_test Tests/engine_test.cpp ${ENGINE_SOURCES})
target_include_directories(engine_test PRIVATE Source/Engine)

add_executable(clap_host_test Tests/clap_host_test.cpp ${ENGINE_SOURCES})
target_link_libraries(clap_host_test PRIVATE clap ${CMAKE_DL_LIBS} Threads::Threads)
target_include_directories(clap_host_test PRIVATE Source/Plugin Source/Engine)

if (APPLE)
    add_executable(panel_test Tests/panel_test.mm ${ENGINE_SOURCES})
    target_link_libraries(panel_test PRIVATE clap "-framework Cocoa")
    target_include_directories(panel_test PRIVATE Source/Plugin Source/Engine Tests)
    set_source_files_properties(Tests/panel_test.mm PROPERTIES COMPILE_FLAGS "-fno-objc-arc -Wno-deprecated-declarations")
endif()
