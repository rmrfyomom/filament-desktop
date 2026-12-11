# The desktop GUI: scene, window manager, shell. Platform-free: hosts provide the window or
# output, input, a rasterizer for text/icons and the client backend (see shell/Host.h).
file(GLOB_RECURSE GUI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(fd_gui STATIC ${GUI_SOURCES})
target_include_directories(fd_gui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(fd_gui PUBLIC fd_filament)
target_compile_options(fd_gui PRIVATE -Wall -Wno-unused-parameter -Wno-deprecated-declarations)
add_dependencies(fd_gui materials)
