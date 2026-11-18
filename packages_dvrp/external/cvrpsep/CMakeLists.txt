# DVRP-only RCC dependency closure; output stays in the build tree.
add_library(dvrp_cvrpsep STATIC capsep.cpp compcuts.cpp compress.cpp cutbase.cpp
    fcapfix.cpp grsearch.cpp mxf.cpp sort.cpp cnstrmgr.cpp basegrph.cpp memmod.cpp
    strngcmp.cpp dvrp_guard.cpp)
target_include_directories(dvrp_cvrpsep PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(dvrp_cvrpsep PUBLIC cxx_std_20)
