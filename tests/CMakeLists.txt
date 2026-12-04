# Shared by the tests: a CAN test socket, child processes and temporary
# directories, the bench emulator as a traffic source. A test that starts the
# emulator adds the dependency on bus-gen and ecu-sim itself.
add_library(test_support INTERFACE)
target_include_directories(test_support INTERFACE .)
target_link_libraries(test_support INTERFACE doctest)
target_compile_definitions(test_support INTERFACE
  EMU_DEFAULT_CONFIG="${PROJECT_SOURCE_DIR}/config/emulator.yaml"
  EMU_BUS_GEN="$<TARGET_FILE:bus-gen>"
  EMU_ECU_SIM="$<TARGET_FILE:ecu-sim>")
