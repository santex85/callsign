# Единственное место, где части соединяются друг с другом.
add_library(callsign_app STATIC src/assemble.cpp)
target_include_directories(callsign_app PUBLIC include)
target_link_libraries(callsign_app PUBLIC callsign_loop PRIVATE callsign_options)
foreach(part IN LISTS CALLSIGN_PARTS)
  target_link_libraries(callsign_app PRIVATE callsign_${part}_stub)
  if(TARGET callsign_${part})
    target_link_libraries(callsign_app PRIVATE callsign_${part})
  endif()
endforeach()

add_executable(callsign_battle src/main.cpp)
target_link_libraries(callsign_battle PRIVATE callsign_app callsign_options)
