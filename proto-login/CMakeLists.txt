cmake_minimum_required(VERSION 3.21)
project(proto-login LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(proto-login
  src/main.cpp
  src/logindialog.cpp
  src/logindialog.h
  src/anchors.h
)
target_link_libraries(proto-login PRIVATE Qt6::Widgets)
