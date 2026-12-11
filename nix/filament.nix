# Filament, built from source as a release-style tree (include/, lib/<arch>/, bin/matc) for
# Linux: OpenGL through EGL (headless, no X11), no Vulkan, samples or tests. Built with clang
# and libc++, like Filament's own Linux builds; the desktop links against it with the same.
{ lib, llvmPackages, fetchFromGitHub, cmake, ninja, python3, libGL }:

llvmPackages.libcxxStdenv.mkDerivation {
  pname = "filament";
  version = "1.81.2";

  src = fetchFromGitHub {
    owner = "google";
    repo = "filament";
    rev = "v1.81.2";
    hash = "sha256-aWbxWeqpNp+ub57j8krGH8BLOe/05hYAqV0Ge8PBpj0=";
  };

  nativeBuildInputs = [ cmake ninja python3 ];

  # helper scripts call /usr/bin/env, which the build sandbox doesn't have
  # and the benchmark (built unconditionally) isn't needed
  postPatch = ''
    patchShebangs build
    sed -i '/add_subdirectory(benchmark)/d' filament/CMakeLists.txt
  '';
  buildInputs = [ libGL ];

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DFILAMENT_SKIP_SAMPLES=ON"
    "-DFILAMENT_SKIP_SDL2=ON"
    "-DFILAMENT_BUILD_TESTING=OFF"
    "-DFILAMENT_SUPPORTS_VULKAN=OFF"
    "-DFILAMENT_SUPPORTS_XCB=OFF"
    "-DFILAMENT_SUPPORTS_XLIB=OFF"
    "-DFILAMENT_SUPPORTS_WAYLAND=OFF"
    "-DFILAMENT_SUPPORTS_EGL_ON_LINUX=ON"
    "-DFILAMENT_ENABLE_MATDBG=OFF"
    "-DUSE_STATIC_LIBCXX=OFF"   # the stdenv's clang already links libc++
    # with EGL, the backend calls GL directly: programs linking it (tools) need libGL too
    "-DCMAKE_EXE_LINKER_FLAGS=-lGL"
  ];

  meta = {
    description = "Real-time physically based rendering engine (EGL/OpenGL build)";
    homepage = "https://github.com/google/filament";
    license = lib.licenses.asl20;
    platforms = lib.platforms.linux;
  };
}
