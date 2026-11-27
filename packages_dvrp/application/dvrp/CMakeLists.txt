cmake_minimum_required(VERSION 3.15)
project(dvrp VERSION 1.0 LANGUAGES CXX)

# Registered below only for targets that compile the RCC adaptation, not the default reader.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif ()

include(CTest)
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/src/stage/include")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/../../common/cuts/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../rounded_cap_cuts/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../rank1_cuts/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cuts/include")

option(DVRP_BUILD_REFERENCE_SOLVER "Build the small complete-route CPLEX LP/MIP test tool" OFF)
option(DVRP_BUILD_RMP_TESTS "Build the multi-start RMP tests (CPLEX)" OFF)
option(DVRP_BUILD_PRICING_TESTS "Build plain/bucket pricing tests (solver optional)" OFF)
option(DVRP_BUILD_ROOT_CG_TESTS "Build production root column-generation tests (CPLEX)" OFF)
option(DVRP_BUILD_BRANCHING_TESTS "Build branching/pricing semantic tests (no solver)" OFF)
option(DVRP_BUILD_BRANCHING_CG_TESTS "Build constrained node CG tests (CPLEX)" OFF)
option(DVRP_BUILD_BP_TESTS "Build BP tree and integer recovery tests (no solver)" OFF)
option(DVRP_BUILD_BP_SOLVER_TESTS "Build complete stage BP tests (CPLEX)" OFF)
option(DVRP_BUILD_SOLVER "Build the independent dynamic BP solving CLI (CPLEX)" OFF)
option(DVRP_BUILD_SIMULATION_TESTS "Build dynamic BP integration and CLI tests (CPLEX)" OFF)

