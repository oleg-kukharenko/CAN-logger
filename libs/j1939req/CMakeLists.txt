# libj1939req: copied from an earlier project of the author (see ORIGIN.md).
add_library(j1939req STATIC src/j1939req.c)
target_include_directories(j1939req PUBLIC include)

add_executable(test_j1939req tests/test_j1939req.c)
target_link_libraries(test_j1939req PRIVATE j1939req)
add_test(NAME j1939req COMMAND test_j1939req)
