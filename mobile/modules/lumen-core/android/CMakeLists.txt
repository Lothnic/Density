# liblumencore: Lumen Desk's render core (repo core/, CPU path) behind lumen_jni.cpp.
cmake_minimum_required(VERSION 3.22)
project(lumencore LANGUAGES CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../../core/lite.cmake)
# Optimised in debug builds too: at -O0 a photo takes minutes. No fused multiply-adds, so pixels match
# the desktop's. OpenMP is linked in: Android has no system libomp.
target_compile_options(lumencore_lite PUBLIC -O3 -ffp-contract=off -fopenmp -static-openmp)
target_link_options(lumencore_lite PUBLIC -fopenmp -static-openmp)
if(LUMEN_DEVELOP_TEST)  # the desktop's parity test as an ARM program: mobile/modules/lumen-core/check_arm.sh
  add_executable(test_develop ${CMAKE_CURRENT_SOURCE_DIR}/../../../../tests/test_develop.cpp)
  target_link_options(test_develop PRIVATE --target=aarch64-none-linux-android30)  # API 26's static start-up code misaligns TLS
  target_link_libraries(test_develop PRIVATE lumencore_lite -static -Wl,-u,dlopen,-u,dlsym,-u,dlclose,-u,dlerror dl)
  add_executable(phonebench ${CMAKE_CURRENT_SOURCE_DIR}/../../../../tools/phonebench.cpp)
  target_link_libraries(phonebench PRIVATE lumencore_lite)
endif()
add_library(lumencore SHARED src/main/cpp/lumen_jni.cpp)
target_link_libraries(lumencore PRIVATE lumencore_lite jnigraphics)
target_link_options(lumencore PRIVATE -Wl,--exclude-libs,ALL)  # its own C++ runtime stays private
