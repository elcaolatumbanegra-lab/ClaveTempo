cmake_minimum_required(VERSION 3.22)
project(ClaveTempo VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(ClaveTempo
    COMPANY_NAME "MiEstudio"
    PLUGIN_MANUFACTURER_CODE Mies
    PLUGIN_CODE Clte
    FORMATS VST3 Standalone
    PRODUCT_NAME "Clave Tempo")

target_sources(ClaveTempo PRIVATE Source/Plugin.cpp)
target_compile_definitions(ClaveTempo PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_MP3AUDIOFORMAT=1)
target_link_libraries(ClaveTempo
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
