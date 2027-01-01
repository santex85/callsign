# Общие флаги нашего кода.
add_library(callsign_options INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(callsign_options INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion
    # Новое поле в общем типе не должно ломать сборку соседей: у всех полей есть начальные значения.
    -Wno-missing-field-initializers
    $<$<BOOL:${CALLSIGN_WERROR}>:-Werror>
    # Не склеивать a*b+c в одну операцию: иначе бой зависит от того, как собрали код.
    -ffp-contract=off)
  if(CALLSIGN_SANITIZE)
    target_compile_options(callsign_options INTERFACE -fsanitize=${CALLSIGN_SANITIZE} -fno-omit-frame-pointer)
    target_link_options(callsign_options INTERFACE -fsanitize=${CALLSIGN_SANITIZE})
  endif()
endif()

add_library(callsign_doctest INTERFACE)
target_include_directories(callsign_doctest SYSTEM INTERFACE ${PROJECT_SOURCE_DIR}/third_party/doctest)

# Сам doctest тяжёлый, поэтому собирается один раз на все проверки.
add_library(callsign_test_main STATIC EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tests/support/main.cpp)
target_link_libraries(callsign_test_main PUBLIC callsign_doctest PRIVATE callsign_options)

# Часть ядра из папки core/<name>:
#   core/<name>/stub/*.cpp            -> callsign_<name>_stub, заглушка
#   core/<name>/src/*.cpp, если есть  -> callsign_<name>, настоящая часть; заголовки в core/<name>/include
# Часть видит только общие типы. Чужую часть она подключить не может: её заголовков нет в путях поиска.
function(callsign_add_part name)
  set(dir ${PROJECT_SOURCE_DIR}/core/${name})
  file(GLOB stub_sources CONFIGURE_DEPENDS ${dir}/stub/*.cpp)
  add_library(callsign_${name}_stub STATIC ${stub_sources})
  target_include_directories(callsign_${name}_stub PUBLIC ${dir}/stub)
  target_link_libraries(callsign_${name}_stub PUBLIC callsign_contracts PRIVATE callsign_options)

  file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${dir}/src/*.cpp)
  if(sources)
    add_library(callsign_${name} STATIC ${sources})
    target_include_directories(callsign_${name} PUBLIC ${dir}/include PRIVATE ${dir}/src)
    target_link_libraries(callsign_${name} PUBLIC callsign_contracts PRIVATE callsign_options)
  endif()
endfunction()

# Проверки из папки tests/<name>. Собираются одной целью callsign_<name>_tests.
# LINK: что ещё подключить, например чужие заглушки.
function(callsign_add_tests name)
  cmake_parse_arguments(ARG "" "" "LINK" ${ARGN})
  file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/${name}/*.cpp)
  if(NOT sources)
    return()  # проверок ещё нет, появятся файлы, и цель создастся сама
  endif()
  add_executable(callsign_${name}_tests ${sources})
  target_link_libraries(callsign_${name}_tests PRIVATE callsign_contracts callsign_test_main callsign_options ${ARG_LINK})
  target_compile_definitions(callsign_${name}_tests PRIVATE
    CALLSIGN_DATA_DIR="${PROJECT_SOURCE_DIR}/data")
  foreach(own callsign_${name}_stub callsign_${name})
    if(TARGET ${own})
      target_link_libraries(callsign_${name}_tests PRIVATE ${own})
    endif()
  endforeach()
  add_test(NAME ${name} COMMAND callsign_${name}_tests)
endfunction()
