cmake_minimum_required(VERSION 3.22)
project(FilamentDesktop LANGUAGES C CXX OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_OSX_ARCHITECTURES arm64)
set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(FILAMENT_DIR ${CMAKE_SOURCE_DIR}/third_party/filament CACHE PATH "Filament release dir")
set(MATC ${FILAMENT_DIR}/bin/matc)

find_package(SDL3 REQUIRED CONFIG)

# ---- Materials ---------------------------------------------------------------------------
file(GLOB MATERIAL_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/materials/*.mat)
set(MATERIAL_OUTPUTS)
# Each material is also copied straight into the app bundle, so editing a .mat alone (which
# doesn't relink the executable) still reaches the app.
set(BUNDLE_MATERIALS ${CMAKE_BINARY_DIR}/FilamentDesktop.app/Contents/Resources/materials)
foreach(mat ${MATERIAL_SOURCES})
    get_filename_component(name ${mat} NAME_WE)
    set(out ${CMAKE_BINARY_DIR}/materials/${name}.filamat)
    add_custom_command(
        OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/materials
        COMMAND ${MATC} -a metal -p desktop -o ${out} ${mat}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${BUNDLE_MATERIALS}
        COMMAND ${CMAKE_COMMAND} -E copy ${out} ${BUNDLE_MATERIALS}/
        DEPENDS ${mat}
        COMMENT "matc ${name}.mat")
    list(APPEND MATERIAL_OUTPUTS ${out})
endforeach()
add_custom_target(materials DEPENDS ${MATERIAL_OUTPUTS})

# ---- App ---------------------------------------------------------------------------------
file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/*.cpp
    ${CMAKE_SOURCE_DIR}/src/*.mm)

add_executable(FilamentDesktop MACOSX_BUNDLE ${APP_SOURCES})
add_dependencies(FilamentDesktop materials)

set_target_properties(FilamentDesktop PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "Filament Desktop"
    MACOSX_BUNDLE_GUI_IDENTIFIER "dev.local.filament-desktop"
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/cmake/Info.plist.in)

target_include_directories(FilamentDesktop PRIVATE ${CMAKE_SOURCE_DIR}/src ${FILAMENT_DIR}/include)
target_link_directories(FilamentDesktop PRIVATE ${FILAMENT_DIR}/lib/arm64)
target_compile_options(FilamentDesktop PRIVATE -Wall -Wno-unused-parameter -Wno-deprecated-declarations)
set_source_files_properties(${CMAKE_SOURCE_DIR}/src/platform/mac/MacRasterizer.mm
                            ${CMAKE_SOURCE_DIR}/src/platform/mac/MockContent.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")

target_link_libraries(FilamentDesktop PRIVATE
    SDL3::SDL3
    filament-iblprefilter filament backend filabridge filaflat geometry ibl-lite utils
    smol-v bluevk bluegl abseil perfetto zstd
    "-framework Cocoa" "-framework Metal" "-framework QuartzCore" "-framework CoreVideo"
    "-framework IOKit" "-framework CoreGraphics" "-framework CoreText" "-framework ImageIO"
    "-framework UniformTypeIdentifiers"
    -Wl,-dead_strip)

# Compiled materials go into the bundle's Resources folder.
add_custom_command(TARGET FilamentDesktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/materials
    COMMAND ${CMAKE_COMMAND} -E copy ${MATERIAL_OUTPUTS} $<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/materials/
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/textures
            $<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/textures
    # dock icons fetched by scripts/fetch-icons.sh, when present
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}/assets/icons
            -DDST=$<TARGET_BUNDLE_CONTENT_DIR:FilamentDesktop>/Resources/icons
            -P ${CMAKE_SOURCE_DIR}/cmake/copy-icons.cmake)
