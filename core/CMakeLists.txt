add_library(lumencore2 STATIC image.cpp settings.cpp film.cpp graph.cpp lut.cpp tone.cpp colour.cpp optics.cpp resample.cpp grain.cpp
  pil.cpp frames.cpp temporal.cpp tube.cpp damage.cpp
  film/gold.cpp film/crystal.cpp print.cpp)
target_include_directories(lumencore2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# shareDir() falls back to the source tree when not installed.
target_compile_definitions(lumencore2 PRIVATE LUMEN_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
find_package(OpenMP)
# lut.cpp: Hald images, ICC descriptions, user profile metadata and digests (OpenSSL, zlib).
# colour.cpp: OpenColorIO transforms, LittleCMS profiles, OpenImageIO still embedding.
find_package(OpenSSL REQUIRED)
find_package(PkgConfig REQUIRED)
# OpenImageIO through pkg-config: its CMake config demands the optional command-line tools.
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET OpenImageIO OpenColorIO lcms2 zlib)
target_link_libraries(lumencore2 PUBLIC PkgConfig::DEPS PRIVATE OpenSSL::Crypto nlohmann_json::nlohmann_json)
if(OpenMP_CXX_FOUND)
  target_link_libraries(lumencore2 PRIVATE OpenMP::OpenMP_CXX)
endif()
# Crystal engine C API for the 1.x bridge (core/crystal_c.h).
add_library(lumencrystal SHARED crystal_c.cpp film/crystal.cpp film/gold.cpp tone.cpp settings.cpp image.cpp)
target_include_directories(lumencrystal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(LUMEN_VULKAN)
  find_package(Vulkan REQUIRED)
  find_program(GLSLANG glslangValidator REQUIRED)
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shader.h
    COMMAND ${GLSLANG} -V --vn filmCode -o ${CMAKE_CURRENT_BINARY_DIR}/shader.h film.comp
    DEPENDS film.comp fields.inc pixel.inc WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/crystal_shader.h
    COMMAND ${GLSLANG} -V --target-env vulkan1.2 --vn crystalCode -o ${CMAKE_CURRENT_BINARY_DIR}/crystal_shader.h film/crystal.comp
    DEPENDS film/crystal.comp film/crystal.inc WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  # One target owns the generated headers so the two libraries do not race to write them.
  add_custom_target(shaders DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/shader.h ${CMAKE_CURRENT_BINARY_DIR}/crystal_shader.h)
  foreach(lib lumencore2 lumencrystal)
    add_dependencies(${lib} shaders)
    target_sources(${lib} PRIVATE vulkan.cpp)
    target_include_directories(${lib} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    target_compile_definitions(${lib} PRIVATE WITH_VULKAN)
    target_link_libraries(${lib} PRIVATE Vulkan::Vulkan)
  endforeach()
endif()
