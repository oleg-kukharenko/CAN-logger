pkg_check_modules(SOCKETCAN REQUIRED IMPORTED_TARGET libsocketcan)
pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
find_package(Threads REQUIRED)

# Everything but main(): the tests link the same code.
add_library(canlog_logger STATIC
  src/archive.cpp
  src/archiver.cpp
  src/bitrate_detector.cpp
  src/device.cpp
  src/frame_merger.cpp
  src/generators.cpp
  src/receiver.cpp
  src/replay_source.cpp
  src/replayer.cpp
  src/log.cpp
  src/log_files.cpp
  src/log_format.cpp
  src/log_queue.cpp
  src/event_feed.cpp
  src/frame_ring.cpp
  src/http_server.cpp
  src/log_writer.cpp
  src/logger_view.cpp
  src/pgn_set.cpp
  src/record_switch.cpp
  src/recorder.cpp
  src/request_value.cpp
  src/request_window.cpp
  src/requester.cpp
  src/sha256.cpp
  src/time_keeper.cpp
  src/writer_thread.cpp
  src/zstd_file.cpp
  src/sys/boot.cpp
  src/sys/can_link.cpp
  src/sys/can_socket.cpp
  src/sys/clock_control.cpp
  src/sys/fifo.cpp
  src/sys/file_io.cpp
  src/sys/request_socket.cpp
  src/sys/can_writer.cpp
  src/sys/child_process.cpp
  src/sys/thread_priority.cpp
  src/sys/wake_fd.cpp)
target_include_directories(canlog_logger PUBLIC src)
target_link_libraries(canlog_logger PUBLIC canlog_config j1939req httplib nlohmann_json PkgConfig::SOCKETCAN PkgConfig::ZSTD
  Threads::Threads)
target_compile_options(canlog_logger PRIVATE -Wpedantic -Wconversion -Wshadow)

add_executable(canlog-recorder src/main.cpp)
target_link_libraries(canlog-recorder PRIVATE canlog_logger)
target_compile_options(canlog-recorder PRIVATE -Wpedantic -Wconversion -Wshadow)
target_compile_definitions(canlog-recorder PRIVATE CANLOG_VERSION="${PROJECT_VERSION}")

foreach(name log_format log_queue log_writer bitrate_detector sha256 log_files archive request_value http_server record_switch time_keeper frame_ring frame_merger overrun_watch replay_source generators device)
  add_executable(test_${name} tests/test_${name}.cpp)
  target_link_libraries(test_${name} PRIVATE canlog_logger test_support)
  add_test(NAME ${name} COMMAND test_${name})
endforeach()

# The whole program on a CAN interface (CANLOG_TEST_CAN_IF) next to the bench
# emulator: run by the CI gate that creates the interface.
add_executable(test_recorder_bus tests/test_recorder_bus.cpp)
target_link_libraries(test_recorder_bus PRIVATE canlog_logger test_support)
target_compile_definitions(test_recorder_bus PRIVATE
  CANLOG_DEFAULT_CONFIG="${PROJECT_SOURCE_DIR}/config/canlog.yaml"
  CANLOG_J1939_DATABASE="${PROJECT_SOURCE_DIR}/config/j1939.yaml"
  CANLOG_RECORDER="$<TARGET_FILE:canlog-recorder>")
add_dependencies(test_recorder_bus canlog-recorder bus-gen ecu-sim)
add_test(NAME recorder_bus COMMAND test_recorder_bus)
set_tests_properties(recorder_bus PROPERTIES LABELS vcan RUN_SERIAL TRUE TIMEOUT 180)

# The Requester against the bench ECU on the same kind of interface.
add_executable(test_requester_bus tests/test_requester_bus.cpp)
target_link_libraries(test_requester_bus PRIVATE canlog_logger test_support emu_config)
target_compile_definitions(test_requester_bus PRIVATE
  CANLOG_DEFAULT_CONFIG="${PROJECT_SOURCE_DIR}/config/canlog.yaml")
add_dependencies(test_requester_bus bus-gen ecu-sim)
add_test(NAME requester_bus COMMAND test_requester_bus)
set_tests_properties(requester_bus PROPERTIES LABELS vcan RUN_SERIAL TRUE TIMEOUT 120)

target_compile_definitions(test_device PRIVATE
  CANLOG_DEFAULT_CONFIG="${PROJECT_SOURCE_DIR}/config/canlog.yaml")

# The J1939 database of the repository, for the PGN-set test.
target_compile_definitions(test_frame_ring PRIVATE
  CANLOG_J1939_DATABASE="${PROJECT_SOURCE_DIR}/config/j1939.yaml")
