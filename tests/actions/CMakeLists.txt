# Чужие заглушки подключать так: callsign_add_tests(actions LINK callsign_terrain_stub)
# Окоп, стенки и полёт пуль проверяются на настоящих земле, числах и баллистике. Путь задаёт сама проверка.
# Один бой идёт в настоящем цикле, остальные части в нём заглушки.
callsign_add_tests(actions LINK callsign_terrain callsign_data callsign_ballistics callsign_loop
  callsign_perception_stub callsign_knowledge_stub callsign_state_stub callsign_journal_stub)
