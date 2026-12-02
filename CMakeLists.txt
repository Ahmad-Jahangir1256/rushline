cmake_minimum_required(VERSION 3.16)
project(Rushline CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Simulation core: plain C++, no dependencies.
add_library(rl_sim src/sim.cpp)
target_include_directories(rl_sim PUBLIC src)

# Headless sanity test: `ctest` or ./sim_test
add_executable(sim_test src/sim_test.cpp)
target_link_libraries(sim_test PRIVATE rl_sim)
enable_testing()
add_test(NAME sim COMMAND sim_test)

# SFML front end (needs: sudo apt-get install libsfml-dev).
find_package(SFML 2.5 COMPONENTS graphics window system)
if(SFML_FOUND)
  add_executable(rushline src/main.cpp)
  target_link_libraries(rushline PRIVATE rl_sim sfml-graphics sfml-window sfml-system)
  add_custom_command(TARGET rushline POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:rushline>/assets)
else()
  message(WARNING "SFML not found - building only the headless sim_test. Install libsfml-dev to build the game.")
endif()
