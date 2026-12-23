cmake_minimum_required(VERSION 3.22)
project(LoidTune VERSION 0.2.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(LoidTune
    PRODUCT_NAME "Loid-Tune"
    COMPANY_NAME "Ziero"
    PLUGIN_MANUFACTURER_CODE Zier
    PLUGIN_CODE Loid
    FORMATS VST3
    VST3_CATEGORIES Fx "Pitch Shift")
target_sources(LoidTune PRIVATE Source/Plugin.cpp)
target_compile_definitions(LoidTune PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(LoidTune PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

enable_testing()
add_executable(engine_test tests/engine_test.cpp)
add_test(NAME engine COMMAND engine_test)
