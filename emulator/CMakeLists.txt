# J1939 bus emulator (see README.md): C11 + POSIX programs, the settings
# reader is C++ on top of libs/config.
add_library(emu_config STATIC emu_config.cpp)
target_include_directories(emu_config PUBLIC .)
target_link_libraries(emu_config PRIVATE canlog_config)
target_compile_options(emu_config PRIVATE -Wpedantic -Wconversion -Wshadow)

# Data of the ECU's answers built from the settings (unit-tested on its own).
add_library(ecu_payloads STATIC ecu_payloads.c)
target_link_libraries(ecu_payloads PUBLIC emu_config)

# Command line shared by both programs.
add_library(emu_cli STATIC emu_cli.c)
target_link_libraries(emu_cli PUBLIC emu_config)

add_executable(bus-gen bus_gen.c)
add_executable(ecu-sim ecu_sim.c)
foreach(target bus-gen ecu-sim)
  target_link_libraries(${target} PRIVATE emu_cli)
  set_target_properties(${target} PROPERTIES C_EXTENSIONS ON)
endforeach()
target_link_libraries(ecu-sim PRIVATE ecu_payloads)

add_executable(test_emu_config tests/test_emu_config.cpp)
target_link_libraries(test_emu_config PRIVATE emu_config doctest)
target_compile_definitions(test_emu_config PRIVATE
  EMU_DEFAULT_CONFIG="${PROJECT_SOURCE_DIR}/config/emulator.yaml")
add_test(NAME emu_config COMMAND test_emu_config)

add_executable(test_ecu_payloads tests/test_ecu_payloads.cpp)
target_link_libraries(test_ecu_payloads PRIVATE ecu_payloads doctest)
target_compile_definitions(test_ecu_payloads PRIVATE
  EMU_DEFAULT_CONFIG="${PROJECT_SOURCE_DIR}/config/emulator.yaml")
add_test(NAME ecu_payloads COMMAND test_ecu_payloads)

# Needs a CAN interface (CANLOG_TEST_CAN_IF): run by the CI gate that creates
# one, excluded from the plain unit-test runs by its label.
add_executable(test_emulator_bus tests/test_emulator_bus.cpp)
target_link_libraries(test_emulator_bus PRIVATE test_support emu_config)
add_dependencies(test_emulator_bus bus-gen ecu-sim)
add_test(NAME emulator_bus COMMAND test_emulator_bus)
set_tests_properties(emulator_bus PROPERTIES LABELS vcan RUN_SERIAL TRUE TIMEOUT 120)
