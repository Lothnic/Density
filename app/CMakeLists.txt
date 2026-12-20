# QML app. lumenapp holds the QML module "Lumen" and the backend bindings; lumendesk and the
# offscreen smoke test link it.
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick QuickControls2 Multimedia)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
qt_standard_project_setup(REQUIRES 6.8)
qt_add_library(lumenapp STATIC)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(lumenapp URI Lumen VERSION 1.0 RESOURCE_PREFIX /qt/qml OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Lumen
  QML_FILES qml/Main.qml qml/Theme.qml qml/Transport.qml
  SOURCES app.h app.cpp motion.h motion.cpp media_fallback.cpp)
target_include_directories(lumenapp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# ponytail: the chart and stock tables are read from the source tree until packaging installs them.
target_compile_definitions(lumenapp PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(lumenapp PUBLIC Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia lumenapi PRIVATE PkgConfig::FFMPEG)

qt_add_executable(lumendesk main.cpp)
target_link_libraries(lumendesk PRIVATE lumenapp lumenappplugin)

add_executable(test_app ${PROJECT_SOURCE_DIR}/tests/test_app.cpp)
target_link_libraries(test_app PRIVATE lumenapp lumenappplugin)
target_include_directories(test_app PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(test_app PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME app COMMAND test_app WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(app PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable(test_motion ${PROJECT_SOURCE_DIR}/tests/test_motion.cpp)
target_link_libraries(test_motion PRIVATE lumenapp lumenappplugin)
target_include_directories(test_motion PRIVATE ${PROJECT_SOURCE_DIR}/tests)
add_test(NAME motion COMMAND test_motion WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
set_tests_properties(motion PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
