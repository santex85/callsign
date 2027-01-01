add_library(callsign_loop STATIC src/battle.cpp src/turns.cpp src/workers.cpp)
target_include_directories(callsign_loop PUBLIC include)
target_include_directories(callsign_loop SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/bs_thread_pool)
target_link_libraries(callsign_loop PUBLIC callsign_contracts PRIVATE callsign_options Threads::Threads)
