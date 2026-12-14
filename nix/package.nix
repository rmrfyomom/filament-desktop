# The Filament Desktop compositor: the GUI (src/gui) + the Wayland compositor (src/compositor).
{ lib, llvmPackages, cmake, ninja, pkg-config, makeWrapper, filament, wlroots_0_19, wayland, wayland-protocols,
  wayland-scanner, libxkbcommon, pixman, libdrm, libGL, pango, cairo, librsvg, gdk-pixbuf, glib,
  adwaita-icon-theme, dbus, gsettings-desktop-schemas, src }:

llvmPackages.libcxxStdenv.mkDerivation {
  pname = "filament-desktop";
  version = "0.1.0";
  inherit src;

  nativeBuildInputs = [ cmake ninja pkg-config wayland-scanner makeWrapper ];
  buildInputs = [ wlroots_0_19 wayland wayland-protocols libxkbcommon pixman libdrm libGL pango cairo librsvg
                  gdk-pixbuf glib ];

  cmakeFlags = [ "-DFILAMENT_DIR=${filament}" "-DCMAKE_BUILD_TYPE=Release" ];

  # The session launcher: no GPU (a VM) -> software OpenGL and the light-weight render profile.
  postInstall = ''
    makeWrapper $out/bin/filament-desktop $out/bin/filament-desktop-session \
      --prefix PATH : ${dbus}/bin \
      --prefix XDG_DATA_DIRS : ${gsettings-desktop-schemas}/share/gsettings-schemas/${gsettings-desktop-schemas.name} \
      --prefix XDG_DATA_DIRS : ${adwaita-icon-theme}/share \
      --set-default XCURSOR_THEME Adwaita \
      --set-default XDG_SESSION_TYPE wayland \
      --run 'if ! ls /dev/dri/renderD* >/dev/null 2>&1; then export LIBGL_ALWAYS_SOFTWARE=1; export FD_QUALITY=''${FD_QUALITY:-low}; fi'
  '';

  meta = {
    description = "A 3D desktop shell and Wayland compositor rendered with Filament";
    platforms = lib.platforms.linux;
    mainProgram = "filament-desktop-session";
  };
}
