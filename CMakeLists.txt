cmake_minimum_required(VERSION 3.21)
project(Origami VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The app is C++ only: Qt Widgets, every control drawn by hand. No QML.
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network Svg DBus Test)

enable_testing()
add_subdirectory(app)
add_subdirectory(shell)
