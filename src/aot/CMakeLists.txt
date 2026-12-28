cmake_minimum_required(VERSION 3.20)
project(xbox-native-aot LANGUAGES C)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
    message(FATAL_ERROR "The experimental host requires MSVC x64")
endif()
set(XBOXRECOMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${SDK}" sdk EXCLUDE_FROM_ALL)

# Keep the SDK checkout pristine. Replace storage and presentation inside the same
# kernel target so file opens and directory queries see the same mount.
get_target_property(kernel_sources xbox_kernel SOURCES)
list(REMOVE_ITEM kernel_sources kernel_path.c nv2a_pb_exec.c)
set_property(TARGET xbox_kernel PROPERTY SOURCES "${kernel_sources};${WORK}/kernel_path.c;${WORK}/nv2a_pb_exec.c")

file(GLOB translated CONFIGURE_DEPENDS "${WORK}/gen/recomp_*.c")
list(REMOVE_ITEM translated "${WORK}/gen/recomp_stubs_unresolved.c")
add_executable(xbox-aot host.c ${translated} "${WORK}/missing.c" "${WORK}/observed.c")
target_compile_features(xbox-aot PRIVATE c_std_11)
target_compile_definitions(xbox-aot PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(xbox-aot PRIVATE "${WORK}" "${WORK}/gen" "${SDK}/templates/runtime")
# Preserve reads in guest busy waits until volatile semantics have been verified.
target_compile_options(xbox-aot PRIVATE /bigobj /utf-8 /Od /MP4 /W0)
target_link_options(xbox-aot PRIVATE /STACK:16777216)
target_link_libraries(xbox-aot PRIVATE xboxrecomp user32 advapi32 ws2_32 ole32 oleaut32
    shell32 shlwapi bcrypt winmm dbghelp gdi32 d3d11 dxgi dxguid d3dcompiler xinput
    uuid mfplat mfreadwrite mfuuid avrt)
