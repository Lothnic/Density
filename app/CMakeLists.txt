# QML app. lumenapp holds the QML module "Lumen" and the backend bindings; lumendesk and the
# offscreen smoke test link it.
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick QuickControls2 QuickDialogs2 Test Multimedia Quick3D)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswresample)
qt_standard_project_setup(REQUIRES 6.8)
qt_add_library(lumenapp STATIC)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(lumenapp URI Lumen VERSION 1.0 RESOURCE_PREFIX /qt/qml OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Lumen
  QML_FILES qml/Main.qml qml/Theme.qml qml/Adjustments.qml qml/Module.qml qml/ControlRow.qml qml/CurveEditor.qml
    qml/HslMixer.qml qml/ProfileDialog.qml qml/ViewerCanvas.qml qml/ScopePanel.qml qml/InspectorDialog.qml qml/Transport.qml qml/Microscope.qml
    qml/PixelBox.qml qml/PixelIcon.qml qml/PixelDither.qml qml/PixelCombo.qml qml/DevelopingCard.qml
    library/LibraryWorkspace.qml library/RecipesPanel.qml library/DeliverWorkspace.qml library/PanelButton.qml library/PanelCheck.qml
    library/FilmsPanel.qml library/IconButton.qml qml/ShortcutsDialog.qml qml/Help.js
  SOURCES app.h app.cpp desk.h desk.cpp grade.h grade.cpp viewer.h viewer.cpp developing.h developing.cpp motion.h motion.cpp microscopemodel.h microscopemodel.cpp
    library/workspaces.h library/workspaces.cpp
  RESOURCES fonts/PixelifySans.ttf fonts/Silkscreen-Regular.ttf
  IMPORTS QtQuick.Dialogs)
target_include_directories(lumenapp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/library)
target_link_libraries(lumenapp PUBLIC Qt6::Quick Qt6::QuickControls2 Qt6::QuickDialogs2 Qt6::Multimedia Qt6::Quick3D lumenapi
                      PRIVATE PkgConfig::FFMPEG $<TARGET_NAME_IF_EXISTS:OpenMP::OpenMP_CXX>)

qt_add_executable(lumendesk main.cpp)
target_link_libraries(lumendesk PRIVATE lumenapp lumenappplugin)
target_compile_definitions(lumendesk PRIVATE LUMEN_VERSION="${PROJECT_VERSION}")
set_target_properties(lumendesk PROPERTIES WIN32_EXECUTABLE ON MACOSX_BUNDLE ON)
install(TARGETS lumendesk BUNDLE DESTINATION .)
install(FILES lumendesk.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${PROJECT_SOURCE_DIR}/lumen-desk.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME lumendesk.svg)
# Windows and macOS: Qt, its plugins and QML modules beside the binary (windeployqt/macdeployqt).
# Linux bundles them with linuxdeploy (scripts/package_linux.sh).
if(WIN32 OR APPLE)
  qt_generate_deploy_qml_app_script(TARGET lumendesk OUTPUT_SCRIPT deploy NO_UNSUPPORTED_PLATFORM_ERROR)
  install(SCRIPT ${deploy})
