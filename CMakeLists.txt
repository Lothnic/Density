# Lumen Desk (C++20). The 1.0 Python app it was ported from is at tag v1.0.0.
cmake_minimum_required(VERSION 3.24)
project(lumendesk2 VERSION 0.2.15 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
option(LUMEN_VULKAN "Build Vulkan compute" ON)
# Density's interface is a Godot project; its library (godot/bridge/README.md) takes in everything below.
option(DENSITY_APP "Build Density's bridge to Godot" OFF)
if(DENSITY_APP)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  add_compile_options($<$<CXX_COMPILER_ID:GNU,Clang>:-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.>)   # no folders of the builder's in the app
endif()
option(LUMEN_DESK "Build Lumen Desk's libraries, programs and tests too, which need FFmpeg" ON)

# nlohmann-json and SQLite: the system package when present, else fetched (pinned).
include(FetchContent)
find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
  FetchContent_MakeAvailable(json)
endif()
find_package(SQLite3 QUIET)
if(NOT SQLite3_FOUND)
  FetchContent_Declare(sqlite URL https://www.sqlite.org/2024/sqlite-amalgamation-3460100.zip
    URL_HASH SHA256=77823cb110929c2bcb0f5d48e4833b5c59a8a6e40cdea3936b99e199dbbe5784)
  FetchContent_MakeAvailable(sqlite)
  add_library(sqlite3 STATIC ${sqlite_SOURCE_DIR}/sqlite3.c)
  target_include_directories(sqlite3 PUBLIC ${sqlite_SOURCE_DIR})
  target_link_libraries(sqlite3 PRIVATE ${CMAKE_DL_LIBS})
  add_library(SQLite::SQLite3 ALIAS sqlite3)
endif()

enable_testing()
add_subdirectory(core)

if(LUMEN_DESK)
# api/: the lane contracts (docs/2.0.md "Lanes"). Headers only until a lane adds its sources.
add_library(lumenapi INTERFACE)
target_include_directories(lumenapi INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/api)
target_link_libraries(lumenapi INTERFACE lumencore2 nlohmann_json::nlohmann_json SQLite::SQLite3)
add_subdirectory(project)
target_link_libraries(lumenapi INTERFACE lumenproject)
# Formats lane: formats.h and stocks_user.h (formats.cpp), recipes.h (recipes.cpp).
find_package(OpenSSL REQUIRED)
add_library(lumenformats STATIC api/formats.cpp api/recipes.cpp)
target_include_directories(lumenformats PUBLIC api)
target_link_libraries(lumenformats PUBLIC lumencore2 nlohmann_json::nlohmann_json PRIVATE OpenSSL::Crypto)
target_link_libraries(lumenapi INTERFACE lumenformats)

# api/library.h (1.0 library.py).
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
add_library(lumenlibrary STATIC api/library.cpp)
target_include_directories(lumenlibrary PUBLIC api)
target_link_libraries(lumenlibrary PUBLIC lumencore2 PRIVATE Threads::Threads lumenproject nlohmann_json::nlohmann_json SQLite::SQLite3 OpenSSL::Crypto lumenmedia)
target_link_libraries(lumenapi INTERFACE lumenlibrary)

# export lane: stills, sequences and movies (FFmpeg libraries through pkg-config).
pkg_check_modules(EXPORTAV REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil libswscale libswresample libwebpmux libwebp)
add_library(lumenexport STATIC api/export.cpp)
target_include_directories(lumenexport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/api)
target_link_libraries(lumenexport PUBLIC lumencore2 lumenmedia lumenproject PkgConfig::EXPORTAV PRIVATE Threads::Threads $<TARGET_NAME_IF_EXISTS:OpenMP::OpenMP_CXX>)
target_link_libraries(lumenapi INTERFACE lumenexport)

# Scheduler lane: Renderer (api/scheduler.h).
find_package(Threads REQUIRED)
add_library(lumenscheduler STATIC api/scheduler.cpp)
target_include_directories(lumenscheduler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/api)
target_link_libraries(lumenscheduler PUBLIC lumencore2 lumenexport Threads::Threads)
target_link_libraries(lumenapi INTERFACE lumenscheduler)

# Microscope (api/microscope.h) on the crystal engine.
add_library(lumenmicroscope STATIC api/microscope.cpp)
target_include_directories(lumenmicroscope PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/api)
target_link_libraries(lumenmicroscope PUBLIC lumencore2)
target_link_libraries(lumenapi INTERFACE lumenmicroscope)

add_subdirectory(cli)

# Install layout (Linux AppImage, Windows zip): bin/, and share/lumendesk/ with what shareDir() reads.
# Legacy Lumen Desk packages use project() above. Density uses godot/project.godot.
include(GNUInstallDirs)
install(TARGETS lumen-cli)
install(FILES Gold200_Physical_Preview.cube Portrait160.cube Night500T.cube Slide100.cube MonoFine100.cube
              MonoCine250.cube Expired400.cube Reel8.cube
              Portrait400.cube Portrait800.cube Studio160.cube Consumer400.cube Day250D.cube Night800T.cube
              Cross250.cube SlideSoft100.cube SlideDaily100.cube SlideVivid100.cube SlideCool100.cube
              SlideHeritage64.cube Instant640.cube Mono125.cube Mono400.cube MonoPress400.cube Test_chart.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/lumendesk)
install(DIRECTORY recipes/ DESTINATION ${CMAKE_INSTALL_DATADIR}/lumendesk/recipes FILES_MATCHING PATTERN "*.lrecipe")
add_subdirectory(tests)

# QML app: on when Qt 6 Quick is found (pass -DCMAKE_PREFIX_PATH=<Qt>/gcc_64).
find_package(Qt6 6.8 QUIET COMPONENTS Quick)
option(LUMEN_APP "Build the QML app" ${Qt6_FOUND})
if(LUMEN_APP)
  add_subdirectory(app)
endif()

# Crystal engine calibration tool (docs/crystal.md); not a test.
add_executable(crystal_fit tools/crystal_fit.cpp)
target_link_libraries(crystal_fit PRIVATE lumencore2)
find_package(OpenMP QUIET)
if(OpenMP_CXX_FOUND)
  target_link_libraries(crystal_fit PRIVATE OpenMP::OpenMP_CXX)
endif()
# Performance bench (docs/performance.md); not a test.
add_executable(bench tools/bench.cpp)
target_link_libraries(bench PRIVATE lumenapi)

# api/media.h (media lane): stills (OpenImageIO), camera RAW (LibRaw), video and audio (FFmpeg).
find_package(PkgConfig REQUIRED)
pkg_check_modules(MEDIA REQUIRED IMPORTED_TARGET libavformat libavcodec libavfilter libavutil libraw_r)
add_library(lumenmedia STATIC api/media.cpp)
target_include_directories(lumenmedia PUBLIC api)
find_package(JPEG REQUIRED)  # reduced-size decode for thumbnails; OpenImageIO already needs it
find_package(OpenMP)
target_link_libraries(lumenmedia PUBLIC lumencore2 PRIVATE PkgConfig::MEDIA JPEG::JPEG $<TARGET_NAME_IF_EXISTS:OpenMP::OpenMP_CXX>)
target_link_libraries(lumenapi INTERFACE lumenmedia)
add_executable(test_media tests/test_media.cpp)
target_link_libraries(test_media PRIVATE lumenmedia nlohmann_json::nlohmann_json)
add_test(NAME media COMMAND test_media WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endif()

# Density: the darkroom (latent/README.md).
add_subdirectory(latent)
# The Linux desktop app carries its renderer. It is built with Clang even in a GCC build: its pixels were checked that way.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
  find_program(DENSITY_MAKE NAMES gmake make)
  if(DENSITY_APP AND NOT DENSITY_MAKE)
    message(FATAL_ERROR "Building Density requires GNU Make 4.3 or newer for the renderer")
  endif()
  if(DENSITY_MAKE)
    add_custom_target(density-engine
      COMMAND "${DENSITY_MAKE}" -C "${CMAKE_CURRENT_SOURCE_DIR}/engine/native" -j2
      USES_TERMINAL VERBATIM)
  endif()
endif()
if(DENSITY_APP)
  add_subdirectory(godot/bridge)
endif()
