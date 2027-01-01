# Замер отделён от проверок: ./check.sh запускает только короткие проверки, долгий замер идёт через tests/scale/measure.sh.
add_library(callsign_scale STATIC big_battle.cpp timed_parts.cpp measure.cpp)
target_include_directories(callsign_scale PUBLIC .)
target_link_libraries(callsign_scale PUBLIC callsign_app PRIVATE callsign_terrain callsign_options)

add_executable(callsign_measure tool/main.cpp)
target_link_libraries(callsign_measure PRIVATE callsign_scale callsign_options)

# callsign_add_tests берёт все файлы папки вместе с tool/main.cpp, поэтому здесь цель записана вручную.
add_executable(callsign_scale_tests scale_test.cpp)
target_link_libraries(callsign_scale_tests PRIVATE callsign_scale callsign_terrain callsign_test_main callsign_options)
target_compile_definitions(callsign_scale_tests PRIVATE CALLSIGN_DATA_DIR="${PROJECT_SOURCE_DIR}/data")
add_test(NAME scale COMMAND callsign_scale_tests)