endif()
add_test(NAME app_version COMMAND lumendesk --version)
set_tests_properties(app_version PROPERTIES PASS_REGULAR_EXPRESSION "^Lumen Desk ${PROJECT_VERSION}"
                     ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
set_target_properties(lumendesk PROPERTIES QT_QML_ROOT_PATH ${CMAKE_CURRENT_SOURCE_DIR})  # import scan for deployment

# Main.qml holds the Library and Recipes models: tests keep them off the user's folders.
set(shell_env "LUMEN_MUTE=1;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/test_home/config;LUMEN_LIBRARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/test_home/library;LUMEN_RECIPE_DIR=${CMAKE_CURRENT_BINARY_DIR}/test_home/recipes")
add_test(NAME startup_responsive COMMAND lumendesk --check-startup)
set_tests_properties(startup_responsive PROPERTIES TIMEOUT 45 PASS_REGULAR_EXPRESSION "Startup responsive"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;LUMEN_BACKEND=vulkan;${shell_env}")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_test(NAME open_responsive COMMAND lumendesk --check-open)
  set_tests_properties(open_responsive PROPERTIES TIMEOUT 45 PASS_REGULAR_EXPRESSION "Open responsive"
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;LUMEN_BACKEND=cpu;LUMEN_AUTOSAVE=0;${shell_env}")
endif()
add_executable(test_app ${PROJECT_SOURCE_DIR}/tests/test_app.cpp)
target_link_libraries(test_app PRIVATE lumenapp lumenappplugin)
target_include_directories(test_app PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(test_app PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME app COMMAND test_app WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(app PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;${shell_env}")

add_executable(test_shell ${PROJECT_SOURCE_DIR}/tests/test_shell.cpp)
target_link_libraries(test_shell PRIVATE lumenapp lumenappplugin Qt6::Test)
target_include_directories(test_shell PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(test_shell PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME shell COMMAND test_shell WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(shell PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;${shell_env}")

add_executable(test_panels ${PROJECT_SOURCE_DIR}/tests/test_panels.cpp)
target_link_libraries(test_panels PRIVATE lumenapp lumenappplugin)
target_include_directories(test_panels PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(test_panels PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME panels COMMAND test_panels WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(panels PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;${shell_env}")

add_executable(test_viewer ${PROJECT_SOURCE_DIR}/tests/test_viewer.cpp)
target_link_libraries(test_viewer PRIVATE lumenapp lumenappplugin)
target_include_directories(test_viewer PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(test_viewer PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME viewer COMMAND test_viewer WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(viewer PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable(test_developing ${PROJECT_SOURCE_DIR}/tests/test_developing.cpp)
target_link_libraries(test_developing PRIVATE lumenapp lumenappplugin)
target_include_directories(test_developing PRIVATE ${PROJECT_SOURCE_DIR}/tests)
add_test(NAME developing COMMAND test_developing WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(developing PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;${shell_env}")

add_executable(test_motion ${PROJECT_SOURCE_DIR}/tests/test_motion.cpp)
target_link_libraries(test_motion PRIVATE lumenapp lumenappplugin Qt6::Test)
target_include_directories(test_motion PRIVATE ${PROJECT_SOURCE_DIR}/tests)
add_test(NAME motion COMMAND test_motion WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
# The live playback assertions measure drift against real time. Keep the heavy
# crystal benchmarks from saturating the machine during that measurement.
set_tests_properties(motion PROPERTIES RUN_SERIAL TRUE)
set_tests_properties(motion PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;${shell_env}")

# Library, Recipes and Deliver workspaces (app/library), one offscreen smoke test each.
add_executable(test_ui_library ${PROJECT_SOURCE_DIR}/tests/test_ui_library.cpp)
target_link_libraries(test_ui_library PRIVATE lumenapp lumenappplugin)
target_include_directories(test_ui_library PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(test_ui_library PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
foreach(ws library recipes films deliver)
  add_test(NAME ui_${ws} COMMAND test_ui_library ${ws} WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
  set_tests_properties(ui_${ws} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endforeach()

add_executable(test_microscope_ui ${PROJECT_SOURCE_DIR}/tests/test_microscope_ui.cpp)
target_link_libraries(test_microscope_ui PRIVATE lumenapp lumenappplugin)
target_include_directories(test_microscope_ui PRIVATE ${PROJECT_SOURCE_DIR}/tests)
add_test(NAME microscope_ui COMMAND test_microscope_ui WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(microscope_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# UI review screenshots (tools/shots.cpp), not a test.
add_executable(shots EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tools/shots.cpp)
target_link_libraries(shots PRIVATE lumenapp lumenappplugin)
# App-side timings (tools/appbench.cpp), not a test.
add_executable(appbench EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tools/appbench.cpp)
target_link_libraries(appbench PRIVATE lumenapp lumenappplugin)
