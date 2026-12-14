# The Wayland compositor (Linux): wlroots for the session (DRM/KMS, libinput, libseat) and the
# Wayland protocols, Filament (OpenGL, headless) for rendering, Pango/Cairo/librsvg for text
# and icons.
find_package(PkgConfig REQUIRED)
pkg_check_modules(COMPOSITOR_DEPS REQUIRED IMPORTED_TARGET
    wlroots-0.19 wayland-server xkbcommon pixman-1 libdrm
    gio-2.0 pangocairo cairo librsvg-2.0 gdk-pixbuf-2.0)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
pkg_get_variable(WAYLAND_SCANNER wayland-scanner wayland_scanner)

# protocol headers that wlroots' headers include
set(PROTOCOL_DIR ${CMAKE_CURRENT_BINARY_DIR}/protocols)
file(MAKE_DIRECTORY ${PROTOCOL_DIR})
add_custom_command(
    OUTPUT ${PROTOCOL_DIR}/xdg-shell-protocol.h
    COMMAND ${WAYLAND_SCANNER} server-header ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml
            ${PROTOCOL_DIR}/xdg-shell-protocol.h
    DEPENDS ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml)
add_custom_target(compositor_protocols DEPENDS ${PROTOCOL_DIR}/xdg-shell-protocol.h)

file(GLOB COMPOSITOR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_executable(filament-desktop ${COMPOSITOR_SOURCES})
add_dependencies(filament-desktop compositor_protocols)
target_include_directories(filament-desktop PRIVATE ${PROTOCOL_DIR})
target_compile_definitions(filament-desktop PRIVATE WLR_USE_UNSTABLE)
target_compile_options(filament-desktop PRIVATE -Wall -Wno-unused-parameter -Wno-deprecated-declarations
    -Wno-c99-designator -Wno-missing-field-initializers)
target_link_libraries(filament-desktop PRIVATE fd_gui PkgConfig::COMPOSITOR_DEPS)
# GpuPlatform derives from Filament's EGL platform, which is built without RTTI
set_source_files_properties(GpuPlatform.cpp PROPERTIES COMPILE_OPTIONS -fno-rtti)

include(GNUInstallDirs)
install(TARGETS filament-desktop RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${MATERIAL_OUTPUTS} DESTINATION ${CMAKE_INSTALL_DATADIR}/filament-desktop/materials)
install(DIRECTORY ${CMAKE_SOURCE_DIR}/assets/textures DESTINATION ${CMAKE_INSTALL_DATADIR}/filament-desktop)
