add_library(lumencore2 STATIC image.cpp settings.cpp film.cpp graph.cpp lut.cpp tone.cpp colour.cpp optics.cpp resample.cpp grain.cpp
  pil.cpp frames.cpp temporal.cpp tube.cpp damage.cpp
  film/gold.cpp film/crystal.cpp)
target_include_directories(lumencore2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(OpenMP)
# lut.cpp: Hald images, ICC descriptions, user profile metadata and digests (OpenSSL, zlib).
# colour.cpp: OpenColorIO transforms, LittleCMS profiles, OpenImageIO still embedding.
find_package(OpenSSL REQUIRED)
find_package(nlohmann_json REQUIRED)
find_package(PkgConfig REQUIRED)
# OpenImageIO through pkg-config: its CMake config demands the optional command-line tools.
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET OpenImageIO OpenColorIO lcms2 zlib)
target_link_libraries(lumencore2 PUBLIC PkgConfig::DEPS PRIVATE OpenSSL::Crypto nlohmann_json::nlohmann_json)
if(OpenMP_CXX_FOUND)
  target_link_libraries(lumencore2 PRIVATE OpenMP::OpenMP_CXX)
endif()
if(LUMEN_VULKAN)
  find_package(Vulkan REQUIRED)
  find_program(GLSLANG glslangValidator REQUIRED)
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shader.h
    COMMAND ${GLSLANG} -V --vn filmCode -o ${CMAKE_CURRENT_BINARY_DIR}/shader.h film.comp
    DEPENDS film.comp fields.inc pixel.inc WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  target_sources(lumencore2 PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/shader.h vulkan.cpp)
  target_include_directories(lumencore2 PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
  target_compile_definitions(lumencore2 PRIVATE WITH_VULKAN)
  target_link_libraries(lumencore2 PRIVATE Vulkan::Vulkan)
endif()
# Crystal engine C API for the 1.x bridge (core/crystal_c.h).
add_library(lumencrystal SHARED crystal_c.cpp film/crystal.cpp film/gold.cpp settings.cpp image.cpp)
target_include_directories(lumencrystal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
