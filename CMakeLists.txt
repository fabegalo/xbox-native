cmake_minimum_required(VERSION 3.20)
project(xbox-native LANGUAGES CXX)

add_executable(xbox-native src/content/main.cpp)
target_compile_features(xbox-native PRIVATE cxx_std_20)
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
    add_test(NAME content.library
        COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:xbox-native>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/library.cmake")
    set_tests_properties(content.library PROPERTIES TIMEOUT 15)
endif()
