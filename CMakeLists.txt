cmake_minimum_required(VERSION 3.20)
project(xbox-native LANGUAGES CXX)

add_library(xbox-content STATIC src/content/inspect.cpp)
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
    add_test(NAME content.library
        COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:xbox-native>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/library.cmake")
    add_executable(inspect-test tests/inspect.cpp)
    target_link_libraries(inspect-test PRIVATE xbox-content)
    add_test(NAME content.inspect COMMAND inspect-test)
    set_tests_properties(content.library content.inspect PROPERTIES TIMEOUT 15)
endif()
