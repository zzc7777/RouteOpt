cmake_minimum_required(VERSION 3.20)
project(dvrp_rank1_replay LANGUAGES CXX)

# Solver-independent. The original RouteOpt control is a separate project in original/.
get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../.." ABSOLUTE)
set(SOURCE_ROOT "${repo}" CACHE PATH "Repository or frozen tree containing packages_dvrp/")
set(dvrp "${SOURCE_ROOT}/packages_dvrp")
add_executable(dvrp_rank1_replay replay.cpp "${dvrp}/rank1_cuts/src/lm_src_controller.cpp")
target_compile_features(dvrp_rank1_replay PRIVATE cxx_std_20)
target_include_directories(dvrp_rank1_replay PRIVATE
    "${dvrp}/common/cuts/include" "${dvrp}/rank1_cuts/include")
if(MSVC)
    target_compile_options(dvrp_rank1_replay PRIVATE /utf-8)
endif()
