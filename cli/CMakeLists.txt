# lumencli: argument parsing, looks and grade checks (core only). lumenbatch: the batch runner,
# always compiled against api/, linked into lumen-cli only when every module it calls has an
# implementation in the tree (lanes merge one at a time). Override with -DLUMEN_CLI_BATCH=ON/OFF.
add_library(lumencli STATIC args.cpp)
target_include_directories(lumencli PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lumencli PUBLIC lumenapi)
add_library(lumenbatch OBJECT batch.cpp)
target_link_libraries(lumenbatch PRIVATE lumencli)
target_compile_definitions(lumenbatch PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

if(NOT DEFINED LUMEN_CLI_BATCH)
  # ponytail: looks for each definition by its return type in the tree's .cpp files; a link probe
  # cannot see targets of this project at configure time.
  file(GLOB_RECURSE sources RELATIVE ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/*.cpp)
  list(FILTER sources EXCLUDE REGEX "^(build|native|cli|tests|tools|app|_deps)/")
  set(text "")
  foreach(f IN LISTS sources)
    file(READ ${PROJECT_SOURCE_DIR}/${f} t)
    string(APPEND text "${t}")
  endforeach()
  set(LUMEN_CLI_BATCH ON)
  foreach(def "Project readProject\\(" "Settings resolveGrade\\(" "Recipe findRecipe\\(" "Settings applyRecipe\\("
              "> availableRecipes\\(" "MediaInfo probe\\(" "ExportResult exportMedia\\(" ">&? codecs\\("
              "bool stillAvailable\\(" "BackendChoice backendFromEnv\\(" "string deviceLabel\\(")
    if(NOT text MATCHES "${def}")
      set(LUMEN_CLI_BATCH OFF)
      string(REPLACE "\\" "" def "${def}")
      message(STATUS "lumen-cli batch: waiting for ${def}")
    endif()
  endforeach()
endif()
message(STATUS "lumen-cli batch: ${LUMEN_CLI_BATCH}")

add_executable(lumen-cli main.cpp)
target_compile_definitions(lumen-cli PRIVATE LUMEN_VERSION="${PROJECT_VERSION}")
target_link_libraries(lumen-cli PRIVATE lumencli)
if(LUMEN_CLI_BATCH)
  target_compile_definitions(lumen-cli PRIVATE LUMEN_CLI_BATCH)
  target_sources(lumen-cli PRIVATE $<TARGET_OBJECTS:lumenbatch>)
endif()

# Tests (sources in tests/ beside the other lanes').
add_executable(test_cli ${PROJECT_SOURCE_DIR}/tests/test_cli.cpp)
target_include_directories(test_cli PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(test_cli PRIVATE lumencli nlohmann_json::nlohmann_json)
add_test(NAME cli COMMAND test_cli WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
if(LUMEN_CLI_BATCH)
  add_executable(test_batch ${PROJECT_SOURCE_DIR}/tests/test_batch.cpp)
  target_include_directories(test_batch PRIVATE ${PROJECT_SOURCE_DIR}/tests)
  target_link_libraries(test_batch PRIVATE lumencli)
  target_compile_definitions(test_batch PRIVATE LUMEN_CLI="$<TARGET_FILE:lumen-cli>")
  add_test(NAME batch COMMAND test_batch WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endif()
