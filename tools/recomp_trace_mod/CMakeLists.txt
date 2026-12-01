# Standalone build (not part of the port's main tree): a mod DLL for the ReXGlue TU3 recomp
# (Skate3Recomp-Windows), loaded by its XInput1_4.dll proxy modloader from Mods\<name>\*.dll.
#   cmake -S tools/recomp_trace_mod -B build-recomp-mod -A x64
#   cmake --build build-recomp-mod --config Release
# tu3_trace_selftest.exe OUT_DIR checks the block recorder without the game; then
#   python tools/recomp_trace_mod/tu3_blocks.py verify OUT_DIR
cmake_minimum_required(VERSION 3.20)
project(tu3_trace_mod CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # no extra runtime DLLs next to the mod
string(REPLACE "/EHsc" "/EHa" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}") # SEH faults in the recording unwind C++ locks
add_library(tu3_trace SHARED tu3_trace.cpp)
target_compile_options(tu3_trace PRIVATE /W4 /permissive- /utf-8)
target_compile_definitions(tu3_trace PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
add_executable(tu3_trace_selftest tu3_trace.cpp)
target_compile_options(tu3_trace_selftest PRIVATE /W4 /permissive- /utf-8 /wd4505)
target_compile_definitions(tu3_trace_selftest PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS TU3_TRACE_SELFTEST)
