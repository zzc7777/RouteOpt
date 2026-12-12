cmake_minimum_required(VERSION 3.20)
project(original_rank1_replay LANGUAGES CXX)

# An isolated comparison executable. Never link these targets into DVRP.
get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../.." ABSOLUTE)
set(SOURCE_ROOT "${repo}" CACHE PATH "Repository or frozen tree containing packages/")
set(original "${SOURCE_ROOT}/packages")
list(APPEND CMAKE_MODULE_PATH "${original}/external/cmake_modules")
find_package(CPLEX REQUIRED)
add_subdirectory("${original}/common" common)
add_subdirectory("${original}/rank1_cuts" rank1)

add_executable(original_rank1_replay original.cpp)
target_compile_features(original_rank1_replay PRIVATE cxx_std_20)
target_compile_definitions(original_rank1_replay PRIVATE SOLVER_TYPE=1 NOMINMAX WIN32_LEAN_AND_MEAN)
target_include_directories(original_rank1_replay PRIVATE
    "${original}/external/eigen" "${original}/external/boost" ${CPLEX_INCLUDE_DIRS})
target_link_libraries(original_rank1_replay PRIVATE COMMON_INCLUDES RANK1_CUTS_INCLUDES ${CPLEX_LIBRARIES})
if(MSVC)
    target_compile_options(original_rank1_replay PRIVATE /utf-8)
    get_filename_component(cplex "${CPLEX_INCLUDE_DIR}" DIRECTORY)
    get_filename_component(dll_name "${CPLEX_LIBRARY}" NAME_WE)
    add_custom_command(TARGET original_rank1_replay POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${cplex}/bin/x64_win64/${dll_name}.dll" "$<TARGET_FILE_DIR:original_rank1_replay>" VERBATIM)
endif()
