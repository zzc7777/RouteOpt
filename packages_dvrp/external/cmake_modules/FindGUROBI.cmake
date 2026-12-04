# DVRP adaptation of packages/external/cmake_modules/FindGUROBI.cmake.
# RouteOpt, Copyright (c) 2025 Zhengzhong (Ricky) You, GPL-3.0.
# Do not bake this workstation's installation path into the build.
set(GUROBI_ROOT "$ENV{GUROBI_HOME}" CACHE PATH "Gurobi installation root")
find_path(GUROBI_INCLUDE_DIR NAMES gurobi_c.h HINTS "${GUROBI_ROOT}/include")
if(NOT GUROBI_LIBRARY)
    file(GLOB _dvrp_gurobi_libraries
        "${GUROBI_ROOT}/lib/gurobi[0-9]*.lib"
        "${GUROBI_ROOT}/lib/libgurobi[0-9]*.so"
        "${GUROBI_ROOT}/lib/libgurobi[0-9]*.dylib")
    list(FILTER _dvrp_gurobi_libraries EXCLUDE REGEX "_light")
    list(SORT _dvrp_gurobi_libraries)
    if(_dvrp_gurobi_libraries)
        list(REVERSE _dvrp_gurobi_libraries)
        list(GET _dvrp_gurobi_libraries 0 _dvrp_gurobi_library)
        set(GUROBI_LIBRARY "${_dvrp_gurobi_library}" CACHE FILEPATH "Gurobi C library")
    endif()
endif()
include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(GUROBI REQUIRED_VARS GUROBI_LIBRARY GUROBI_INCLUDE_DIR)
set(GUROBI_INCLUDE_DIRS "${GUROBI_INCLUDE_DIR}")
set(GUROBI_LIBRARIES "${GUROBI_LIBRARY}")
mark_as_advanced(GUROBI_INCLUDE_DIR GUROBI_LIBRARY)
