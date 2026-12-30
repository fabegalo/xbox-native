cmake_minimum_required(VERSION 3.20)
project(xbox-native-aot LANGUAGES C)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8
   OR NOT CMAKE_C_COMPILER_ID STREQUAL "Clang"
   OR NOT CMAKE_C_COMPILER_VERSION VERSION_EQUAL "23.1.7"
   OR NOT CMAKE_C_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "The experimental host requires LLVM Clang 23.1.7 targeting Windows x64")
endif()
set(XBOXRECOMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${SDK}" sdk EXCLUDE_FROM_ALL)

# Keep the SDK checkout pristine. Replace storage and presentation inside the same
# kernel target so file opens and directory queries see the same mount.
get_target_property(kernel_sources xbox_kernel SOURCES)
list(REMOVE_ITEM kernel_sources kernel_bridge.c xbox_memory_layout.c kernel_hal.c kernel_path.c kernel_io.c)
set_property(TARGET xbox_kernel PROPERTY SOURCES "${kernel_sources};${WORK}/kernel_bridge.c;${WORK}/xbox_memory_layout.c;${WORK}/kernel_hal.c;${WORK}/kernel_path.c;${WORK}/kernel_io.c")

file(GLOB translated CONFIGURE_DEPENDS "${WORK}/gen/recomp_*.c")
list(REMOVE_ITEM translated "${WORK}/gen/recomp_stubs_unresolved.c")
add_executable(xbox-aot host.c settings.c ${translated} "${WORK}/missing.c" "${WORK}/observed.c")
target_compile_features(xbox-aot PRIVATE c_std_11)
target_compile_definitions(xbox-aot PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(xbox-aot PRIVATE "${WORK}" "${WORK}/gen" "${SDK}/templates/runtime")
target_compile_options(xbox-aot PRIVATE /bigobj /utf-8 /W0)
target_compile_options(xbox-aot PRIVATE /O2 /clang:-fno-strict-aliasing)
# Guest registers are statically initialized C TLS in this executable. Avoid
# Clang's per-access checks for late-loaded DLLs in translated code only.
set_source_files_properties(${translated} "${WORK}/observed.c" PROPERTIES
    COMPILE_OPTIONS "/Zc:tlsGuards-")
target_link_options(xbox-aot PRIVATE /STACK:16777216)
target_link_libraries(xbox-aot PRIVATE xboxrecomp user32 advapi32 ws2_32 ole32 oleaut32
    shell32 shlwapi bcrypt winmm dbghelp gdi32 d3d11 dxgi dxguid d3dcompiler xinput
    uuid mfplat mfreadwrite mfuuid avrt)

# Run discovery with the same graphics backend, without displaying a window.
get_target_property(graphics_sources xbox_d3d8 SOURCES)
list(REMOVE_ITEM graphics_sources d3d11_host_win32.c nv2a_pb_d3d11.c)
set_property(TARGET xbox_d3d8 PROPERTY SOURCES
    "${graphics_sources};${WORK}/d3d11_host_win32.c;${WORK}/nv2a_pb_d3d11.c")
target_include_directories(xbox_d3d8 PRIVATE "${SDK}/src/d3d" "${CMAKE_CURRENT_SOURCE_DIR}")
