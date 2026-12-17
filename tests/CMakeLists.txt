add_executable(double_tests
    RandomTests.cpp
    RingBufferTests.cpp
    FftTests.cpp
    FrameAnalyzerTests.cpp
    MeasureTests.cpp
    SegmenterTests.cpp
    CurveTests.cpp
    PlannerTests.cpp
    GrainEngineTests.cpp
    DoubleEngineTests.cpp
    TelemetryTests.cpp
)

target_link_libraries(double_tests PRIVATE double_core Catch2::Catch2WithMain)

if(MSVC)
    target_compile_options(double_tests PRIVATE /W4 /permissive-)
endif()

include(Catch)
catch_discover_tests(double_tests)

# Links the plugin's shared-code library the same way JUCE's format wrappers do: module headers come from the
# shared-code include directories, the compiled JUCE modules from the library itself.
add_executable(plugin_tests PluginTests.cpp AnalysisTests.cpp StringsTests.cpp PresetTests.cpp)
# the test sources contain UTF-8 literals
if(MSVC)
    target_compile_options(plugin_tests PRIVATE /utf-8)
endif()
target_include_directories(plugin_tests PRIVATE
    $<TARGET_PROPERTY:DoubleGenerator,INCLUDE_DIRECTORIES>
    ${PROJECT_SOURCE_DIR}/plugin)
target_link_libraries(plugin_tests PRIVATE DoubleGenerator double_core Catch2::Catch2WithMain)
catch_discover_tests(plugin_tests)

add_test(NAME cli_smoke_render COMMAND "${CMAKE_COMMAND}"
    "-DRENDER=$<TARGET_FILE:double_render>"
    "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-smoke/$<CONFIG>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/CliSmoke.cmake")

add_test(NAME cli_bad_args COMMAND double_render)
set_tests_properties(cli_bad_args PROPERTIES WILL_FAIL TRUE)
