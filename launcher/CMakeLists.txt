# Desktop launcher: Qt 6 Quick (LGPL-3.0 modules, linked dynamically). A management front
# end that runs the xbox-native CLI; it links no content or AOT code.
set(LAUNCHER_QT_COMPONENTS Core Gui Network Qml Quick QuickControls2 Svg)
if(XBOX_LAUNCHER STREQUAL "ON")
    find_package(Qt6 6.5 REQUIRED COMPONENTS ${LAUNCHER_QT_COMPONENTS})
else()
    find_package(Qt6 6.5 QUIET COMPONENTS ${LAUNCHER_QT_COMPONENTS})
    if(NOT Qt6_FOUND)
        message(STATUS "Launcher skipped: Qt 6.5+ not found. Set CMAKE_PREFIX_PATH to a Qt 6 kit "
                       "(.github/release/qt.py installs the pinned one), or XBOX_LAUNCHER=ON to require it.")
        return()
    endif()
endif()
message(STATUS "Launcher: Qt ${Qt6_VERSION}")

qt_add_executable(xbox-launcher WIN32 MACOSX_BUNDLE
    src/main.cpp
    src/launcher.cpp src/launcher.hpp
    src/console.cpp src/console.hpp
    src/content.cpp src/content.hpp
    src/cover_cache.cpp src/cover_cache.hpp
    src/sessions.cpp src/sessions.hpp
    src/toolchain.cpp src/toolchain.hpp
    src/process.cpp src/process.hpp
    src/entry.cpp src/entry.hpp
    src/entry_model.cpp src/entry_model.hpp
    src/icon_provider.cpp src/icon_provider.hpp
    src/automation.cpp src/automation.hpp
    src/log_model.hpp src/translation.hpp)
# Next to xbox-native in the build tree, as in a package.
set_target_properties(xbox-launcher PROPERTIES
    AUTOMOC ON
    CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    MACOSX_BUNDLE_GUI_IDENTIFIER org.xboxnative.launcher
    MACOSX_BUNDLE_BUNDLE_NAME xbox-native)
target_compile_features(xbox-launcher PRIVATE cxx_std_20)
target_compile_definitions(xbox-launcher PRIVATE NOMINMAX
    LAUNCHER_VERSION="${NATIVE_VERSION}" LAUNCHER_PROJECT_ROOT="${PROJECT_SOURCE_DIR}")
target_link_libraries(xbox-launcher PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)
if(MSVC)
    target_compile_options(xbox-launcher PRIVATE /utf-8 /Zc:__cplusplus /permissive-)
endif()

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
if(COMMAND qt_policy)
    qt_policy(SET QTP0004 NEW) # a qmldir for the qml/ directory of the module
endif()
qt_add_qml_module(xbox-launcher
    URI NativeLauncher
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES
        qml/Main.qml qml/Theme.qml qml/Icon.qml qml/HintToolTip.qml qml/AppButton.qml
        qml/IconButton.qml qml/Card.qml qml/Badge.qml qml/StatusBadge.qml qml/NavItem.qml
        qml/Sidebar.qml qml/PageHeader.qml qml/SectionTitle.qml qml/EmptyState.qml
        qml/SearchField.qml qml/ChipGroup.qml qml/InfoRow.qml qml/SettingRow.qml
        qml/AppSwitch.qml qml/AppComboBox.qml qml/AppScrollBar.qml qml/Spinner.qml
        qml/ProgressLine.qml qml/BrandMark.qml qml/CoverArt.qml qml/GameCard.qml
        qml/GameRow.qml qml/Toasts.qml qml/DropOverlay.qml qml/StatTile.qml
        qml/ConfirmDialog.qml qml/JobDock.qml qml/HomePage.qml qml/LibraryPage.qml
        qml/GameDetails.qml qml/FirmwarePage.qml qml/SettingsPage.qml qml/AboutPage.qml)

set(banner "${PROJECT_SOURCE_DIR}/docs/assets/xbox-native-banner.png")
set(icon "${PROJECT_SOURCE_DIR}/src/content/app-icon.svg")
set_source_files_properties("${banner}" PROPERTIES QT_RESOURCE_ALIAS banner.png)
set_source_files_properties("${icon}" PROPERTIES QT_RESOURCE_ALIAS app-icon.svg)
qt_add_resources(xbox-launcher launcher_assets PREFIX /assets FILES "${banner}" "${icon}")
qt_add_resources(xbox-launcher launcher_i18n PREFIX /i18n BASE i18n FILES i18n/pt_BR.json)

