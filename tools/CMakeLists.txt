juce_add_console_app(double_render PRODUCT_NAME "double_render")

target_sources(double_render PRIVATE double_render.cpp)

target_compile_definitions(double_render PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
)

target_link_libraries(double_render
    PRIVATE
        double_core
        juce::juce_audio_formats
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
