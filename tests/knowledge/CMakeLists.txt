# Чужие заглушки подключать так: callsign_add_tests(knowledge LINK callsign_terrain_stub)
# Цикл и заглушки нужны, чтобы проверить память в настоящем бою.
callsign_add_tests(knowledge LINK callsign_loop callsign_data
  callsign_terrain_stub callsign_navigation_stub callsign_perception_stub callsign_state_stub
  callsign_decision_stub callsign_actions_stub callsign_ballistics_stub callsign_journal_stub)
