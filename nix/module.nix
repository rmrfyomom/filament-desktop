# NixOS module: Filament Desktop as the session you get after logging in on tty1.
self:
{ config, lib, pkgs, ... }:
let
  cfg = config.programs.filament-desktop;
  pkg = self.packages.${pkgs.stdenv.hostPlatform.system}.filament-desktop;
  dockLine = a: lib.concatStringsSep " | " [ a.id a.name a.exec a.icon a.appId ];
in
{
  options.programs.filament-desktop = {
    enable = lib.mkEnableOption "the Filament Desktop Wayland compositor";
    autostart = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = "Start the desktop right after a login on tty1.";
    };
    dock = lib.mkOption {
      description = "Apps in the dock.";
      type = lib.types.listOf (lib.types.submodule {
        options = {
          id = lib.mkOption { type = lib.types.str; };
          name = lib.mkOption { type = lib.types.str; };
          exec = lib.mkOption { type = lib.types.str; };
          icon = lib.mkOption { type = lib.types.str; default = ""; description = "Icon theme name or path."; };
          appId = lib.mkOption { type = lib.types.str; default = ""; description = "Wayland app_id of its windows."; };
        };
      });
      default = [
        { id = "ghostty"; name = "Ghostty"; exec = "ghostty"; icon = "com.mitchellh.ghostty"; appId = "com.mitchellh.ghostty"; }
      ];
    };
  };

  config = lib.mkIf cfg.enable {
    hardware.graphics.enable = true;          # Mesa: GPU drivers, or llvmpipe without a GPU
    environment.systemPackages = [ pkg pkgs.adwaita-icon-theme ];
    fonts.packages = [ pkgs.inter pkgs.dejavu_fonts ];
    environment.etc."filament-desktop/dock.conf".text =
      "# id | Name | command | icon | Wayland app_id\n" + lib.concatMapStringsSep "\n" dockLine cfg.dock + "\n";
    # logind gives the session's seat (DRM master, input devices) to the logged-in user
    services.dbus.enable = true;
    programs.dconf.enable = true;
    xdg.portal = {
      enable = true;
      extraPortals = [ pkgs.xdg-desktop-portal-gtk ];
      config.filament.default = [ "gtk" ];
    };
    environment.loginShellInit = lib.mkIf cfg.autostart ''
      if [ "$(tty)" = /dev/tty1 ] && [ -z "$WAYLAND_DISPLAY" ] && [ "$(id -u)" != 0 ]; then
        exec filament-desktop-session
      fi
    '';
  };
}
