# Third-party code vendored as source, versions pinned in third_party/README.md.
# SYSTEM: our warning flags do not apply to their headers.
add_library(doctest INTERFACE)
target_include_directories(doctest SYSTEM INTERFACE doctest)

# cpp-httplib, split by its own split.py into declarations (httplib.h) and the
# implementation (httplib.cc): the implementation is compiled once, as a
# library, instead of in every file that includes the header (on the Pi one
# compilation of the whole header takes 2 minutes and 330 MB of 426).
# Without debug information (its own: 357 -> ~240 MB) and without our warning
# flags: the code is kept as is.
find_package(Threads REQUIRED)
add_library(httplib STATIC httplib/httplib.cc)
target_include_directories(httplib SYSTEM PUBLIC httplib)
target_compile_options(httplib PRIVATE -g0 -w)
target_link_libraries(httplib PUBLIC Threads::Threads)

add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json SYSTEM INTERFACE json)