if(WIN32)
    target_sources(xbox-launcher PRIVATE "${PROJECT_SOURCE_DIR}/src/content/app-icon.rc")
    # Not cached: it must follow the Qt kit when Qt6_DIR changes.
    find_program(LAUNCHER_WINDEPLOYQT windeployqt NO_CACHE REQUIRED
                 HINTS "${QT6_INSTALL_PREFIX}/bin" "${Qt6_DIR}/../../../bin")
    # The build tree gets the Qt runtime too, so that the launcher starts from Explorer.
    add_custom_command(TARGET xbox-launcher POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -DWINDEPLOYQT=${LAUNCHER_WINDEPLOYQT} -DQML_DIR=${CMAKE_CURRENT_SOURCE_DIR}/qml
                -DFAILURE=WARNING -DTARGET=$<TARGET_FILE:xbox-launcher> -P "${CMAKE_CURRENT_SOURCE_DIR}/deploy.cmake"
        VERBATIM)
    install(CODE "
        set(WINDEPLOYQT \"${LAUNCHER_WINDEPLOYQT}\")
        set(QML_DIR \"${CMAKE_CURRENT_SOURCE_DIR}/qml\")
        set(FAILURE FATAL_ERROR)
        set(TARGET \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/xbox-launcher.exe\")")
    install(TARGETS xbox-launcher RUNTIME DESTINATION bin)
    install(SCRIPT deploy.cmake)
endif()

if(NOT BUILD_TESTING)
    return()
endif()
add_executable(launcher-covers-test tests/cover_cache.cpp src/cover_cache.cpp src/cover_cache.hpp)
set_target_properties(launcher-covers-test PROPERTIES AUTOMOC ON)
target_include_directories(launcher-covers-test PRIVATE src)
target_compile_features(launcher-covers-test PRIVATE cxx_std_20)
target_link_libraries(launcher-covers-test PRIVATE Qt6::Core Qt6::Gui Qt6::Network)
add_test(NAME launcher.covers COMMAND launcher-covers-test)
add_executable(launcher-sessions-test tests/sessions.cpp src/sessions.cpp)
target_include_directories(launcher-sessions-test PRIVATE src)
target_compile_features(launcher-sessions-test PRIVATE cxx_std_20)
target_link_libraries(launcher-sessions-test PRIVATE Qt6::Core)
add_test(NAME launcher.sessions COMMAND launcher-sessions-test)
find_package(Python3 3.12 QUIET COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
    message(STATUS "Launcher UI tests skipped: Python 3.12+ not found")
    return()
endif()

# Scripted runs of the real window on the offscreen platform, against synthetic content
# generated at test time.
set(test_dir "${CMAKE_CURRENT_BINARY_DIR}/launcher-test")
add_test(NAME launcher.fixtures COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/make_fixtures.py" "${test_dir}")
add_test(NAME launcher.ui-import COMMAND xbox-launcher --automate --data-dir "${test_dir}/data"
    --import "${test_dir}/content" --expect-entries 5 --expect-ready 4)
add_test(NAME launcher.ui-restore COMMAND xbox-launcher --automate --data-dir "${test_dir}/data" --expect-entries 5 --expect-ready 4)
add_test(NAME launcher.self-test COMMAND xbox-launcher --self-test)
set_tests_properties(launcher.fixtures PROPERTIES FIXTURES_SETUP launcher_content)
set_tests_properties(launcher.ui-import PROPERTIES FIXTURES_REQUIRED launcher_content FIXTURES_SETUP launcher_library
    PASS_REGULAR_EXPRESSION "automation: passed" FAIL_REGULAR_EXPRESSION "automation: FAIL")
set_tests_properties(launcher.ui-restore PROPERTIES FIXTURES_REQUIRED "launcher_content;launcher_library"
    PASS_REGULAR_EXPRESSION "automation: loaded 5 entries.*automation: passed" FAIL_REGULAR_EXPRESSION "automation: FAIL")
set_tests_properties(launcher.self-test PROPERTIES PASS_REGULAR_EXPRESSION "self-test: ok")
set(tests launcher.covers launcher.sessions launcher.ui-import launcher.ui-restore launcher.self-test)
set(environment "QT_QPA_PLATFORM=offscreen" "QT_QUICK_BACKEND=software" "XBOX_LAUNCHER_HOME=${test_dir}/home"
    "XBOX_LAUNCHER_CLI=$<TARGET_FILE:xbox-native>")
if(WIN32)
    get_filename_component(qt_bin "${LAUNCHER_WINDEPLOYQT}" DIRECTORY)
    list(APPEND environment "QT_QPA_PLATFORM_PLUGIN_PATH=${qt_bin}/../plugins/platforms" "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")
    set_tests_properties(${tests} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${qt_bin}")
endif()
set_tests_properties(${tests} PROPERTIES ENVIRONMENT "${environment}" TIMEOUT 180)
