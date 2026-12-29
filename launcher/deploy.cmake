# Copies the Qt runtime next to the launcher (Windows), with the offscreen platform that the
# self-test and UI tests use. Compiler runtimes come from the release script.
execute_process(COMMAND "${WINDEPLOYQT}" --release --qmldir "${QML_DIR}" --no-translations --no-system-d3d-compiler
                        --no-system-dxc-compiler --no-opengl-sw --no-compiler-runtime --include-plugins qoffscreen
                        --verbose 0 "${TARGET}"
                RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(${FAILURE} "windeployqt failed (${result}); run the launcher with Qt's bin directory on PATH.\n${output}")
endif()
