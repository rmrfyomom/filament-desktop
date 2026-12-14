# A bootable test image: log in on tty1 as demo / demo and Filament Desktop starts, with
# Ghostty and Google Chrome in the dock. Works in QEMU (UTM, ...) without a GPU, and on real hardware.
{ config, lib, pkgs, modulesPath, ... }:
let
  x86 = pkgs.stdenv.hostPlatform.isx86_64;
  ghosttyConfig = pkgs.writeText "ghostty-config" ''
    theme = light:Adwaita,dark:Adwaita Dark
    window-decoration = server
    font-size = 12
  '';
in
{
  imports = [
    "${modulesPath}/installer/cd-dvd/iso-image.nix"
    "${modulesPath}/profiles/all-hardware.nix"
  ];

  isoImage.makeEfiBootable = true;
  isoImage.makeUsbBootable = true;
  image.baseName = lib.mkForce "filament-desktop-${pkgs.stdenv.hostPlatform.system}";
  isoImage.appendToMenuLabel = " · Filament Desktop";
  isoImage.volumeID = "FILAMENT_DESKTOP";
  isoImage.squashfsCompression = "zstd -Xcompression-level 6";

  networking.hostName = "filament";
  time.timeZone = "UTC";
  boot.kernelParams = [ "console=tty0" ];

  programs.filament-desktop.enable = true;
  programs.filament-desktop.dock = [
    { id = "ghostty"; name = "Ghostty"; exec = "ghostty"; icon = "com.mitchellh.ghostty"; appId = "com.mitchellh.ghostty"; }
    { id = "firefox"; name = "Firefox"; icon = "firefox"; exec = "MOZ_ENABLE_WAYLAND=1 firefox"; }
    { id = "btop"; name = "btop"; icon = "btop"; exec = "ghostty --class=org.filament.btop -e btop"; appId = "org.filament.btop"; }
    { id = "blender"; name = "Blender"; icon = "blender"; exec = "blender"; appId = "org.blender.Blender"; }
    { id = "obsidian"; name = "Obsidian"; icon = "obsidian"; exec = "obsidian --ozone-platform=wayland"; }
    { id = "cursor"; name = "Cursor"; icon = "cursor"; exec = "cursor --ozone-platform=wayland"; }
    { id = "docker"; name = "Docker"; icon = "docker"; exec = "ghostty --class=org.filament.docker -e lazydocker"; appId = "org.filament.docker"; }
    { id = "settings"; name = "Settings"; icon = "preferences-system"; exec = ""; }
    # Wayland only: the desktop has no X server for Chrome to fall back to
    { id = "chrome"; name = "Google Chrome"; icon = "google-chrome"; appId = "google-chrome";
      exec = "google-chrome-stable --ozone-platform=wayland --no-first-run --no-default-browser-check"; }
  ] ++ lib.optionals x86 [
    { id = "spotify"; name = "Spotify"; icon = "spotify"; exec = "spotify --ozone-platform=wayland"; }
  ];
  nixpkgs.config.allowUnfreePredicate = pkg: builtins.elem (lib.getName pkg)
    [ "google-chrome" "cursor" "obsidian" "spotify" ];
  environment.systemPackages = with pkgs; [
    ghostty foot kitty alacritty btop firefox google-chrome blender obsidian code-cursor lazydocker
    networkmanager bluetui bluez pulsemixer alsa-utils less procps
  ] ++ lib.optionals x86 [ spotify ];
  networking.networkmanager.enable = true;
  networking.wireless.enable = lib.mkForce false;
  hardware.bluetooth.enable = true;
  services.pipewire = { enable = true; pulse.enable = true; };
  virtualisation.docker.rootless = { enable = true; setSocketVariable = true; };

  users.users.demo = {
    isNormalUser = true;
    password = "demo";
    extraGroups = [ "video" "input" "networkmanager" ];
    subUidRanges = [ { startUid = 100000; count = 65536; } ];
    subGidRanges = [ { startGid = 100000; count = 65536; } ];
  };
  services.getty.helpLine = lib.mkForce ''

    Filament Desktop: log in as "demo" (password "demo") and the desktop starts.
    Ctrl+Alt+Backspace leaves it, Ctrl+Alt+F2 opens another console.
  '';
  systemd.tmpfiles.rules = [
    "d /home/demo/.config 0755 demo users -"
    "d /home/demo/.config/ghostty 0755 demo users -"
    "L+ /home/demo/.config/ghostty/config - - - - ${ghosttyConfig}"
  ];

  system.stateVersion = "26.11";
}
