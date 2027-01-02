# Просмотрщик: превращает запись боя в страницу, которую открывает любой браузер.
# Бой читает только через open_record из callsign_journal.

# Страница лежит обычными файлами в page/, а в программу попадает байтами: рядом с ней ничего носить не надо.
function(callsign_embed output header namespace folder)
  set(code "#include \"${header}\"\nnamespace ${namespace} {\n")
  foreach(file ${ARGN})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${folder}/${file})
    file(READ ${folder}/${file} hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
    string(REPLACE "." "_" name ${file})
    string(APPEND code "static constexpr unsigned char ${name}_bytes[] = {${hex}};\n"
      "std::string_view ${name}() { return {reinterpret_cast<const char*>(${name}_bytes), sizeof(${name}_bytes)}; }\n")
  endforeach()
  string(APPEND code "}\n")
  file(CONFIGURE OUTPUT ${output} CONTENT "${code}" @ONLY)
endfunction()
set(page_bytes ${CMAKE_CURRENT_BINARY_DIR}/page_files.cpp)
callsign_embed(${page_bytes} page_files.hpp callsign::viewer page page.html page.css battle.js view.js)

add_library(callsign_viewer STATIC src/collect.cpp src/words.cpp src/write_page.cpp ${page_bytes})
target_include_directories(callsign_viewer PUBLIC include PRIVATE src)
target_link_libraries(callsign_viewer PUBLIC callsign_journal PRIVATE callsign_options)

add_executable(callsign_view src/main.cpp)
target_link_libraries(callsign_view PRIVATE callsign_viewer callsign_options)

# Живой бой: считает и тут же показывает в браузере. Расстановку большого боя берёт у замера, tests/scale.
set(start_bytes ${CMAKE_CURRENT_BINARY_DIR}/start_page.cpp)
callsign_embed(${start_bytes} start_page.hpp callsign::live live start.html)
add_library(callsign_live_battle STATIC live/room.cpp live/setups.cpp live/after_battle.cpp live/server.cpp ${start_bytes})
target_include_directories(callsign_live_battle PUBLIC live)
target_link_libraries(callsign_live_battle
  PUBLIC callsign_viewer callsign_app PRIVATE callsign_scale callsign_terrain Threads::Threads callsign_options)

add_executable(callsign_live live/main.cpp)
target_link_libraries(callsign_live PRIVATE callsign_live_battle callsign_options)

# Учебный бой по расписанию. К просмотрщику не относится, только даёт ему запись.
add_library(callsign_sample_battle STATIC sample/sample_battle.cpp sample/sample_parts.cpp)
target_include_directories(callsign_sample_battle PUBLIC sample)
target_link_libraries(callsign_sample_battle
  PRIVATE callsign_loop callsign_journal callsign_data callsign_terrain callsign_navigation_stub callsign_options)

add_executable(callsign_record_sample sample/main.cpp)
target_link_libraries(callsign_record_sample PRIVATE callsign_sample_battle callsign_journal callsign_options)

callsign_add_tests(viewer LINK callsign_sample_battle callsign_live_battle callsign_loop)

# Страница считает на JavaScript, её проверяет Node. Это не обязательная программа: без неё проверка не создаётся.
find_program(CALLSIGN_NODE node)
if(CALLSIGN_NODE)
  add_dependencies(callsign_viewer_tests callsign_record_sample callsign_view callsign_live)  # чтобы ./check.sh viewer собрал и то, что проверяет страница
  add_test(NAME viewer_page COMMAND ${CALLSIGN_NODE} ${PROJECT_SOURCE_DIR}/tests/viewer/page_test.mjs
    $<TARGET_FILE:callsign_record_sample> $<TARGET_FILE:callsign_view> ${PROJECT_SOURCE_DIR}/data)
  add_test(NAME viewer_live COMMAND ${CALLSIGN_NODE} ${PROJECT_SOURCE_DIR}/tests/viewer/live_test.mjs
    $<TARGET_FILE:callsign_live> $<TARGET_FILE:callsign_view> ${PROJECT_SOURCE_DIR}/data)
  add_test(NAME viewer_order COMMAND ${CALLSIGN_NODE} ${PROJECT_SOURCE_DIR}/tests/viewer/order_test.mjs
    $<TARGET_FILE:callsign_live> ${PROJECT_SOURCE_DIR}/data)
else()
  message(STATUS "Node не найден: проверки страницы viewer_page, viewer_live и viewer_order пропущены")
endif()
