cmake_minimum_required(VERSION 3.20)
project(FanGrilleCFD VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Concurrent)
find_package(OpenMP REQUIRED)

add_executable(fan-grille-cfd
    src/main.cpp
    src/main_window.hpp
    src/main_window.cpp
    src/stl_voxelizer.hpp
    src/stl_voxelizer.cpp
    src/lbm_solver.hpp
    src/lbm_solver.cpp
    src/fan_curve.hpp
    src/fan_curve.cpp
    src/pq_chart_widget.hpp
    src/pq_chart_widget.cpp
    src/slice_view_widget.hpp
    src/slice_view_widget.cpp
)

target_compile_options(fan-grille-cfd PRIVATE
    $<$<CONFIG:Release>:-O3 -march=native -ffp-contract=off>
    -Wall -Wextra -Wno-unused-parameter
)

target_link_libraries(fan-grille-cfd PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Concurrent
    OpenMP::OpenMP_CXX
    ${CMAKE_DL_LIBS}
)

install(TARGETS fan-grille-cfd RUNTIME DESTINATION bin)
install(FILES fan-grille-cfd.desktop DESTINATION share/applications)
