# macOS test stage: the desktop in an SDL window with Metal, mock clients instead of Wayland
# apps, CoreText/AppKit for text and icons.
find_package(SDL3 REQUIRED CONFIG)

file(GLOB STAGE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.mm)
add_executable(FilamentDesktop MACOSX_BUNDLE ${STAGE_SOURCES})
set_target_properties(FilamentDesktop PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "Filament Desktop"
    MACOSX_BUNDLE_GUI_IDENTIFIER "dev.local.filament-desktop"
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/cmake/Info.plist.in
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_compile_options(FilamentDesktop PRIVATE -Wall -Wno-unused-parameter -Wno-deprecated-declarations)
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/MacRasterizer.mm ${CMAKE_CURRENT_SOURCE_DIR}/MockContent.mm
                            PROPERTIES COMPILE_FLAGS "-fobjc-arc")
target_link_libraries(FilamentDesktop PRIVATE
    fd_gui SDL3::SDL3
    "-framework Cocoa" "-framework Metal" "-framework QuartzCore" "-framework CoreVideo"
    "-framework IOKit" "-framework CoreGraphics" "-framework CoreText" "-framework ImageIO"
    "-framework UniformTypeIdentifiers"
    -Wl,-dead_strip)

# Resources: compiled materials, textures, and the dock icons fetched by scripts/fetch-icons.sh
add_custom_command(TARGET FilamentDesktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/materials
    COMMAND ${CMAKE_COMMAND} -E copy ${MATERIAL_OUTPUTS} $<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/materials/
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/textures
            $<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/textures
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}/assets/icons
            -DDST=$<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/icons
            -P ${CMAKE_SOURCE_DIR}/cmake/copy-icons.cmake)
