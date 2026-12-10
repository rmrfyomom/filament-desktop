#!/bin/sh
# Downloads the dock's app icons from the Papirus icon theme (GPL-3.0,
# https://github.com/PapirusDevelopmentTeam/papirus-icon-theme) into assets/icons, so the
# dock shows what a Linux desktop would: each app's own logo, not the macOS squircle tiles.
# The icons are not committed; without them the dock falls back to generated art.
set -e
cd "$(dirname "$0")/.."
BASE=https://raw.githubusercontent.com/PapirusDevelopmentTeam/papirus-icon-theme/master/Papirus/64x64
mkdir -p assets/icons
fetch() {   # fetch <theme path> <local name>; follows the theme's symlink files
    url="$BASE/$1"
    curl -fsSL -o "assets/icons/$2.svg" "$url"
    while [ "$(wc -c < "assets/icons/$2.svg")" -lt 128 ]; do
        target=$(cat "assets/icons/$2.svg")
        url="$(dirname "$url")/$target"
        curl -fsSL -o "assets/icons/$2.svg" "$url"
    done
}
fetch apps/org.gnome.Nautilus.svg files
fetch apps/google-chrome.svg chrome
fetch apps/firefox.svg firefox
fetch apps/com.mitchellh.ghostty.svg ghostty
fetch apps/visual-studio-code.svg vscode
fetch apps/docker-desktop.svg docker
fetch apps/obsidian.svg obsidian
fetch apps/blender.svg blender
fetch apps/spotify.svg spotify
fetch apps/discord.svg discord
fetch apps/telegram.svg telegram
fetch apps/org.gnome.Settings.svg settings
fetch places/user-trash.svg trash
echo "Icons ready in assets/icons"
