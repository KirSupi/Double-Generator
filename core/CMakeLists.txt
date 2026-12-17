add_library(double_core STATIC
    src/Random.cpp
    src/RingBuffer.cpp
    src/Fft.cpp
    src/FrameAnalyzer.cpp
    src/Segmenter.cpp
    src/Curve.cpp
    src/Planner.cpp
    src/GrainEngine.cpp
    src/DoubleEngine.cpp
)

target_include_directories(double_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(double_core PUBLIC cxx_std_20)
set_target_properties(double_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(double_core PRIVATE /W4 /permissive-)
endif()
