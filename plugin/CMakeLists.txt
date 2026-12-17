juce_add_plugin(DoubleGenerator
    PRODUCT_NAME "Double Generator"
    COMPANY_NAME "KirSu"
    PLUGIN_MANUFACTURER_CODE Kirs
    PLUGIN_CODE Dbl1
    FORMATS VST3 Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
)

target_sources(DoubleGenerator PRIVATE
    AnalysisHistory.cpp
    AnalysisView.cpp
    Parameters.cpp
    PluginEditor.cpp
    PluginProcessor.cpp
    PresetManager.cpp
    Settings.cpp
    Strings.cpp
    TracksControls.cpp
)

# the string table is UTF-8
if(MSVC)
    target_compile_options(DoubleGenerator PRIVATE /utf-8)
endif()

target_compile_definitions(DoubleGenerator PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(DoubleGenerator
    PRIVATE
        double_core
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
