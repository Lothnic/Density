# Library, Recipes and Deliver workspaces: QML module Lumen.Library. lumendesk links it once the
# library, recipes, media and export lanes provide their api/ implementations.
find_package(Qt6 6.8 REQUIRED COMPONENTS QuickDialogs2)
qt_add_library(lumenlibraryui STATIC)
qt_add_qml_module(lumenlibraryui URI Lumen.Library VERSION 1.0 RESOURCE_PREFIX /qt/qml
  OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/app/Lumen/Library
  QML_FILES LibraryWorkspace.qml RecipesPanel.qml DeliverWorkspace.qml PanelButton.qml PanelCheck.qml
  SOURCES workspaces.h workspaces.cpp
  IMPORTS Lumen QtQuick.Dialogs)
target_compile_definitions(lumenlibraryui PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_include_directories(lumenlibraryui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lumenlibraryui PUBLIC lumenapp Qt6::QuickDialogs2)

# Offscreen smoke tests, one per workspace. Until the api/ lanes land (lumenapi still headers only)
# the test links tests/ui_library_api.cpp, a small stand-in for those functions.
add_executable(test_ui_library ${PROJECT_SOURCE_DIR}/tests/test_ui_library.cpp)
get_target_property(apitype lumenapi TYPE)
if(apitype STREQUAL "INTERFACE_LIBRARY")
  target_sources(test_ui_library PRIVATE ${PROJECT_SOURCE_DIR}/tests/ui_library_api.cpp)
endif()
target_link_libraries(test_ui_library PRIVATE lumenlibraryui lumenlibraryuiplugin lumenappplugin)
target_include_directories(test_ui_library PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_compile_definitions(test_ui_library PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
foreach(ws library recipes deliver)
  add_test(NAME ui_${ws} COMMAND test_ui_library ${ws} WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
  set_tests_properties(ui_${ws} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endforeach()
