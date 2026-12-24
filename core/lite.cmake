# lumencore_lite: the render pipeline (Graph, films, crystal engine) on the CPU, without OpenImageIO,
# OpenColorIO, LittleCMS, OpenSSL or JSON. The phone app links it (mobile/modules/lumen-core); the
# desktop build compiles it for tests/test_develop.cpp, which holds it to the full core's output.
set(lite_sources image settings film graph lut tone colour optics resample grain pil frames temporal tube
  damage print film/gold film/silver film/glow film/crystal)
list(TRANSFORM lite_sources PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
list(TRANSFORM lite_sources APPEND .cpp)
add_library(lumencore_lite STATIC ${lite_sources} ${CMAKE_CURRENT_LIST_DIR}/develop.cpp ${CMAKE_CURRENT_LIST_DIR}/dng.cpp)
target_include_directories(lumencore_lite PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_compile_definitions(lumencore_lite PUBLIC LUMEN_LITE)
target_compile_features(lumencore_lite PUBLIC cxx_std_20)
set_target_properties(lumencore_lite PROPERTIES POSITION_INDEPENDENT_CODE ON)
