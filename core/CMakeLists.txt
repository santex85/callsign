set(CALLSIGN_PARTS
  terrain data ballistics perception journal
  navigation state actions knowledge decision squad)

add_subdirectory(contracts)
foreach(part IN LISTS CALLSIGN_PARTS)
  add_subdirectory(${part})
endforeach()
add_subdirectory(loop)
add_subdirectory(app)

set(CALLSIGN_PARTS ${CALLSIGN_PARTS} PARENT_SCOPE)
