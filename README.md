# Filament Desktop

A 3D desktop shell and Wayland compositor rendered with [Filament](https://github.com/google/filament).
It runs two ways from the same GUI code: as a real Wayland compositor on Linux (a NixOS image boots
into it, with Ghostty in the dock), and as a macOS app with mock windows, the test stage for developing the UI.

- **Background (light):** under water on a sunny day, Frutiger Aero style. Looking slightly up through clear azure water, deepening into marine blue, over smooth dunes. The rippling water surface overhead is lit by the sun, with bright webs of light, Snell's window and the sun itself shimmering through it, and fades into the distance. Shafts of sunlight fan down through blue murk towards the horizon. The smooth sandy floor (a real sand texture, with big, never-repeating caustics drifting over it) turns water-blue with distance. Air bubbles leave the sand tiny and grow as they wobble up to the surface, each a clear refracting lens that warps what is behind it. There's a gentle mouse parallax.
- **Dark mode:** the moon/sun switch in the top bar flips to a sunset in the desert, live. A black sky full of stars and a few four-pointed sparkles, a cream sun with orange bands setting behind the dunes in a hot pink glow, and dunes drawn only as contour lines: gold in front of the sun, coral, pink and magenta out to the sides, the foreground sinking into black. The near dunes roll slowly towards you, endless and made up as they come: they rise out of the sand ahead of the far dunes (which stay put, like the sun) and pass beneath you. The parallax still follows the mouse. It matches a reference design (colours included: painted parts invert the tone mapper, see `sceneColorFor`). Windows go black, text white, the accent hot pink. Open windows, the dock and the corner cube keep their state.
- **Top bar** displays workspaces, menus, the clock and system tools. The gear opens Desktop Settings. The battery appears only when Linux reports a system battery.
- **Dock:** white "liquid glass" cubes hanging above the bottom edge, with no shelf (`kShowShelf` in `Dock.cpp` brings it back). The custom shader refracts what's behind it in screen space. On the active cube in the corner, each face (front, back and the side walls) is clear in the middle, and towards its borders the content stretches and rolls like the rim of a liquid-glass panel. Each cube is the app-icon squircle extruded straight back, like the windows: rounded only in its outline, with crisp edges. A mirror clear coat and a rim light slide over the glass as the cubes turn and lean towards the pointer. Each icon is a billboard inside its cube, so it always faces the camera. The apps are Linux ones (Files, Chrome, Firefox, Ghostty, VS Code, Docker, Obsidian, Blender, Spotify, Discord, Telegram, Settings, Trash). Their icons come from the Papirus icon theme, as a Linux desktop would show them: each app's own logo, no squircle tile, since the cube already gives it one. Without the icons, the dock falls back to generated art. The dock magnifies under the pointer like macOS, shows tooltips, and marks running apps with dots.
- **Focused app:** its cube jumps out of the dock to the bottom-left corner, grows and keeps spinning there; the liquid edge stretch is only on this cube. When focus moves on, it flies back.
- **Windows** have native-resolution titles and monochrome controls on the right. Windows grow from their app cube, minimize back to it and close by dropping below the screen. The compositor honors explicit Wayland requests for client decorations. Chrome and Chromium also get their own frame when they do not negotiate decorations. The macOS stage uses mock content.

## Build & run

### macOS test stage

Requires Xcode command line tools, CMake, Ninja and SDL3 (`brew install cmake ninja sdl3`).

```sh
./scripts/fetch-filament.sh            # once: prebuilt Filament v1.81.2 -> third_party/filament
./scripts/fetch-icons.sh               # once: dock icons (Papirus theme, GPL-3.0) -> assets/icons
cmake -S . -B build -G Ninja
cmake --build build
open build/FilamentDesktop.app         # or run build/FilamentDesktop.app/Contents/MacOS/FilamentDesktop
```

Materials in `materials/*.mat` are compiled by `matc` during the build and copied into the bundle, along with the icons in `assets/icons` (not committed; fetched by the script).

### Linux compositor (Nix)

```sh
nix build .#filament-desktop                                       # the compositor
nix build .#nixosConfigurations.iso-aarch64.config.system.build.isoImage   # a bootable test image
nix develop                                                         # shell for hand builds:
cmake -S . -B build -G Ninja -DFILAMENT_DIR=$FILAMENT_DIR && cmake --build build
```

The flake builds Filament from source (`nix/filament.nix`: clang + libc++, OpenGL ES over EGL, no X11), the compositor (`nix/package.nix`), a NixOS module (`nix/module.nix`: `programs.filament-desktop.enable`, the dock's apps, start after a login on tty1) and the ISO (`nix/iso.nix`).

**The test image.** Boot it (QEMU, UTM, or real hardware), log in as `demo` / `demo` on tty1 and the desktop starts with Ghostty, Chrome, Firefox, btop, Blender, Obsidian, Cursor, rootless Docker with LazyDocker, and Settings in the dock. Spotify is included on x86-64. Ctrl+Alt+Backspace leaves the session, Ctrl+Alt+F2 opens another console. Without a GPU (a VM on a Mac) it renders in software and switches to a lighter profile on its own: no ambient occlusion, bloom or shadows, and the 3D scene at 3/4 resolution (window contents stay at full resolution). It is usable but slow, about 8 frames per second at 1440×900 on an M4. On a machine with a GPU, Mesa uses the hardware.

**Linux rendering.** The default GPU profile starts at native resolution. When frames consistently approach the display refresh budget, the compositor disables shadows first, then ambient occlusion, then bloom and reduces the 3D scene to 75% on each axis. It restores quality in reverse order after sustained headroom. Text and client content remain native. The software profile starts at the lowest level.

Use `FD_QUALITY=native` to hold full effects at native resolution, `FD_QUALITY=high` for 1.5× supersampling, or `FD_QUALITY=low` for the software profile. `FD_QUALITY=auto` forces the adaptive profile even on a software GPU with a render node. `FD_PERF=1` logs the output mode, Filament GL context and ES precision, output synchronization, quality changes, rendered FPS and actual wlroots presentation FPS. Compare the same scene at the same output mode after startup.

Running the dev build from SSH, without a login on the console: `seatd-launch -- ./build/src/compositor/filament-desktop`, with `FD_RESOURCES` pointing at a folder holding `materials/` and `textures/`.

## Using it

On Linux, ⌘ is the Super (logo) key and ⌥ is Alt.

| Action | How |
| --- | --- |
| Open an app | Click its cube. Ctrl-click requests a new window on this desktop, even if the app is open elsewhere. Single-instance apps can reuse a window. |
| New window of the focused app | Click the spinning corner cube (or its empty dock slot), or ⌘N |
| Focus / raise | Click a window, or the app's cube |
| Move a window | Drag its title bar (a maximized window restores while dragging) |
| Resize | Drag any edge or corner |
| Close / minimize | Rightmost / leftmost title control, or ⌘W / ⌘M |
| Fullscreen | Middle control or ⌃⌘F. Move the pointer to the top to reveal the controls again. |
| Maximize (fill the area between menu bar and dock) | Double-click the title bar, or ⌘F |
| Restore a minimized window | Click its app in the dock |
| Switch desktop | Click a pill in the top bar, Ctrl+1…4, or Ctrl+← / → (the wallpaper shifts with the camera) |
| Move a window to another desktop | Ctrl+Shift+1…4 or Ctrl+Shift+← / →; while dragging it, Ctrl+← / →, or push it against the screen's edge for a moment, or drop it on a desktop number; or the Window menu. It stays on screen while the desktops slide past |
| Unfocus everything | Click the empty desktop |
| Menus | File, Edit (sends the app its own Ctrl shortcuts), View, Window, Help (the shortcuts) open from the top bar |
| Settings | Click the gear or press ⌘, to open the built-in settings window |
| Default terminal | ⌘Return |
| System tools | Click Wi-Fi, Bluetooth, volume or activity in the top bar |
| Light / dark mode | The moon / sun switch in the top bar |
| Quit | ⌘Q |

### Desktop Settings

Changes are saved to `$XDG_CONFIG_HOME/filament-desktop/settings.conf` (default `~/.config/filament-desktop/settings.conf`). Use the arrows to change the theme, scale, terminal or system tools. Click a toggle to change MSAA, FXAA or the FPS display. Dynamic mode switches to dark at 21:00 and light at 06:00 in the system time zone. The live image defaults to UTC. The sun or moon button selects a fixed theme.

On Linux the compositor updates the GNOME color-scheme preference, and the GTK settings portal publishes it to apps following the system theme. The image configures Ghostty with `theme = light:Adwaita,dark:Adwaita Dark`. Apps with a forced theme may ignore the system preference.

The Linux tool launchers use Ghostty, foot, kitty or Alacritty. Choose nmtui or nmcli for Wi-Fi, bluetui or bluetoothctl for Bluetooth, pulsemixer or alsamixer for volume, and btop or top for monitoring. The macOS stage simulates app launches.

Dev flags: `--autoplay` runs a scripted demo through the real input handlers (open apps, drag, minimize, switch desktops, close, resize, maximize, dark mode, fullscreen and back). `--launch spotify` starts an app right away; `--launch spotify:fullscreen` starts it as an app that asks for fullscreen itself. `--fullscreen` runs the whole desktop fullscreen on the Mac. `--screenshot out.png --at 2,5.5 --quit` writes PNGs of the output at those times. `--size 1280x800` sets the window size. `FD_PERF=1` prints the frame rate, the GPU time per frame and how much of it ran in direct mode. `FD_DARK=1` starts in dark mode.

## Architecture

```
src/
  gui/           the desktop itself; no platform code
    shell/       Shell: renderer setup, input routing / hit-testing, shortcuts, autoplay
                 + what a host implements: Host, Input, ClientBackend, Rasterizer
    wm/          WindowManager: stacking, focus, workspaces, geometry policy. No rendering.
    scene/       Filament side: Gfx (materials, meshes, textures), Environment (IBL/sky/sun),
                 Background, Dock, TopBar, WindowLayer, Theme, Screen (points <-> world mapping)
  macstage/      macOS test stage: SDL + Metal window (MacHost), mock clients (MockBackend,
                 drawn app content), CoreText/AppKit rasterizer
  compositor/    the Wayland compositor (Linux): Session (wlroots: DRM/KMS, libinput, seat,
                 frame loop), WaylandClients (xdg-shell, seat, clipboard, decorations), Pango/Cairo
                 rasterizer, dock config
nix/             Filament, the compositor package, NixOS module, test ISO
materials/     Filament materials: glass_cube, frosted, window, content, depth_only, sprite, shadow, lit_color, terrain,
               bubble (reflects a cube map rendered of its surroundings), water_surface, dunes (contour-line dunes), sky_sprite (sunset glow, sun, stars)
```

- **Hosts.** The shell gets everything platform-specific from a `Host`: a swap chain, the output size, cursors, a rasterizer for text and icons, the client backend and the dock's apps. Input comes in through plain methods (`pointerMotion`, `pointerButton`, `pointerAxis`, `key`). The shell counts double-clicks, keeps an implicit pointer grab while a button is held in a client, and forwards enter/leave, every button, scroll and key releases to clients. The macOS stage and the Linux compositor are two hosts of the same shell.
- **The compositor.** wlroots provides the session (libseat: logind or seatd), DRM/KMS output, libinput and the Wayland protocols. On a GPU nothing passes through the CPU: Filament (OpenGL ES through EGL, on the same device as wlroots) renders each frame into its own framebuffer and copies it into the output's scanout buffer, which wlroots puts on screen (`GpuPlatform`). Clients hand over dmabufs (linux-dmabuf) or shared memory; every frame, a window whose surfaces changed has its surface tree (subsurfaces and popups included) composited by wlroots on the GPU into one buffer of its window geometry, which Filament samples directly as the texture the overlay view shows 1:1. Without a GPU (a VM), the same runs on the CPU: frames are read back and presented through pixman, windows blended with pixman and uploaded (`FD_RENDER=cpu` forces it). Server-side decorations are offered (xdg-decoration and the KDE protocol GTK apps use), clipboard and primary selection work, and clients' move, resize, fullscreen, maximize and minimize requests go to the window manager. The compositor uses EGL native fences between contexts where available. The Wayland event loop handles input while the driver submits the frame and the GPU finishes it. Direct scanout of fullscreen client buffers remains future work.
- **Coordinates.** The WindowManager works in logical points with a top-left origin, as a compositor does. `Screen` maps points to world space: the camera's distance is chosen so the z = 0 plane fills the output, and anything at depth z is scaled by `(D - z) / D`. Every UI element therefore keeps its exact on-screen footprint whatever its depth, and hit-testing stays in 2D.
- **Reconciliation.** Each frame the scene reads WindowManager state and animates towards it. Windows appearing, disappearing or getting minimized all go through this one path.
- **Glass cubes.** The icon is an alpha-tested billboard in the opaque pass. The cube is a refractive (screen-space) renderable drawn after that pass, so it lenses the icon and the wallpaper. The cube mesh (`makeExtrudedSquircle`) is a superellipse (n = 5, the continuous-curvature corner Apple uses) extruded to a unit cube. Only the front and back refract; the sides pass light straight through, so a turned cube never shows a ghost copy of its icon. The edge stretch is a shading-normal roll towards the squircle outline, computed from object-space position in the material. It affects refraction and highlights but not geometry.
- **Windows.** A macOS rounded rectangle extruded straight back (`ExtrudedRoundedRect`): flat front and back, side walls at right angles, crisp edges.
- **Window content.** Client pixels never go through the 3D pipeline's tone mapping, bloom or supersampling. A second Filament view (`Shell::mOverlayView`, with its own small scene) draws only the content quads, at native resolution with post-processing off, over the finished frame. The texture is sRGB and the content material encodes it straight back, so the screen receives the client's exact bytes. Depth-only stand-ins of the window slabs, dock cubes and tooltip hide content wherever those are in front. A settled window has no tilt and sits on whole device pixels, and its slab is scaled for the depth of its front face, so the content is exactly one texel per pixel at any depth. The slab keeps a lit copy of the content in the main view, for the glass cubes to refract.
- **Fullscreen and direct mode.** A fullscreen window covers the whole output, with no decorations, in front of the dock and menu bar. Clients get the full screen size, and can ask for fullscreen themselves (`WindowManager::setFullscreen`, which `xdg_toplevel.set_fullscreen` maps to). Once it has settled on top of the current desktop, the shell enters direct mode. The 3D view is not rendered, and the background, dock and menu bar stop updating. Only the overlay view draws, opaque and limited to that window's layer, so the screen gets just the app's pixels. Measured with Spotify on the M4 at 120 Hz, the shell's GPU time per frame drops from about 5.9 ms (light) / 3.1 ms (dark) windowed to about 0.4 ms fullscreen. The next step on Linux is handing the client's buffer straight to the display (direct scanout), skipping even that.
- **Layers.** The landscape is scaled about the camera (`kDepthScale`). The picture is unchanged, but every part of it sits far behind the UI, so the dock and windows can never intersect it.
- **Anti-aliasing.** MSAA and FXAA are off. The 3D scene starts at native resolution on hardware. Desktop Settings can enable MSAA and FXAA. The glass uses specular anti-aliasing and fades its clear coat at grazing angles, so thin silhouettes don't sparkle.
- **Theme.** Every colour and light level lives in `scene/Theme.h` (`Theme::light()`, `Theme::dark()`). Switching calls `Shell::setTheme`: the environment (sky, reflections, sun) is regenerated, and every other component recolours itself through its `setTheme()`, without rebuilding anything. Each theme has its own landscape in `Background`: one is shown at a time. The retro sun and the stars are baked into a 3072 px sky with its own 1024 px cubemap so they stay crisp. In the dark theme the fog stops short of the sky, so the night sky stays dark.
- **Glass and the sun.** The glass cubes are on their own light channel: they take the environment's reflections but not the directional sun, whose highlight on a perfectly smooth face would bloom into a white blob.

## Notes / limitations

- Status icons are launchers. Wi-Fi, Bluetooth and volume icons do not display live device state.
- The app links Homebrew's SDL3 dylib, so the bundle is for local use and is not redistributable as is.
