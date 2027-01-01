# Верхняя граница включает CMP0156: новый CMake сам убирает повторы библиотек, на которые ругается компоновщик Mac.
cmake_minimum_required(VERSION 3.24...3.29)
project(callsign LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Вид сборки" FORCE)
endif()

set(CALLSIGN_SANITIZE "" CACHE STRING "Проверка памяти или потоков: address,undefined или thread")
option(CALLSIGN_WERROR "Считать предупреждения ошибками" ON)

find_package(Threads REQUIRED)
enable_testing()

include(cmake/callsign.cmake)
add_subdirectory(core)
add_subdirectory(viewer)
add_subdirectory(unreal/bridge)
add_subdirectory(tests)
