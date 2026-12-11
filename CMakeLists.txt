cmake_minimum_required(VERSION 3.22)

# Filament Desktop, in three parts:
#   src/gui         the desktop itself (scene, window management, shell): no platform code
#   src/macstage    macOS test stage: SDL + Metal window, mock clients            (APPLE)
#   src/compositor  the Wayland compositor: wlroots session, DRM/KMS, libinput    (Linux)
if(APPLE)
    project(FilamentDesktop LANGUAGES C CXX OBJCXX)
    set(CMAKE_OSX_ARCHITECTURES arm64)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)
else()
    project(FilamentDesktop LANGUAGES C CXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# ---- Filament (a release / `make install` tree: include/, lib/<arch>/, bin/matc) ----------
set(FILAMENT_DIR ${CMAKE_SOURCE_DIR}/third_party/filament CACHE PATH "Filament release dir")
set(MATC ${FILAMENT_DIR}/bin/matc)
file(GLOB FILAMENT_LIB_DIR LIST_DIRECTORIES true ${FILAMENT_DIR}/lib/*)
list(GET FILAMENT_LIB_DIR 0 FILAMENT_LIB_DIR)
add_library(fd_filament INTERFACE)
target_include_directories(fd_filament INTERFACE ${FILAMENT_DIR}/include)
target_link_directories(fd_filament INTERFACE ${FILAMENT_LIB_DIR})
set(FILAMENT_LIBS filament-iblprefilter filament backend filabridge filaflat geometry ibl-lite utils
    smol-v abseil perfetto zstd)
if(APPLE)
    target_link_libraries(fd_filament INTERFACE ${FILAMENT_LIBS} bluevk bluegl)
else()
    # OpenGL through EGL (headless: the compositor reads frames back and puts them on screen)
    target_link_libraries(fd_filament INTERFACE -Wl,--start-group ${FILAMENT_LIBS} bluegl -Wl,--end-group
        EGL GL dl pthread)
endif()

# ---- Materials: compiled for the platform's graphics API ----------------------------------
if(APPLE)
    set(MATC_API metal)
    set(MATC_PLATFORM desktop)
else()
    # Filament's EGL platform runs OpenGL ES 3: the "mobile" shader models (desktop GL too)
    set(MATC_API opengl)
    set(MATC_PLATFORM all)
endif()
file(GLOB MATERIAL_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/materials/*.mat)
set(MATERIAL_OUTPUTS)
set(MATERIAL_COPY_DIR "" CACHE INTERNAL "")   # where the host wants each compiled material copied too
if(APPLE)
    # straight into the app bundle, so editing a .mat alone (no relink) still reaches the app
    set(MATERIAL_COPY_DIR ${CMAKE_BINARY_DIR}/FilamentDesktop.app/Contents/Resources/materials)
endif()
foreach(mat ${MATERIAL_SOURCES})
    get_filename_component(name ${mat} NAME_WE)
    set(out ${CMAKE_BINARY_DIR}/materials/${name}.filamat)
    set(copy_cmds)
    if(MATERIAL_COPY_DIR)
        set(copy_cmds COMMAND ${CMAKE_COMMAND} -E make_directory ${MATERIAL_COPY_DIR}
                      COMMAND ${CMAKE_COMMAND} -E copy ${out} ${MATERIAL_COPY_DIR}/)
    endif()
    add_custom_command(
        OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/materials
        COMMAND ${MATC} -a ${MATC_API} -p ${MATC_PLATFORM} -o ${out} ${mat}
        ${copy_cmds}
        DEPENDS ${mat}
        COMMENT "matc ${name}.mat")
    list(APPEND MATERIAL_OUTPUTS ${out})
endforeach()
add_custom_target(materials DEPENDS ${MATERIAL_OUTPUTS})

add_subdirectory(src/gui)
if(APPLE)
    add_subdirectory(src/macstage)
else()
    add_subdirectory(src/compositor)
endif()
