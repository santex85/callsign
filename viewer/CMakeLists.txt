# Просмотрщик: превращает запись боя в страницу, которую открывает любой браузер.
# Бой читает только через open_record из callsign_journal.

# Страница лежит обычными файлами в page/, а в программу попадает байтами: рядом с ней ничего носить не надо.
set(page_bytes ${CMAKE_CURRENT_BINARY_DIR}/page_files.cpp)
set(page_code "#include \"page_files.hpp\"\nnamespace callsign::viewer {\n")
foreach(file page.html page.css battle.js view.js)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/page/${file})
  file(READ page/${file} hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
  string(REPLACE "." "_" name ${file})
  string(APPEND page_code "static constexpr unsigned char ${name}_bytes[] = {${hex}};\n"
    "std::string_view ${name}() { return {reinterpret_cast<const char*>(${name}_bytes), sizeof(${name}_bytes)}; }\n")
endforeach()
string(APPEND page_code "}\n")
file(CONFIGURE OUTPUT ${page_bytes} CONTENT "${page_code}" @ONLY)

add_library(callsign_viewer STATIC src/collect.cpp src/words.cpp src/write_page.cpp ${page_bytes})
target_include_directories(callsign_viewer PUBLIC include PRIVATE src)
target_link_libraries(callsign_viewer PUBLIC callsign_journal PRIVATE callsign_options)

add_executable(callsign_view src/main.cpp)
target_link_libraries(callsign_view PRIVATE callsign_viewer callsign_options)

# Учебный бой по расписанию. К просмотрщику не относится, только даёт ему запись.
add_library(callsign_sample_battle STATIC sample/sample_battle.cpp sample/sample_parts.cpp)
target_include_directories(callsign_sample_battle PUBLIC sample)
target_link_libraries(callsign_sample_battle
  PRIVATE callsign_loop callsign_journal callsign_data callsign_terrain callsign_navigation_stub callsign_options)

add_executable(callsign_record_sample sample/main.cpp)
target_link_libraries(callsign_record_sample PRIVATE callsign_sample_battle callsign_journal callsign_options)

callsign_add_tests(viewer LINK callsign_sample_battle callsign_loop)

# Страница считает на JavaScript, её проверяет Node. Это не обязательная программа: без неё проверка не создаётся.
find_program(CALLSIGN_NODE node)
if(CALLSIGN_NODE)
  add_dependencies(callsign_viewer_tests callsign_record_sample callsign_view)  # чтобы ./check.sh viewer собрал и то, что проверяет страница
  add_test(NAME viewer_page COMMAND ${CALLSIGN_NODE} ${PROJECT_SOURCE_DIR}/tests/viewer/page_test.mjs
    $<TARGET_FILE:callsign_record_sample> $<TARGET_FILE:callsign_view> ${PROJECT_SOURCE_DIR}/data)
else()
  message(STATUS "Node не найден: проверка страницы просмотрщика viewer_page пропущена")
endif()
