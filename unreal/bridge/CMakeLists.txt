# Граница между ядром и Unreal. Сам проект Unreal собирает его сборщик, здесь только чистый C++.
add_library(callsign_bridge STATIC bridge.cpp)
target_include_directories(callsign_bridge PUBLIC .)
target_link_libraries(callsign_bridge PRIVATE callsign_app callsign_scale callsign_options)

add_executable(callsign_alone alone.cpp)
target_link_libraries(callsign_alone PRIVATE callsign_bridge callsign_options)

# Библиотека, которую открывает Unreal. На Linux для неё нужна сборка с -DCMAKE_POSITION_INDEPENDENT_CODE=ON, поэтому только по просьбе.
add_library(callsign_core_library MODULE EXCLUDE_FROM_ALL bridge.cpp)
target_include_directories(callsign_core_library PRIVATE .)
target_link_libraries(callsign_core_library PRIVATE callsign_app callsign_scale callsign_options)
set_target_properties(callsign_core_library PROPERTIES OUTPUT_NAME callsign PREFIX "lib" SUFFIX ".dylib" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(APPLE)
  # Наружу только одна функция: чужие имена из ядра не должны встретиться с именами внутри Unreal.
  target_link_options(callsign_core_library PRIVATE -Wl,-exported_symbol,_callsign_get_bridge)
endif()
