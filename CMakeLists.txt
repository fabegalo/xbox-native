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

add_executable(xbox-native src/content/main.cpp)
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
    set_tests_properties(content.library content.inspect PROPERTIES TIMEOUT 15)
endif()
