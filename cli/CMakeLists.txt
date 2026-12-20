add_executable(lumen-cli main.cpp)
target_compile_definitions(lumen-cli PRIVATE LUMEN_VERSION="${PROJECT_VERSION}")
target_link_libraries(lumen-cli PRIVATE lumenapi)
