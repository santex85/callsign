# Долгий счёт идёт через tests/fights/compare.sh, ./check.sh запускает только короткие проверки.
# Расстановка общая с живым боем, viewer/live.
add_library(callsign_fights_lib STATIC fights.cpp table.cpp)
target_include_directories(callsign_fights_lib PUBLIC .)
target_link_libraries(callsign_fights_lib PUBLIC callsign_contracts PRIVATE callsign_app callsign_live_battle Threads::Threads callsign_options)

add_executable(callsign_fights tool/main.cpp)
target_link_libraries(callsign_fights PRIVATE callsign_fights_lib callsign_options)

# callsign_add_tests берёт все файлы папки вместе с tool/main.cpp, поэтому здесь цель записана вручную.
add_executable(callsign_fights_tests fights_test.cpp)
target_link_libraries(callsign_fights_tests PRIVATE callsign_fights_lib callsign_test_main callsign_options)
add_test(NAME fights COMMAND callsign_fights_tests)
