# Density's bridge: latent::Darkroom as the Godot class Darkroom, in godot/bin/ (README.md).
include(FetchContent)
set(GODOTCPP_API_VERSION 4.8 CACHE STRING "The Godot that Density runs in")
set(GODOTCPP_BUILD_PROFILE ${CMAKE_CURRENT_SOURCE_DIR}/profile.json CACHE PATH "The engine classes the bridge uses")
set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "Its warnings are not ours")
# OpenImageIO and others bring the shared libstdc++ along, and their exceptions have to be ours.
set(GODOTCPP_USE_STATIC_CPP OFF CACHE BOOL "Link libgcc and libstdc++ statically")
if(MSVC)
  set(GODOTCPP_DISABLE_EXCEPTIONS OFF CACHE BOOL "On this compiler the setting reaches the code that uses godot-cpp")
endif()
# 10.0.1-stable is this commit.
FetchContent_Declare(godot-cpp URL https://github.com/godotengine/godot-cpp/archive/7d69bf214ce5f4bd2a75ce9047f606bdd536e679.tar.gz
  URL_HASH SHA256=a342b531be78c49af85cbec33103c908821fb12bfff940e80bb4ea1cd57579a0)
FetchContent_MakeAvailable(godot-cpp)

find_package(JPEG REQUIRED)
find_package(Threads REQUIRED)
add_library(density_bridge SHARED bridge.cpp thumbnail.cpp)
target_link_libraries(density_bridge PRIVATE godot-cpp latent_darkroom JPEG::JPEG $<TARGET_NAME_IF_EXISTS:OpenMP::OpenMP_CXX>)
target_compile_options(density_bridge PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set(app ${PROJECT_SOURCE_DIR}/godot)
set(DENSITY_BIN ${app}/bin CACHE PATH "Where the library goes")
if(TARGET density-engine)
  add_custom_target(density_renderer
    COMMAND ${CMAKE_COMMAND} -E make_directory "${DENSITY_BIN}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${PROJECT_SOURCE_DIR}/engine/build/native/density-engine" "${DENSITY_BIN}/density-engine"
    DEPENDS density-engine VERBATIM)
  add_dependencies(density_bridge density_renderer)
endif()
set_target_properties(density_bridge PROPERTIES OUTPUT_NAME density CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
  LIBRARY_OUTPUT_DIRECTORY $<1:${DENSITY_BIN}> RUNTIME_OUTPUT_DIRECTORY $<1:${DENSITY_BIN}>)
if(WIN32)
  set_target_properties(density_bridge PROPERTIES PREFIX "")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL Linux)
  # Only the entry is seen from outside: nothing of ours can meet what Godot carries inside. And the library stays loaded
  # until the program ends, because Godot lets go of it while OpenMP's and OpenImageIO's threads are still there.
  target_link_options(density_bridge PRIVATE -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map -Wl,-z,nodelete)
  set_target_properties(density_bridge PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/exports.map)
endif()

# The queue by itself, and the whole in Godot when -DGODOT= names one.
add_executable(density_lanes test_lanes.cpp)
target_link_libraries(density_lanes PRIVATE Threads::Threads)
add_test(NAME density_lanes COMMAND density_lanes)
set(GODOT "" CACHE FILEPATH "Godot 4.8, for the test of the bridge")
if(GODOT)
  add_test(NAME density_bridge COMMAND ${GODOT} --headless --path ${app} --script res://tests/bridge.gd)
  if(TARGET density_renderer)
    add_test(NAME density_renderer COMMAND ${CMAKE_COMMAND} -E env --unset=DENSITY_GUEST
      "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/clean" "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/clean"
      "XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/clean"
      ${GODOT} --headless --path ${app} --script res://tests/bridge.gd -- --check-renderer)
    set_tests_properties(density_renderer PROPERTIES TIMEOUT 30)
  endif()
  # Godot keeps its logs and settings in the home folder.
  set_tests_properties(density_bridge PROPERTIES TIMEOUT 300 ENVIRONMENT
    "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/home;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/home;XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/home")
endif()
