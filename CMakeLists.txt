cmake_minimum_required(VERSION 3.21)
project(Origami VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Gui Qml Quick QuickControls2 Svg)
qt_standard_project_setup(REQUIRES 6.5)

add_subdirectory(app)
