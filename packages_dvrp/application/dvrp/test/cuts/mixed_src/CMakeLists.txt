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

option(MIXED_SRC_BUILD_SNAPSHOT "Build test-only production-CG snapshot exporter (CPLEX)" OFF)
if(MIXED_SRC_BUILD_SNAPSHOT)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(DVRP_BUILD_SOLVER ON CACHE BOOL "" FORCE)
    add_subdirectory("${APP}" "dvrp-app" EXCLUDE_FROM_ALL)
    add_executable(mixed_src_snapshot snapshot_export.cpp)
    # Reuse the production target's interface/libraries without copying algorithms.
    get_target_property(_inc dvrp_solve INCLUDE_DIRECTORIES)
    get_target_property(_libs dvrp_solve LINK_LIBRARIES)
    get_target_property(_defs dvrp_solve COMPILE_DEFINITIONS)
    target_include_directories(mixed_src_snapshot PRIVATE ${_inc})
    target_link_libraries(mixed_src_snapshot PRIVATE ${_libs})
    target_compile_definitions(mixed_src_snapshot PRIVATE ${_defs})
    target_compile_features(mixed_src_snapshot PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(mixed_src_snapshot PRIVATE /utf-8)
    endif()
    if(WIN32)
        add_custom_command(TARGET mixed_src_snapshot POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DVRP_CPLEX_RUNTIME}"
                "$<TARGET_FILE_DIR:mixed_src_snapshot>" VERBATIM)
    endif()
endif()
