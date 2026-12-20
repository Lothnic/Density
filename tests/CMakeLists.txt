foreach(name core defaults native luts tone colour optics grain frames graph gold crystal crystal_vk crystal_consistency print)
  add_executable(test_${name} test_${name}.cpp)
  target_link_libraries(test_${name} PRIVATE lumencore2)
  add_test(NAME ${name} COMMAND test_${name} WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endforeach()
target_link_libraries(test_luts PRIVATE nlohmann_json::nlohmann_json)
add_executable(test_crystal_c test_crystal_c.cpp)
target_link_libraries(test_crystal_c PRIVATE lumencrystal)
add_test(NAME crystal_c COMMAND test_crystal_c WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
# api/ contracts compile together and their inline parts behave.
add_executable(test_api test_api.cpp)
target_link_libraries(test_api PRIVATE lumenapi)
add_test(NAME api COMMAND test_api WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
add_test(NAME cli_version COMMAND lumen-cli --version)
set_tests_properties(cli_version PROPERTIES PASS_REGULAR_EXPRESSION "^lumen-cli ${PROJECT_VERSION}")
# Install rules: an installed lumen-cli finds the stock tables beside itself (dataDir) and renders.
add_test(NAME install COMMAND sh -c "rm -rf stage && ${CMAKE_COMMAND} --install . --prefix stage >/dev/null && \
test \"$(env -u LUMEN_DATA_DIR stage/bin/lumen-cli --data-dir)\" = \"$(pwd -P)/stage/share/lumendesk\" && \
env -u LUMEN_DATA_DIR stage/bin/lumen-cli render ${PROJECT_SOURCE_DIR}/Test_chart.png stage/render.png Stock=GOLD_200 Grain=32 Physical=1 Halation=18 && \
test -s stage/render.png && test -f stage/share/lumendesk/recipes/Golden_Summer.lrecipe"
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
