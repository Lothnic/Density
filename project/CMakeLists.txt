# api/project.h and api/keyframes.h (1.0 projects.py, keyframes.py, main.Desk load/save/undo).
find_package(OpenSSL REQUIRED)
add_library(lumenproject STATIC project.cpp keyframes.cpp)
target_include_directories(lumenproject PUBLIC ${PROJECT_SOURCE_DIR}/api)
target_link_libraries(lumenproject PUBLIC lumencore2 nlohmann_json::nlohmann_json PRIVATE OpenSSL::Crypto)
