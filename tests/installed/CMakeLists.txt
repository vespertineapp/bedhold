# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(Player LANGUAGES CXX)
find_package(Bedhold CONFIG REQUIRED)
add_executable(player ../../examples/playhead.cpp)
target_compile_features(player PRIVATE cxx_std_11)
target_link_libraries(player PRIVATE Bedhold::bedhold)
