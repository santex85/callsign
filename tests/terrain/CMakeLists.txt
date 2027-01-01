# Чужие заглушки подключать так: callsign_add_tests(terrain LINK callsign_navigation_stub)
# Размеры тела берутся из data/, поэтому нужен загрузчик.
callsign_add_tests(terrain LINK callsign_data)
