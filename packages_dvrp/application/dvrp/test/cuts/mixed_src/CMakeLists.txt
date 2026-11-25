cmake_minimum_required(VERSION 3.20)
project(dvrp_mixed_src_experiment LANGUAGES CXX)
# Isolated experiment: no change to the production build or solver.
get_filename_component(APP "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
add_executable(mixed_src_stage_export stage_export.cpp
    "${APP}/src/read_data/src/read_data.cpp"
    "${APP}/src/dynamic/src/dynamic_controller.cpp"
    "${APP}/src/stage/src/stage_data.cpp")
target_compile_features(mixed_src_stage_export PRIVATE cxx_std_20)
target_include_directories(mixed_src_stage_export PRIVATE
    "${APP}/src/read_data/include" "${APP}/src/dynamic/include"
    "${APP}/src/stage/include" "${APP}/../../common/config")
if(MSVC)
    target_compile_options(mixed_src_stage_export PRIVATE /utf-8)
endif()
