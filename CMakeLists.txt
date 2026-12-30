cmake_minimum_required(VERSION 3.21)
project(RealBlood VERSION 0.9.38 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)

# RB_VR builds the Skyrim VR 1.4.15 DLL, against a CommonLibSSE-NG that knows VR's class layouts (the vendored 3.7.0 stays
# the one for 1.6). VR only, not all runtimes in one DLL: that way every layout is VR's own at compile time.
option(RB_VR "Build for Skyrim VR 1.4.15 instead of SE/AE" OFF)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
if(RB_VR)
  set(RB_COMMONLIB_DIR "" CACHE PATH "CommonLibSSE-NG 8.x checkout, for RB_VR")
  set(ENABLE_SKYRIM_VR ON CACHE BOOL "" FORCE)
  set(ENABLE_SKYRIM_SE OFF CACHE BOOL "" FORCE)
  set(ENABLE_SKYRIM_AE OFF CACHE BOOL "" FORCE)
  set(SKSE_SUPPORT_PATCH_SAFETY OFF CACHE BOOL "" FORCE)
  set(COMMONLIB_ENABLE_IPO OFF CACHE BOOL "" FORCE)
  add_subdirectory("${RB_COMMONLIB_DIR}" CommonLibSSE EXCLUDE_FROM_ALL)
  set(RB_COMMONLIB_PCH "${RB_COMMONLIB_DIR}/include/SKSE/Impl/PCH.h")
else()
  # CommonLibSSE-NG, vendored (SE + AE, no VR, no tests)
  set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
  set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
  set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
  add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)
  set(RB_COMMONLIB_PCH "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG/include/SKSE/Impl/PCH.h")
endif()

add_library(RealBlood SHARED src/main.cpp src/Bodies.cpp src/BodyRuns.cpp src/WoundShader.cpp src/CutDraw.cpp src/Gore.cpp src/gore/gorecore.cpp)
target_link_libraries(RealBlood PRIVATE CommonLibSSE::CommonLibSSE)
target_compile_options(RealBlood PRIVATE /utf-8 /EHsc /permissive- /Zc:preprocessor)
target_precompile_headers(RealBlood PRIVATE "${RB_COMMONLIB_PCH}")
if(RB_VR)
  target_compile_definitions(RealBlood PRIVATE RB_VR=1 NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
target_compile_options(CommonLibSSE PRIVATE /utf-8 /Zc:preprocessor)

# keep build-machine paths out of the release DLL (log source locations, PDB path)
string(REPLACE "/" "\\" RB_TRIM "${CMAKE_SOURCE_DIR}/")
target_compile_options(RealBlood PRIVATE "/d1trimfile:${RB_TRIM}")
target_compile_options(CommonLibSSE PRIVATE "/d1trimfile:${RB_TRIM}")
target_link_options(RealBlood PRIVATE "/PDBALTPATH:%_PDB%")
if(RB_VR)
  target_link_options(RealBlood PRIVATE "/MAP:${CMAKE_BINARY_DIR}/RealBlood.map")   # tests/addresses.py reads it
endif()

# offline voxel gore tool (milestone 1 of docs/VOXEL_GORE_SKYRIM_PLAN.md); no game code
add_executable(gore_offline tools/gore_offline/gore_offline.cpp src/gore/gorecore.cpp)
target_compile_options(gore_offline PRIVATE /utf-8 /EHsc /permissive- /fp:precise /O2)

# offline tests of the VR port, kept outside this folder
if(RB_VR AND RB_TESTS_DIR)
  include("${RB_TESTS_DIR}/CMakeLists.txt")
endif()
