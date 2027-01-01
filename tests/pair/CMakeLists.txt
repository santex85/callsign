# Местность и манекены общие со сценариями, поэтому scene.cpp берётся оттуда.
add_library(callsign_pair STATIC pair.cpp ../scenarios/scene.cpp)
target_include_directories(callsign_pair PUBLIC .)
target_link_libraries(callsign_pair PUBLIC callsign_app callsign_journal PRIVATE callsign_data callsign_options)
target_compile_definitions(callsign_pair PRIVATE CALLSIGN_DATA_DIR="${PROJECT_SOURCE_DIR}/data")

add_executable(callsign_pair_record tool/main.cpp)
target_link_libraries(callsign_pair_record PRIVATE callsign_pair callsign_options)

# callsign_add_tests берёт все файлы папки вместе с tool/main.cpp, поэтому здесь цель записана вручную.
add_executable(callsign_pair_tests pair_test.cpp)
target_link_libraries(callsign_pair_tests PRIVATE callsign_pair callsign_test_main callsign_options)
add_test(NAME pair COMMAND callsign_pair_tests)
