cmake_minimum_required(VERSION 3.20)
project(xbox-native LANGUAGES CXX)

if(XBOX_PIN_LLVM AND (NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR
   NOT CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL "23.1.7" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8))
    message(FATAL_ERROR "win-amd64 requires LLVM Clang 23.1.7 for Windows x64")
endif()

add_library(xbox-content STATIC src/content/inspect.cpp src/content/digest.cpp src/content/dashboard.cpp)
if(WIN32)
    target_link_libraries(xbox-content PRIVATE bcrypt)
elseif(NOT APPLE)
    find_package(OpenSSL 1.1 REQUIRED COMPONENTS Crypto)
    target_link_libraries(xbox-content PRIVATE OpenSSL::Crypto)
endif()
target_include_directories(xbox-content PUBLIC src/content)
target_compile_features(xbox-content PUBLIC cxx_std_20)
set_target_properties(xbox-content PROPERTIES CXX_EXTENSIONS OFF)

set(NATIVE_VERSION "0.9.0-dev" CACHE STRING "Version assigned by the release pipeline")
add_executable(xbox-native src/content/main.cpp)
target_compile_definitions(xbox-native PRIVATE NATIVE_VERSION="${NATIVE_VERSION}")
target_link_libraries(xbox-native PRIVATE xbox-content)
if(WIN32)
    enable_language(RC)
    target_sources(xbox-native PRIVATE src/content/app-icon.rc)
    set_property(SOURCE src/content/app-icon.rc APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/content/app-icon.ico")
endif()
set_target_properties(xbox-native PROPERTIES CXX_EXTENSIONS OFF)
if(MINGW)
    target_link_options(xbox-native PRIVATE -municode)
endif()

install(TARGETS xbox-native RUNTIME DESTINATION bin)
install(FILES LICENSE DESTINATION share/xbox-native)

include(CTest)

# Desktop launcher (Qt 6): a front end that runs this CLI and links none of its code.
set(XBOX_LAUNCHER AUTO CACHE STRING "Desktop launcher: AUTO (when Qt 6.5+ is found), ON (require Qt) or OFF")
set_property(CACHE XBOX_LAUNCHER PROPERTY STRINGS AUTO ON OFF)
if(NOT XBOX_LAUNCHER STREQUAL "OFF")
    add_subdirectory(launcher)
endif()

if(BUILD_TESTING)
    find_package(Python3 3.12 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME aot.contracts
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/aot.py")
    endif()
    add_test(NAME content.library
        COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:xbox-native>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/library.cmake")
    add_executable(inspect-test tests/inspect.cpp)
    target_link_libraries(inspect-test PRIVATE xbox-content)
    add_test(NAME content.inspect COMMAND inspect-test)
    add_executable(sample-grid-test tests/sample_grid.cpp)
    add_test(NAME gpu.sample-grid COMMAND sample-grid-test)
    set_tests_properties(content.library content.inspect PROPERTIES TIMEOUT 15)
endif()

if(WIN32 AND XBOX_PIN_LLVM)
    # Deliver the same Clang and Ninja used by the release preset. Keep developer
    # checkouts and package caches off the target's PATH.
    get_filename_component(llvm_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(cmake_bin "${CMAKE_COMMAND}" DIRECTORY)
    install(DIRECTORY src/aot DESTINATION bin PATTERN "__pycache__" EXCLUDE)
    install(PROGRAMS "${CMAKE_MAKE_PROGRAM}" DESTINATION bin/tools)
    install(PROGRAMS "${CMAKE_COMMAND}" DESTINATION bin/tools/cmake/bin)
    install(DIRECTORY "${cmake_bin}/../share/" DESTINATION bin/tools/cmake/share
            PATTERN "Help" EXCLUDE PATTERN "Vim" EXCLUDE)
    install(DIRECTORY "${cmake_bin}/../doc/cmake/" DESTINATION bin/tools/licenses/cmake
            FILES_MATCHING PATTERN "Copyright.txt" PATTERN "LICENSE.rst" PATTERN "LICENSE"
            PATTERN "NOTICE" PATTERN "COPYING" PATTERN "html" EXCLUDE)
    install(PROGRAMS "${llvm_bin}/clang-cl.exe" "${llvm_bin}/lld-link.exe"
            "${llvm_bin}/llvm-lib.exe" "${llvm_bin}/llvm-mt.exe" "${llvm_bin}/llvm-rc.exe"
            DESTINATION bin/tools/llvm/bin)
    install(DIRECTORY "${llvm_bin}/../lib/clang/23/" DESTINATION bin/tools/llvm/lib/clang/23)
    configure_file(cmake/stage-aot.cmake.in stage-aot.cmake @ONLY)
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/stage-aot.cmake")
    target_compile_definitions(xbox-native PRIVATE XBOX_PORTABLE_AOT NOMINMAX)
endif()
