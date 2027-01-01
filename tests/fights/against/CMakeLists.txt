# Сборка этой программы счёта с ядром другой версии. Бой и правила счёта берём отсюда, ядро и числа оттуда,
# поэтому обе версии играют одно и то же. Зовёт tests/fights/compare.sh.
cmake_minimum_required(VERSION 3.24...3.29)
project(callsign_fights_against LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CALLSIGN_VERSION_DIR "" CACHE PATH "Папка с исходниками другой версии")
add_subdirectory(${CALLSIGN_VERSION_DIR} version EXCLUDE_FROM_ALL)
find_package(Threads REQUIRED)

get_filename_component(here ${CMAKE_CURRENT_SOURCE_DIR}/../../.. ABSOLUTE)
add_executable(callsign_fights_against
  ${here}/tests/fights/tool/main.cpp ${here}/tests/fights/fights.cpp ${here}/tests/fights/table.cpp ${here}/viewer/live/setups.cpp)
target_include_directories(callsign_fights_against PRIVATE ${here}/tests/fights ${here}/viewer/live)
target_link_libraries(callsign_fights_against PRIVATE callsign_app callsign_scale callsign_terrain Threads::Threads callsign_options)