set(DVRP_BP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/branch_and_price")
set(DVRP_BBT_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../branching/bbt/include")

set(DVRP_BRANCHING_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/branching/src/branching.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ng/src/ng_route.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cuts/src/cut_controller.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../rounded_cap_cuts/src/rcc_controller.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../rank1_cuts/src/lm_src_controller.cpp")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/src/ng/include")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/src/branching/include")

set(DVRP_PRICING_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/pricing")
set(DVRP_PRICING_SOURCES
    ${DVRP_BRANCHING_SOURCE}
    ${DVRP_PRICING_DIR}/src/pricing_controller.cpp
    ${DVRP_PRICING_DIR}/src/labeling_common.cpp
    ${DVRP_PRICING_DIR}/src/labeling_plain.cpp
    ${DVRP_PRICING_DIR}/src/labeling_backward.cpp
    ${DVRP_PRICING_DIR}/src/labeling_bidirectional.cpp
    ${DVRP_PRICING_DIR}/src/bucket_graph.cpp
    ${DVRP_PRICING_DIR}/src/labeling_bucket.cpp)

set(DVRP_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/read_data/include")
set(ROUTEOPT_CONFIG_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../common/config")
set(DVRP_READER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/read_data/src/read_data.cpp")
set(DVRP_DYNAMIC_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/dynamic/include")
set(DVRP_DYNAMIC_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/dynamic/src/dynamic_controller.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stage/src/stage_data.cpp")

add_executable(dvrp
    src/main.cpp
    ${DVRP_READER_SOURCE}
    ${DVRP_DYNAMIC_SOURCE}
)

target_include_directories(dvrp PRIVATE
    ${DVRP_INCLUDE_DIR}
    ${DVRP_DYNAMIC_INCLUDE_DIR}
    ${ROUTEOPT_CONFIG_INCLUDE_DIR}
)

add_executable(dvrp_read_data_test
    test/read_data_test.cpp
    ${DVRP_READER_SOURCE}
)

target_include_directories(dvrp_read_data_test PRIVATE
    ${DVRP_INCLUDE_DIR}
    ${ROUTEOPT_CONFIG_INCLUDE_DIR}
)

if (BUILD_TESTING)
    add_executable(dvrp_stage_data_test test/stage/stage_data_test.cpp src/stage/src/stage_data.cpp)
    add_test(NAME dvrp_stage_data COMMAND dvrp_stage_data_test)
    add_executable(dvrp_dynamic_test test/dynamic_test.cpp ${DVRP_DYNAMIC_SOURCE} ${DVRP_READER_SOURCE})
    target_include_directories(dvrp_dynamic_test PRIVATE
        ${DVRP_DYNAMIC_INCLUDE_DIR} ${DVRP_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    foreach (case events commitment return distance validation time stop external loaded
            external_deadline empty arithmetic stop_later partition input)
        add_test(NAME dvrp_dynamic_${case} COMMAND dvrp_dynamic_test ${case})
    endforeach ()
    add_test(NAME dvrp_dynamic_reader COMMAND dvrp_dynamic_test reader
        "${CMAKE_CURRENT_SOURCE_DIR}/test/fixtures/minimal_valid.txt")

    add_test(
        NAME dvrp_read_data_test
        COMMAND dvrp_read_data_test
            "${CMAKE_CURRENT_SOURCE_DIR}/test/fixtures/minimal_valid.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/instance"
    )

    add_test(
        NAME dvrp_cli_minimal
        COMMAND dvrp "${CMAKE_CURRENT_SOURCE_DIR}/test/fixtures/minimal_valid.txt"
    )
    set_tests_properties(dvrp_cli_minimal PROPERTIES
        PASS_REGULAR_EXPRESSION "customers=2"
    )

    foreach (invalid_fixture
            invalid_missing_disclosure.txt
            invalid_extra_field.txt
            invalid_time_window.txt
            invalid_customer_id.txt
            invalid_disclosure_time.txt
            invalid_header.txt)
        add_test(
            NAME dvrp_invalid_${invalid_fixture}
            COMMAND dvrp "${CMAKE_CURRENT_SOURCE_DIR}/test/fixtures/${invalid_fixture}"
        )
        set_tests_properties(dvrp_invalid_${invalid_fixture} PROPERTIES
            WILL_FAIL TRUE
        )
    endforeach ()

    add_test(NAME dvrp_cli_missing_argument COMMAND dvrp)
    set_tests_properties(dvrp_cli_missing_argument PROPERTIES WILL_FAIL TRUE)
endif ()

if (DVRP_BUILD_PRICING_TESTS)
    if (NOT BUILD_TESTING)
        message(FATAL_ERROR "DVRP pricing tests require BUILD_TESTING=ON")
    endif ()
    add_executable(dvrp_cut_coefficients_test test/cuts/cut_coefficients_test.cpp
        ${DVRP_BRANCHING_SOURCE} ${DVRP_DYNAMIC_SOURCE})
    add_executable(dvrp_lm_src_test test/cuts/lm_src_test.cpp
        "${CMAKE_CURRENT_SOURCE_DIR}/../../rank1_cuts/src/lm_src_controller.cpp")
    add_executable(dvrp_rank1_default_test test/cuts/rank1_default_test.cpp
        "${CMAKE_CURRENT_SOURCE_DIR}/../../rank1_cuts/src/lm_src_controller.cpp")
    foreach(case plans values validity separation limits memory balance)
        add_test(NAME dvrp_rank1_default_${case} COMMAND dvrp_rank1_default_test ${case})
    endforeach()
    foreach(case values memory dominance separation validity sparse partial)
        add_test(NAME dvrp_lm_src_${case} COMMAND dvrp_lm_src_test ${case})
    endforeach()
    add_executable(dvrp_cut_pricing_test test/cuts/cut_pricing_test.cpp ${DVRP_PRICING_SOURCES}
        ${DVRP_DYNAMIC_SOURCE} test/stage_reference/stage_route_enumerator.cpp)
    add_executable(dvrp_cut_separation_test test/cuts/cut_separation_test.cpp
        ${DVRP_BRANCHING_SOURCE} ${DVRP_DYNAMIC_SOURCE})
    foreach(target dvrp_cut_coefficients_test dvrp_cut_pricing_test dvrp_cut_separation_test)
        target_include_directories(${target} PRIVATE ${DVRP_PRICING_DIR}/include src/node/include
            test/stage_reference ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
        if(MSVC)
            target_compile_options(${target} PRIVATE /utf-8)
        endif()
    endforeach()
    foreach(case projection candidates limits allocations random)
        add_test(NAME dvrp_cut_separation_${case} COMMAND dvrp_cut_separation_test ${case})
        set_tests_properties(dvrp_cut_separation_${case} PROPERTIES TIMEOUT 180)
    endforeach()
    foreach(case values numeric validity)
        add_test(NAME dvrp_cut_coefficients_${case} COMMAND dvrp_cut_coefficients_test ${case})
    endforeach()
    foreach(case fixtures random isolation lm_random lm_fixtures lm_isolation lm_dominance lm_suffixes rank1_random prepared)
        add_test(NAME dvrp_cut_pricing_${case} COMMAND dvrp_cut_pricing_test ${case})
        set_tests_properties(dvrp_cut_pricing_${case} PROPERTIES TIMEOUT 600)
        if(CMAKE_CXX_FLAGS MATCHES "fsanitize=address")
            # Instrumented exhaustive oracles are not algorithm speed benchmarks.
            set_tests_properties(dvrp_cut_pricing_${case} PROPERTIES TIMEOUT 1200)
        endif()
    endforeach()
    # 100 five-customer weighted-cut stages include all 4 branch modes, both domains,
    # phases and backends. Instrumented independent enumeration is intentionally slow.
    set_tests_properties(dvrp_cut_pricing_rank1_random PROPERTIES TIMEOUT 1800)
    add_executable(dvrp_ng_pricing_test test/ng/ng_pricing_test.cpp ${DVRP_PRICING_SOURCES}
        ${DVRP_DYNAMIC_SOURCE} test/stage_reference/stage_route_enumerator.cpp)
    target_include_directories(dvrp_ng_pricing_test PRIVATE ${DVRP_PRICING_DIR}/include src/node/include test/stage_reference
        ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    foreach(case memory random zero dominance isolation)
        add_test(NAME dvrp_ng_pricing_${case} COMMAND dvrp_ng_pricing_test ${case})
    endforeach()
    add_executable(dvrp_pricing_test test/pricing/pricing_test.cpp ${DVRP_PRICING_SOURCES}
        test/stage_reference/stage_route_enumerator.cpp ${DVRP_DYNAMIC_SOURCE})
    add_executable(dvrp_bidirectional_test test/pricing/bidirectional_test.cpp ${DVRP_PRICING_SOURCES}
        test/stage_reference/stage_route_enumerator.cpp ${DVRP_DYNAMIC_SOURCE})
    target_include_directories(dvrp_bidirectional_test PRIVATE ${DVRP_PRICING_DIR}/include src/node/include
        test/stage_reference ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if(MSVC)
        target_compile_options(dvrp_bidirectional_test PRIVATE /utf-8)
    endif()
    foreach(case fixtures random sharing limits boundaries)
        add_test(NAME dvrp_bidirectional_${case} COMMAND dvrp_bidirectional_test ${case})
        set_tests_properties(dvrp_bidirectional_${case} PROPERTIES TIMEOUT 1200)
        if(CMAKE_CXX_FLAGS MATCHES "fsanitize=address")
            set_tests_properties(dvrp_bidirectional_${case} PROPERTIES TIMEOUT 3600)
        endif()
    endforeach()
    add_executable(dvrp_layered_pricing_test test/pricing/layered_pricing_test.cpp ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE})
    target_include_directories(dvrp_layered_pricing_test PRIVATE ${DVRP_PRICING_DIR}/include src/node/include ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if(MSVC)
        target_compile_options(dvrp_layered_pricing_test PRIVATE /utf-8)
    endif()
    foreach(case random quotas dominance isolation)
        add_test(NAME dvrp_layered_pricing_${case} COMMAND dvrp_layered_pricing_test ${case})
        set_tests_properties(dvrp_layered_pricing_${case} PROPERTIES TIMEOUT 120)
    endforeach()
    target_include_directories(dvrp_pricing_test PRIVATE
        ${DVRP_PRICING_DIR}/include src/node/include test/stage_reference
        ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if (MSVC)
        target_compile_options(dvrp_pricing_test PRIVATE /utf-8)
    endif ()
    foreach (case hand resources nonmetric empty zero random validation limits lifecycle size graph dominance boundary dense cache_batch)
        add_test(NAME dvrp_pricing_${case} COMMAND dvrp_pricing_test ${case})
        set_tests_properties(dvrp_pricing_${case} PROPERTIES TIMEOUT 120)
    endforeach ()
    add_executable(dvrp_pricing_property_test test/pricing/pricing_property_test.cpp
        ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE})
    target_include_directories(dvrp_pricing_property_test PRIVATE
        ${DVRP_PRICING_DIR}/include src/node/include
        ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if (MSVC)
        target_compile_options(dvrp_pricing_property_test PRIVATE /utf-8)
    endif ()
    foreach (case fuzz_17 fuzz_4217 fuzz_8391 fuzz_20261015 seven metamorphic numeric limits bitset)
        add_test(NAME dvrp_pricing_property_${case} COMMAND dvrp_pricing_property_test ${case})
        set_tests_properties(dvrp_pricing_property_${case} PROPERTIES TIMEOUT 300)
    endforeach ()
endif ()

if (DVRP_BUILD_BRANCHING_TESTS)
    if (NOT BUILD_TESTING)
        message(FATAL_ERROR "DVRP branching tests require BUILD_TESTING=ON")
    endif ()
    add_executable(dvrp_arc_variant_test test/branching/arc_variant_test.cpp ${DVRP_PRICING_SOURCES}
        test/stage_reference/stage_route_enumerator.cpp ${DVRP_DYNAMIC_SOURCE})
    target_include_directories(dvrp_arc_variant_test PRIVATE ${DVRP_PRICING_DIR}/include src/node/include
        test/stage_reference ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if(MSVC)
        target_compile_options(dvrp_arc_variant_test PRIVATE /utf-8)
    endif()
    foreach(case flows rules random dominance isolation)
        add_test(NAME dvrp_arc_variant_${case} COMMAND dvrp_arc_variant_test ${case})
        set_tests_properties(dvrp_arc_variant_${case} PROPERTIES TIMEOUT 300)
    endforeach()
    add_executable(dvrp_branching_test test/branching/branching_test.cpp ${DVRP_PRICING_SOURCES}
        test/stage_reference/stage_route_enumerator.cpp ${DVRP_DYNAMIC_SOURCE})
    target_include_directories(dvrp_branching_test PRIVATE
        ${DVRP_PRICING_DIR}/include src/node/include test/stage_reference
        ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if (MSVC)
        target_compile_options(dvrp_branching_test PRIVATE /utf-8)
    endif ()
    foreach (case normalize routes candidates no_candidate validation rf_pricing arc_pricing
            conflicts random dominance limits identity)
        add_test(NAME dvrp_branching_${case} COMMAND dvrp_branching_test ${case})
        set_tests_properties(dvrp_branching_${case} PROPERTIES TIMEOUT 180)
    endforeach ()
endif ()

if (DVRP_BUILD_BP_TESTS)
    if (NOT BUILD_TESTING)
        message(FATAL_ERROR "DVRP BP tests require BUILD_TESTING=ON")
    endif ()
    add_executable(dvrp_bp_tree_test test/branch_and_price/bp_tree_test.cpp
        ${DVRP_BP_DIR}/src/integer_recovery.cpp ${DVRP_BRANCHING_SOURCE} ${DVRP_DYNAMIC_SOURCE})
    target_include_directories(dvrp_bp_tree_test PRIVATE ${DVRP_BP_DIR}/include ${DVRP_BBT_INCLUDE_DIR}
        src/column_generation/include src/node/include ${DVRP_PRICING_DIR}/include
        ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if (MSVC)
        target_compile_options(dvrp_bp_tree_test PRIVATE /utf-8)
    endif ()
    foreach (case tree rf arc validation stale status empty numeric atomic)
        add_test(NAME dvrp_bp_tree_${case} COMMAND dvrp_bp_tree_test ${case})
    endforeach ()
endif ()

if (DVRP_BUILD_REFERENCE_SOLVER OR DVRP_BUILD_RMP_TESTS OR DVRP_BUILD_ROOT_CG_TESTS OR DVRP_BUILD_BRANCHING_CG_TESTS OR DVRP_BUILD_BP_SOLVER_TESTS OR DVRP_BUILD_SIMULATION_TESTS)
    if (NOT BUILD_TESTING)
        message(FATAL_ERROR "DVRP solver tests require BUILD_TESTING=ON")
    endif ()
endif ()
if (DVRP_BUILD_SOLVER OR DVRP_BUILD_SIMULATION_TESTS OR DVRP_BUILD_REFERENCE_SOLVER OR DVRP_BUILD_RMP_TESTS OR DVRP_BUILD_ROOT_CG_TESTS OR DVRP_BUILD_BRANCHING_CG_TESTS OR DVRP_BUILD_BP_SOLVER_TESTS)
    set(ROUTEOPT_SOLVER "CPLEX" CACHE STRING "DVRP solver backend (currently CPLEX only)")
    string(TOUPPER "${ROUTEOPT_SOLVER}" ROUTEOPT_SOLVER)
    if (NOT ROUTEOPT_SOLVER STREQUAL "CPLEX")
        message(FATAL_ERROR "DVRP solver targets currently support ROUTEOPT_SOLVER=CPLEX only")
    endif ()
    list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../../external/cmake_modules")
    find_package(CPLEX REQUIRED)
    set(DVRP_REFERENCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/test/stage_reference")
    set(DVRP_SOLVER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../common/solver_interface")
    if (UNIX)
        find_package(Threads REQUIRED)
    endif ()
    # The Windows import library needs its matching runtime DLL beside this test exe.
    if (WIN32)
        get_filename_component(_cplex_root "${CPLEX_INCLUDE_DIR}/.." ABSOLUTE)
        get_filename_component(_cplex_name "${CPLEX_LIBRARY}" NAME_WE)
        find_file(DVRP_CPLEX_RUNTIME NAMES "${_cplex_name}.dll"
            PATHS "${_cplex_root}/bin/x64_win64" "${_cplex_root}/bin/x64_windows_msvc14"
            NO_DEFAULT_PATH)
        if (NOT DVRP_CPLEX_RUNTIME)
            message(FATAL_ERROR "Matching CPLEX DLL not found; set DVRP_CPLEX_RUNTIME explicitly")
        endif ()
    endif ()
    function(configure_dvrp_solver_target target)
        target_include_directories(${target} PRIVATE
            ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR}
            ${DVRP_SOLVER_DIR}/include ${CPLEX_INCLUDE_DIRS})
        target_compile_definitions(${target} PRIVATE SOLVER_TYPE=1)
        target_link_libraries(${target} PRIVATE ${CPLEX_LIBRARIES})
        if (MSVC)
            target_compile_options(${target} PRIVATE /utf-8)
        endif ()
        if (UNIX)
            target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
        endif ()
        if (WIN32)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DVRP_CPLEX_RUNTIME}" "$<TARGET_FILE_DIR:${target}>"
                VERBATIM)
        endif ()
    endfunction()
    function(configure_dvrp_solver_test target)
        configure_dvrp_solver_target(${target})
        target_include_directories(${target} PRIVATE ${DVRP_REFERENCE_DIR})
    endfunction()
    if (DVRP_BUILD_SOLVER OR DVRP_BUILD_SIMULATION_TESTS)
        set(DVRP_SIMULATION_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/simulation")
        set(DVRP_SIMULATION_SOURCES
            ${DVRP_SIMULATION_DIR}/src/simulation_controller.cpp
            ${DVRP_BP_DIR}/src/bp_controller.cpp ${DVRP_BP_DIR}/src/integer_recovery.cpp
            src/column_generation/src/root_cg_controller.cpp src/column_generation/src/node_refinement.cpp src/node/src/node_state.cpp src/node/src/rmp_controller.cpp
            ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE} ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp)
        set(DVRP_SIMULATION_INCLUDES ${DVRP_SIMULATION_DIR}/include ${DVRP_BP_DIR}/include
            ${DVRP_BBT_INCLUDE_DIR} src/column_generation/include src/node/include ${DVRP_PRICING_DIR}/include)
        add_executable(dvrp_solve src/solve_main.cpp ${DVRP_READER_SOURCE} ${DVRP_SIMULATION_SOURCES})
        target_include_directories(dvrp_solve PRIVATE ${DVRP_SIMULATION_INCLUDES} ${DVRP_INCLUDE_DIR})
        configure_dvrp_solver_target(dvrp_solve)
        if (DVRP_BUILD_SIMULATION_TESTS)
            add_executable(dvrp_simulation_test test/simulation/simulation_test.cpp ${DVRP_SIMULATION_SOURCES}
                ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp ${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp)
            target_include_directories(dvrp_simulation_test PRIVATE ${DVRP_SIMULATION_INCLUDES})
            configure_dvrp_solver_test(dvrp_simulation_test)
            foreach (case events empty completion waiting returning external infeasible stops malformed io budgets oracle lifecycle size fractional deep_stop)
                add_test(NAME dvrp_simulation_${case} COMMAND dvrp_simulation_test ${case})
                set_tests_properties(dvrp_simulation_${case} PROPERTIES TIMEOUT 300)
            endforeach ()
            foreach (case success help arguments input infeasible limits bidirectional)
                add_test(NAME dvrp_solve_cli_${case} COMMAND ${CMAKE_COMMAND}
                    "-DPROGRAM=$<TARGET_FILE:dvrp_solve>" "-DCASE=${case}"
                    "-DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/test/simulation/fixtures"
                    "-DREADER_FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/test/fixtures"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/test/simulation/check_cli.cmake")
                set_tests_properties(dvrp_solve_cli_${case} PROPERTIES TIMEOUT 120)
            endforeach ()
        endif ()
    endif ()
    if (DVRP_BUILD_BP_SOLVER_TESTS)
        add_executable(dvrp_bp_solver_test test/branch_and_price/bp_solver_test.cpp
            ${DVRP_READER_SOURCE}
            ${DVRP_BP_DIR}/src/bp_controller.cpp ${DVRP_BP_DIR}/src/integer_recovery.cpp
            src/column_generation/src/root_cg_controller.cpp src/column_generation/src/node_refinement.cpp src/node/src/node_state.cpp src/node/src/rmp_controller.cpp
            ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE}
            ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp ${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp
            ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp)
        target_include_directories(dvrp_bp_solver_test PRIVATE ${DVRP_BP_DIR}/include ${DVRP_BBT_INCLUDE_DIR}
            src/column_generation/include src/node/include ${DVRP_PRICING_DIR}/include ${DVRP_INCLUDE_DIR})
        configure_dvrp_solver_test(dvrp_bp_solver_test)
        get_target_property(_bp_sources dvrp_bp_solver_test SOURCES)
        list(REMOVE_ITEM _bp_sources test/branch_and_price/bp_solver_test.cpp)
        get_target_property(_bp_includes dvrp_bp_solver_test INCLUDE_DIRECTORIES)
        add_executable(dvrp_bidirectional_solver_test test/pricing/bidirectional_solver_test.cpp ${_bp_sources} src/simulation/src/simulation_controller.cpp)
        target_include_directories(dvrp_bidirectional_solver_test PRIVATE ${_bp_includes} src/simulation/include)
        configure_dvrp_solver_test(dvrp_bidirectional_solver_test)
        foreach(case fixtures random dynamic limits restricted)
            add_test(NAME dvrp_bidirectional_solver_${case} COMMAND dvrp_bidirectional_solver_test ${case})
            set_tests_properties(dvrp_bidirectional_solver_${case} PROPERTIES TIMEOUT 1200)
            if(CMAKE_CXX_FLAGS MATCHES "fsanitize=address")
                set_tests_properties(dvrp_bidirectional_solver_${case} PROPERTIES TIMEOUT 3600)
            endif()
        endforeach()
        add_executable(dvrp_cut_bp_test test/cuts/cut_bp_test.cpp ${_bp_sources} src/simulation/src/simulation_controller.cpp)
        target_include_directories(dvrp_cut_bp_test PRIVATE ${_bp_includes} src/simulation/include)
        configure_dvrp_solver_test(dvrp_cut_bp_test)
        add_executable(dvrp_cut_baseline_test test/cuts/cut_baseline_test.cpp ${_bp_sources})
        target_include_directories(dvrp_cut_baseline_test PRIVATE ${_bp_includes})
        configure_dvrp_solver_test(dvrp_cut_baseline_test)
        add_test(NAME dvrp_cut_baseline COMMAND dvrp_cut_baseline_test)
        set_tests_properties(dvrp_cut_baseline PROPERTIES TIMEOUT 1200)
        foreach(case fixtures random boundaries limits dynamic inheritance stopped_dynamic budget)
            add_test(NAME dvrp_cut_bp_${case} COMMAND dvrp_cut_bp_test ${case})
            set_tests_properties(dvrp_cut_bp_${case} PROPERTIES TIMEOUT 1200)
        endforeach()
        add_executable(dvrp_cg_data_test test/root_cg/cg_data_test.cpp ${_bp_sources} src/simulation/src/simulation_controller.cpp)
        target_include_directories(dvrp_cg_data_test PRIVATE ${_bp_includes} src/simulation/include)
        configure_dvrp_solver_test(dvrp_cg_data_test)
        foreach(case coefficients registration snapshots incremental rebuild random dynamic)
            add_test(NAME dvrp_cg_data_${case} COMMAND dvrp_cg_data_test ${case})
            set_tests_properties(dvrp_cg_data_${case} PROPERTIES TIMEOUT 900)
        endforeach()
        add_executable(dvrp_ng_solver_test test/ng/ng_solver_test.cpp ${_bp_sources} src/simulation/src/simulation_controller.cpp)
        target_include_directories(dvrp_ng_solver_test PRIVATE ${_bp_includes} src/simulation/include)
        configure_dvrp_solver_test(dvrp_ng_solver_test)
        foreach(case coefficients fixtures random restricted augmentation inheritance limits dynamic)
            add_test(NAME dvrp_ng_solver_${case} COMMAND dvrp_ng_solver_test ${case})
            set_tests_properties(dvrp_ng_solver_${case} PROPERTIES TIMEOUT 900)
        endforeach()
        add_executable(dvrp_arc_variant_solver_test test/branching/arc_variant_solver_test.cpp ${_bp_sources} src/simulation/src/simulation_controller.cpp)
        target_include_directories(dvrp_arc_variant_solver_test PRIVATE ${_bp_includes} src/simulation/include)
        configure_dvrp_solver_test(dvrp_arc_variant_solver_test)
        foreach(case fixtures random restricted inheritance recovery limits dynamic)
            add_test(NAME dvrp_arc_variant_solver_${case} COMMAND dvrp_arc_variant_solver_test ${case})
            set_tests_properties(dvrp_arc_variant_solver_${case} PROPERTIES TIMEOUT 900)
        endforeach()
        add_executable(dvrp_node_session_test test/node/node_session_test.cpp ${_bp_sources})
        target_include_directories(dvrp_node_session_test PRIVATE ${_bp_includes})
        configure_dvrp_solver_test(dvrp_node_session_test)
        add_test(NAME dvrp_node_session COMMAND dvrp_node_session_test)
        add_executable(dvrp_refactor_test test/refactor/refactor_consistency_test.cpp ${_bp_sources})
        target_include_directories(dvrp_refactor_test PRIVATE ${_bp_includes})
        configure_dvrp_solver_test(dvrp_refactor_test)
        add_executable(dvrp_layered_cg_test test/pricing/layered_cg_test.cpp ${_bp_sources} src/simulation/src/simulation_controller.cpp)
        target_include_directories(dvrp_layered_cg_test PRIVATE ${_bp_includes} src/simulation/include)
        configure_dvrp_solver_test(dvrp_layered_cg_test)
        foreach(case proof fixtures random dynamic)
            add_test(NAME dvrp_layered_cg_${case} COMMAND dvrp_layered_cg_test ${case})
            set_tests_properties(dvrp_layered_cg_${case} PROPERTIES TIMEOUT 300)
        endforeach()
        foreach(case random fixtures)
            add_test(NAME dvrp_refactor_${case} COMMAND dvrp_refactor_test ${case})
            set_tests_properties(dvrp_refactor_${case} PROPERTIES TIMEOUT 900)
        endforeach()
        foreach (case fractional external empty infeasible random limits lifecycle invalid deep size)
            add_test(NAME dvrp_bp_solver_${case} COMMAND dvrp_bp_solver_test ${case})
            set_tests_properties(dvrp_bp_solver_${case} PROPERTIES TIMEOUT 300)
        endforeach ()
        add_test(NAME dvrp_bp_solver_instance COMMAND dvrp_bp_solver_test instance
            "${CMAKE_CURRENT_SOURCE_DIR}/instance/c101_D_25_E_25.txt")
        set_tests_properties(dvrp_bp_solver_instance PROPERTIES TIMEOUT 40)
    endif ()
    if (DVRP_BUILD_BRANCHING_CG_TESTS)
        add_executable(dvrp_branching_cg_test test/branching/branching_cg_test.cpp
            src/column_generation/src/root_cg_controller.cpp src/column_generation/src/node_refinement.cpp src/node/src/node_state.cpp src/node/src/rmp_controller.cpp
            ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE}
            ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp
            ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp)
        target_include_directories(dvrp_branching_cg_test PRIVATE
            src/column_generation/include src/node/include ${DVRP_PRICING_DIR}/include)
        configure_dvrp_solver_test(dvrp_branching_cg_test)
        foreach (case rf arc external conflict random partition context rmp limits empty layered)
            add_test(NAME dvrp_branching_cg_${case} COMMAND dvrp_branching_cg_test ${case})
            set_tests_properties(dvrp_branching_cg_${case} PROPERTIES TIMEOUT 240)
        endforeach ()
    endif ()
    if (DVRP_BUILD_REFERENCE_SOLVER)
        add_executable(dvrp_stage_reference_test
            ${DVRP_REFERENCE_DIR}/stage_reference_test.cpp
            ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp
            ${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp
            ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp ${DVRP_DYNAMIC_SOURCE})
        configure_dvrp_solver_test(dvrp_stage_reference_test)
        foreach (case enumeration resources nonmetric validation limits duals lp mip fractional
                empty infeasible status dynamic lifecycle time_limit)
            add_test(NAME dvrp_reference_${case} COMMAND dvrp_stage_reference_test ${case})
            set_tests_properties(dvrp_reference_${case} PROPERTIES TIMEOUT 120)
        endforeach ()
    endif ()
    if (DVRP_BUILD_ROOT_CG_TESTS)
        add_executable(dvrp_root_cg_test test/root_cg/root_cg_test.cpp
            src/column_generation/src/root_cg_controller.cpp src/column_generation/src/node_refinement.cpp src/node/src/node_state.cpp src/node/src/rmp_controller.cpp
            ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE}
            ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp
            ${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp
            ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp)
        target_include_directories(dvrp_root_cg_test PRIVATE
            src/column_generation/include src/node/include ${DVRP_PRICING_DIR}/include)
        configure_dvrp_solver_test(dvrp_root_cg_test)
        get_target_property(_cut_cg_sources dvrp_root_cg_test SOURCES)
        list(REMOVE_ITEM _cut_cg_sources test/root_cg/root_cg_test.cpp)
        add_executable(dvrp_cut_cg_test test/cuts/cut_cg_test.cpp ${_cut_cg_sources}
            ${DVRP_BP_DIR}/src/bp_controller.cpp ${DVRP_BP_DIR}/src/integer_recovery.cpp)
        target_include_directories(dvrp_cut_cg_test PRIVATE src/column_generation/include src/node/include
            ${DVRP_PRICING_DIR}/include ${DVRP_BP_DIR}/include ${DVRP_BBT_INCLUDE_DIR})
        configure_dvrp_solver_test(dvrp_cut_cg_test)
        # Explicit performance probe; not a production cut scheduler or an automatic slow CTest.
        set(_cut_perf_sources ${_cut_cg_sources})
        list(REMOVE_ITEM _cut_perf_sources "${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp"
            "${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp")
        add_executable(dvrp_cut_performance test/cuts/cut_performance.cpp ${_cut_perf_sources})
        target_include_directories(dvrp_cut_performance PRIVATE src/column_generation/include src/node/include
            ${DVRP_PRICING_DIR}/include)
        configure_dvrp_solver_target(dvrp_cut_performance)
        foreach(case matrix fixtures random lifecycle limits numeric phase_one ng_rebuild automatic automatic_random rank1_manual
                lm_matrix lm_memory lm_automatic lm_random lm_ng_rebuild lm_partial lm_reserve)
            add_test(NAME dvrp_cut_cg_${case} COMMAND dvrp_cut_cg_test ${case})
            set_tests_properties(dvrp_cut_cg_${case} PROPERTIES TIMEOUT 900)
        endforeach()
        foreach (case hand phases fractional infeasible empty random bounds numeric context
                duplicate limits status validation lifecycle size)
            add_test(NAME dvrp_root_cg_${case} COMMAND dvrp_root_cg_test ${case})
            set_tests_properties(dvrp_root_cg_${case} PROPERTIES TIMEOUT 180)
        endforeach ()
    endif ()
    if (DVRP_BUILD_RMP_TESTS)
        add_executable(dvrp_rmp_test test/rmp/rmp_test.cpp src/node/src/rmp_controller.cpp ${DVRP_BRANCHING_SOURCE}
            ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp
            ${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp
            ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp ${DVRP_DYNAMIC_SOURCE})
        target_include_directories(dvrp_rmp_test PRIVATE src/node/include)
        configure_dvrp_solver_test(dvrp_rmp_test)
        foreach (case matrix phases initial resources validation identity duplicate empty infeasible
                full_lp fractional pricing size lifecycle status time_limit per_call_limit)
            add_test(NAME dvrp_rmp_${case} COMMAND dvrp_rmp_test ${case})
            set_tests_properties(dvrp_rmp_${case} PROPERTIES TIMEOUT 120)
        endforeach ()
        if (DVRP_BUILD_PRICING_TESTS)
            add_executable(dvrp_pricing_rmp_test test/pricing/pricing_rmp_test.cpp
                ${DVRP_PRICING_SOURCES} src/node/src/rmp_controller.cpp
                ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp
                ${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp
                ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp ${DVRP_DYNAMIC_SOURCE})
            target_include_directories(dvrp_pricing_rmp_test PRIVATE ${DVRP_PRICING_DIR}/include src/node/include)
            configure_dvrp_solver_test(dvrp_pricing_rmp_test)
            foreach (case basic initial infeasible fractional random empty interrupted stress)
                add_test(NAME dvrp_pricing_rmp_${case} COMMAND dvrp_pricing_rmp_test ${case})
                set_tests_properties(dvrp_pricing_rmp_${case} PROPERTIES TIMEOUT 120)
            endforeach ()
            # Real-instance pricing probe: deliberately no route enumerator linked.
            add_executable(dvrp_pricing_instance_test test/pricing/pricing_instance_test.cpp
                ${DVRP_PRICING_SOURCES} src/node/src/rmp_controller.cpp
                ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp ${DVRP_DYNAMIC_SOURCE} ${DVRP_READER_SOURCE})
            target_include_directories(dvrp_pricing_instance_test PRIVATE
                ${DVRP_PRICING_DIR}/include src/node/include ${DVRP_INCLUDE_DIR})
            configure_dvrp_solver_test(dvrp_pricing_instance_test)
            add_test(NAME dvrp_pricing_instance_smoke COMMAND dvrp_pricing_instance_test
                "${CMAKE_CURRENT_SOURCE_DIR}/instance/c101_D_25_E_25.txt" 2)
            set_tests_properties(dvrp_pricing_instance_smoke PROPERTIES TIMEOUT 90)

            # Independent single-path MIP oracle, isolated under test/. Neither label
            # backend calls it. Enumeration is invoked ONLY by the <=5-customer tests.
            add_executable(dvrp_pricing_mip_test
                test/pricing/mip_reference/pricing_mip.cpp
                test/pricing/mip_reference/pricing_mip_test.cpp
                ${DVRP_PRICING_SOURCES} src/node/src/rmp_controller.cpp
                ${DVRP_REFERENCE_DIR}/stage_route_enumerator.cpp
                ${DVRP_REFERENCE_DIR}/stage_reference_solver.cpp
                ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp ${DVRP_DYNAMIC_SOURCE} ${DVRP_READER_SOURCE})
            target_include_directories(dvrp_pricing_mip_test PRIVATE
                ${DVRP_PRICING_DIR}/include src/node/include ${DVRP_INCLUDE_DIR})
            configure_dvrp_solver_test(dvrp_pricing_mip_test)
            foreach (case hand random numeric certificate multistart cg dominance validation)
                add_test(NAME dvrp_pricing_mip_${case} COMMAND dvrp_pricing_mip_test ${case})
                set_tests_properties(dvrp_pricing_mip_${case} PROPERTIES TIMEOUT 300)
            endforeach ()
            add_test(NAME dvrp_pricing_mip_real COMMAND dvrp_pricing_mip_test real_cg
                "${CMAKE_CURRENT_SOURCE_DIR}/instance/r101_D_25_E_25.txt" 10 10)
            set_tests_properties(dvrp_pricing_mip_real PROPERTIES TIMEOUT 300)
        endif ()
    endif ()
endif ()

# Use our isolated library only where RCC code is actually compiled.
if(BUILD_TESTING AND DVRP_BUILD_PRICING_TESTS)
    add_executable(dvrp_kernel_test test/refactor/kernel_test.cpp ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE})
    target_include_directories(dvrp_kernel_test PRIVATE ${DVRP_PRICING_DIR}/include ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
    if(MSVC)
        target_compile_options(dvrp_kernel_test PRIVATE /utf-8)
    endif()
    foreach(case fixed polling)
        add_test(NAME dvrp_kernel_${case} COMMAND dvrp_kernel_test ${case})
    endforeach()
endif()

# Use our isolated library only where RCC code is actually compiled.
get_property(dvrp_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(t IN LISTS dvrp_targets)
    get_target_property(srcs ${t} SOURCES)
    if("${CMAKE_CURRENT_SOURCE_DIR}/../../rounded_cap_cuts/src/rcc_controller.cpp" IN_LIST srcs)
        if(NOT TARGET dvrp_cvrpsep)
            add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../external/cvrpsep" "dvrp-cvrpsep")
        endif()
        target_link_libraries(${t} PRIVATE dvrp_cvrpsep)
    endif()
endforeach()

# Reuse only explicit production groups with identical compile settings. Test
# sources/oracles stay in their executable; default reader builds do not pull
# in the pricing or solver libraries. No globbing or source-specific macros.
function(dvrp_share_group library marker)
    set(group ${ARGN})
    set(normalized_group)
    foreach(source IN LISTS group)
        get_filename_component(absolute "${source}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        list(APPEND normalized_group "${absolute}")
    endforeach()
    get_filename_component(marker "${marker}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    foreach(target IN LISTS dvrp_targets)
        get_target_property(sources ${target} SOURCES)
        set(normalized)
        foreach(source IN LISTS sources)
            get_filename_component(absolute "${source}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            list(APPEND normalized "${absolute}")
        endforeach()
        if(marker IN_LIST normalized)
            if(NOT TARGET ${library})
                add_library(${library} STATIC ${normalized_group})
                target_include_directories(${library} PRIVATE
                    ${DVRP_PRICING_DIR}/include ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR}
                    src/node/include src/column_generation/include ${DVRP_BP_DIR}/include ${DVRP_BBT_INCLUDE_DIR})
                if(MSVC)
                    target_compile_options(${library} PRIVATE /utf-8)
                endif()
            endif()
            list(REMOVE_ITEM normalized ${normalized_group})
            set_property(TARGET ${target} PROPERTY SOURCES "${normalized}")
            target_link_libraries(${target} PRIVATE ${library})
        endif()
    endforeach()
endfunction()

dvrp_share_group(dvrp_labeling src/pricing/src/pricing_controller.cpp ${DVRP_PRICING_SOURCES} ${DVRP_DYNAMIC_SOURCE})
if(TARGET dvrp_labeling)
    target_link_libraries(dvrp_labeling PRIVATE dvrp_cvrpsep)
endif()
if(DEFINED DVRP_SOLVER_DIR)
    dvrp_share_group(dvrp_lp src/node/src/rmp_controller.cpp
        src/node/src/rmp_controller.cpp ${DVRP_SOLVER_DIR}/src/solver_cplex.cpp)
    if(TARGET dvrp_lp)
        configure_dvrp_solver_target(dvrp_lp)
    endif()
    dvrp_share_group(dvrp_node_cg src/column_generation/src/root_cg_controller.cpp
        src/column_generation/src/root_cg_controller.cpp src/column_generation/src/node_refinement.cpp src/node/src/node_state.cpp)
    if(TARGET dvrp_node_cg)
        target_link_libraries(dvrp_node_cg PRIVATE dvrp_lp dvrp_labeling)
    endif()
    dvrp_share_group(dvrp_bp src/branch_and_price/src/bp_controller.cpp
        src/branch_and_price/src/bp_controller.cpp src/branch_and_price/src/integer_recovery.cpp)
    if(TARGET dvrp_bp)
        target_link_libraries(dvrp_bp PRIVATE dvrp_node_cg)
    endif()
endif()
