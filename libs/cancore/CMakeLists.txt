# libcancore: copied from an earlier project of the author (see ORIGIN.md).
add_library(cancore STATIC src/cancore.c)
target_include_directories(cancore PUBLIC include)
target_link_libraries(cancore PUBLIC j1939req)

add_executable(test_cancore tests/test_cancore.c)
target_link_libraries(test_cancore PRIVATE cancore)
add_test(NAME cancore COMMAND test_cancore)
