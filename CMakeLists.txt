cmake_minimum_required(VERSION 3.16)
project(CrowdNavigation VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(CROWD_NATIVE "Koristi -march=native" ON)
option(CROWD_OPENMP "Linkaj OpenMP (za kasnije faze)" ON)
option(CROWD_REQUIRE_OPENMP "Zahtijevaj OpenMP podrsku" OFF)

add_library(crowd STATIC
  src/scenario.cpp
  src/grid.cpp
  src/metrics.cpp
  src/orca.cpp
  src/sim.cpp
  src/map.cpp
  src/navfield.cpp
)
target_include_directories(crowd PUBLIC include)
target_compile_options(crowd PUBLIC -Wall -Wextra -Wpedantic)
target_compile_options(crowd PUBLIC $<$<CONFIG:Release>:-O3>)
if(CROWD_NATIVE)
  target_compile_options(crowd PUBLIC -march=native)
endif()
# EXP-014/015: `#pragma omp simd` radi i u buildu bez OpenMP niti.
target_compile_options(crowd PUBLIC -fopenmp-simd)

if(CROWD_REQUIRE_OPENMP)
  find_package(OpenMP REQUIRED COMPONENTS CXX)
  target_link_libraries(crowd PUBLIC OpenMP::OpenMP_CXX)
elseif(CROWD_OPENMP)
  find_package(OpenMP COMPONENTS CXX)
  if(OpenMP_CXX_FOUND)
    target_link_libraries(crowd PUBLIC OpenMP::OpenMP_CXX)
  endif()
endif()

add_executable(crowd_bench src/main.cpp)
target_link_libraries(crowd_bench PRIVATE crowd)
target_compile_definitions(crowd_bench PRIVATE
  CROWD_COMPILER_ID="${CMAKE_CXX_COMPILER_ID}"
  CROWD_COMPILER_VERSION="${CMAKE_CXX_COMPILER_VERSION}"
  CROWD_BUILD_TYPE="$<CONFIG>"
)

enable_testing()

add_executable(test_grid tests/test_grid.cpp)
target_link_libraries(test_grid PRIVATE crowd)
add_test(NAME grid_vs_bruteforce COMMAND test_grid)

add_executable(test_sim tests/test_sim.cpp)
target_link_libraries(test_sim PRIVATE crowd)
add_test(NAME sim_neighbors COMMAND test_sim)

add_executable(test_orca tests/test_orca.cpp)
target_link_libraries(test_orca PRIVATE crowd)
add_test(NAME orca_velocity COMMAND test_orca)

add_executable(test_validation tests/test_validation.cpp)
target_link_libraries(test_validation PRIVATE crowd)
add_test(NAME orca_validation COMMAND test_validation)

add_executable(test_sim_validation tests/test_sim_validation.cpp)
target_link_libraries(test_sim_validation PRIVATE crowd)
add_test(NAME sim_validation COMMAND test_sim_validation)

add_executable(test_map tests/test_map.cpp)
target_link_libraries(test_map PRIVATE crowd)
add_test(NAME map_parsing COMMAND test_map)

add_executable(test_polymap tests/test_polymap.cpp)
target_link_libraries(test_polymap PRIVATE crowd)
add_test(NAME polymap_raster COMMAND test_polymap)

add_executable(test_navfield tests/test_navfield.cpp)
target_link_libraries(test_navfield PRIVATE crowd)
target_compile_definitions(test_navfield PRIVATE CROWD_MAPS_DIR="${CMAKE_SOURCE_DIR}/maps")
add_test(NAME navfield_blocks COMMAND test_navfield)

add_executable(test_parallel tests/test_parallel.cpp)
target_link_libraries(test_parallel PRIVATE crowd)
target_compile_definitions(test_parallel PRIVATE CROWD_MAPS_DIR="${CMAKE_SOURCE_DIR}/maps")
add_test(NAME parallel_bit_identical COMMAND test_parallel)

option(CROWD_VIZ "Gradi vizualizator (raylib)" ON)
if(CROWD_VIZ)
  include(FetchContent)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BUILD_GAMES    OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(raylib)

  add_executable(crowd_viz src/viz_main.cpp src/viz_editor.cpp src/viz_maps.cpp src/viz_icon.cpp)
  target_link_libraries(crowd_viz PRIVATE crowd raylib)

  # 3D prikaz iste simulacije (prototip)
  add_executable(crowd_viz3d src/viz3d_main.cpp src/viz_icon.cpp)
  target_link_libraries(crowd_viz3d PRIVATE crowd raylib)
endif()

target_compile_options(crowd PRIVATE -g)
target_compile_options(crowd_bench PRIVATE -g)