# A bootable test image: log in on tty1 as demo / demo and Filament Desktop starts, with
# Ghostty in the dock. Works in QEMU (UTM, ...) without a GPU, and on real hardware.
{ config, lib, pkgs, modulesPath, ... }:
let
  ghosttyConfig = pkgs.writeText "ghostty-config" ''
    # the desktop draws the title bar (traffic lights included)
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
  environment.systemPackages = [ pkgs.ghostty ];

  users.users.demo = {
    isNormalUser = true;
    password = "demo";
    extraGroups = [ "video" "input" ];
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
