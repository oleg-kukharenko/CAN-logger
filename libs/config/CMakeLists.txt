add_library(canlog_config STATIC src/config.cpp src/yaml_reader.cpp)
target_include_directories(canlog_config PUBLIC include)
target_link_libraries(canlog_config PUBLIC PkgConfig::YAMLCPP)
target_compile_options(canlog_config PRIVATE -Wpedantic -Wconversion -Wshadow)

add_executable(test_config tests/test_config.cpp)
target_link_libraries(test_config PRIVATE canlog_config doctest)
target_compile_definitions(test_config PRIVATE
  CANLOG_DEFAULT_CONFIG="${PROJECT_SOURCE_DIR}/config/canlog.yaml")
add_test(NAME config COMMAND test_config)
