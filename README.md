# Filament Desktop

A 3D desktop shell / window-manager prototype rendered with [Filament](https://github.com/google/filament).
It is meant to become a Wayland compositor; for now it runs as a macOS app with mock windows.

- **Background (light):** under water on a sunny day, Frutiger Aero style. Looking slightly up through clear teal water over smooth dunes. The rippling water surface overhead is lit by the sun, with bright webs of light, Snell's window and the sun itself shimmering through it, and fades into the distance. Shafts of sunlight fan down through blue murk towards the horizon. The smooth sandy floor (a real sand texture, with big, never-repeating caustics drifting over it) turns water-blue with distance. Air bubbles leave the sand tiny and grow as they wobble up to the surface, each a clear refracting lens that warps what is behind it. There's a gentle mouse parallax.
- **Dark mode:** the moon/sun switch in the top bar flips to a retrowave night drive, live. A navy starry sky with a magenta horizon, a small striped orange-to-pink sun sinking into the ground, and a neon grid road scrolling towards you forever. Low-poly wireframe mountains stream past on both sides of the road, fading in quickly as each one appears on the horizon, and the parallax still follows the mouse. Windows go black, text white, the accent hot pink. Open windows, the dock and the corner cube keep their state.
- **Top bar:** flat, just its elements floating over the wallpaper: desktop numbers with a pill on the selected one (it eases between desktops with easeOutExpo), the focused app's name and menus, and on the right the theme switch, search, battery, Wi-Fi, control centre and a live clock. A frosted slab behind them can be switched back on (`kShowSlab` in `TopBar.cpp`).
- **Dock:** white "liquid glass" cubes hanging above the bottom edge, with no shelf (`kShowShelf` in `Dock.cpp` brings it back). The custom shader refracts what's behind it in screen space. On the active cube in the corner, each face (front, back and the side walls) is clear in the middle, and towards its borders the content stretches and rolls like the rim of a liquid-glass panel. Each cube is the app-icon squircle extruded straight back, like the windows: rounded only in its outline, with crisp edges. A mirror clear coat and a rim light slide over the glass as the cubes turn and lean towards the pointer. Each icon is a billboard inside its cube, so it always faces the camera. The apps are Linux ones (Files, Chrome, Firefox, Ghostty, VS Code, Docker, Obsidian, Blender, Spotify, Discord, Telegram, Settings, Trash). Their icons come from the Papirus icon theme, as a Linux desktop would show them: each app's own logo, no squircle tile, since the cube already gives it one. Without the icons, the dock falls back to generated art. The dock magnifies under the pointer like macOS, shows tooltips, and marks running apps with dots.
- **Focused app:** its cube jumps out of the dock to the bottom-left corner, grows and keeps spinning there; the liquid edge stretch is only on this cube. When focus moves on, it flies back.
- **Windows:** 3D slabs with a title bar and flat traffic lights, floating without a drop shadow (`kWindowShadow` in `WindowLayer.cpp`). They grow out of their app's cube when opened, shrink back into it when closed or minimized, lift and tilt while you drag them, and resize live without stretching their rounded corners. Each window shows its app's content pixel for pixel (see *Window content* below). For now the content is mock app UI drawn with real text (terminal, file manager, editor, browser, music player, notes) in the desktop's light or dark scheme. A screenshot at `Resources/screens/<app id>.png` in the app bundle replaces an app's mock.

## Build & run

Requires Xcode command line tools, CMake, Ninja and SDL3 (`brew install cmake ninja sdl3`).

```sh
./scripts/fetch-filament.sh            # once: prebuilt Filament v1.81.2 -> third_party/filament
./scripts/fetch-icons.sh               # once: dock icons (Papirus theme, GPL-3.0) -> assets/icons
cmake -S . -B build -G Ninja
cmake --build build
open build/FilamentDesktop.app         # or run build/FilamentDesktop.app/Contents/MacOS/FilamentDesktop
```

Materials in `materials/*.mat` are compiled by `matc` during the build and copied into the bundle, along with the icons in `assets/icons` (not committed; fetched by the script).

## Using it

| Action | How |
| --- | --- |
| Open an app | Click its cube in the dock (⌥-click: start it fullscreen, as a game would) |
| New window of the focused app | Click the spinning corner cube (or its empty dock slot), or ⌘N |
| Focus / raise | Click a window, or the app's cube |
| Move a window | Drag its title bar (a maximized window restores while dragging) |
| Resize | Drag any edge or corner |
| Close / minimize | Red / yellow traffic light, or ⌘W / ⌘M |
| Fullscreen | Green traffic light, or ⌃⌘F. To leave, touch the top edge: the title strip slides down with the traffic lights, then click green |
| Maximize (fill the area between menu bar and dock) | Double-click the title bar, or ⌘F |
| Restore a minimized window | Click its app in the dock |
| Switch desktop | Click a pill in the top bar, Ctrl+1…4, or Ctrl+← / → |
| Move window to next/prev desktop | Ctrl+Shift+← / → |
| Unfocus everything | Click the empty desktop |
| UI scale (like display scaling) | ⌘+ / ⌘− / ⌘0 |
| Light / dark mode | The moon / sun switch in the top bar |
| Quit | ⌘Q |

Dev flags: `--autoplay` runs a scripted demo through the real input handlers (open apps, drag, minimize, switch desktops, close, resize, maximize, dark mode, fullscreen and back). `--launch spotify` starts an app right away; `--launch spotify:fullscreen` starts it as an app that asks for fullscreen itself. `--fullscreen` runs the whole desktop fullscreen on the Mac. `--screenshot out.png --at 2,5.5 --quit` writes PNGs of the output at those times. `--size 1280x800` sets the window size. `FD_PERF=1` prints the frame rate, the GPU time per frame and how much of it ran in direct mode. `FD_DARK=1` starts in dark mode.

## Architecture

```
src/
  wm/          WindowManager: stacking, focus, workspaces, geometry policy. No rendering.
  compositor/  ClientBackend interface (the Wayland seam) + MockBackend
  scene/       Filament side: Gfx (materials, meshes, textures), Environment (IBL/sky/sun),
               Background, Dock, TopBar, WindowLayer, Theme, Screen (points <-> world mapping)
  platform/    Rasterizer interface (text, SF Symbols, icon art) + macOS CoreText/AppKit impl
  app/         Shell: renderer setup, input routing / hit-testing, shortcuts, mock data
materials/     Filament materials: glass_cube, frosted, window, content, depth_only, sprite, shadow, lit_color, terrain,
               wire (neon wireframe mountains), bubble, water_surface
```

- **Coordinates.** The WindowManager works in logical points with a top-left origin, as a compositor does. `Screen` maps points to world space: the camera's distance is chosen so the z = 0 plane fills the output, and anything at depth z is scaled by `(D - z) / D`. Every UI element therefore keeps its exact on-screen footprint whatever its depth, and hit-testing stays in 2D.
- **Reconciliation.** Each frame the scene reads WindowManager state and animates towards it. Windows appearing, disappearing or getting minimized all go through this one path.
- **Glass cubes.** The icon is an alpha-tested billboard in the opaque pass. The cube is a refractive (screen-space) renderable drawn after that pass, so it lenses the icon and the wallpaper. The cube mesh (`makeExtrudedSquircle`) is a superellipse (n = 5, the continuous-curvature corner Apple uses) extruded to a unit cube. Only the front and back refract; the sides pass light straight through, so a turned cube never shows a ghost copy of its icon. The edge stretch is a shading-normal roll towards the squircle outline, computed from object-space position in the material. It affects refraction and highlights but not geometry.
- **Windows.** A macOS rounded rectangle extruded straight back (`ExtrudedRoundedRect`): flat front and back, side walls at right angles, crisp edges.
- **Window content.** Client pixels never go through the 3D pipeline's tone mapping, bloom or supersampling. A second Filament view (`Shell::mOverlayView`, with its own small scene) draws only the content quads, at native resolution with post-processing off, over the finished frame. The texture is sRGB and the content material encodes it straight back, so the screen receives the client's exact bytes. Depth-only stand-ins of the window slabs, dock cubes and tooltip hide content wherever those are in front. A settled window has no tilt and sits on whole device pixels, and its slab is scaled for the depth of its front face, so the content is exactly one texel per pixel at any depth. The slab keeps a lit copy of the content in the main view, for the glass cubes to refract.
- **Fullscreen and direct mode.** A fullscreen window covers the whole output, with no decorations, in front of the dock and menu bar. Clients get the full screen size, and can ask for fullscreen themselves (`WindowManager::setFullscreen`, which `xdg_toplevel.set_fullscreen` maps to). Once it has settled on top of the current desktop, the shell enters direct mode. The 3D view is not rendered, and the background, dock and menu bar stop updating. Only the overlay view draws, opaque and limited to that window's layer, so the screen gets just the app's pixels. Measured with Spotify on the M4 at 120 Hz, the shell's GPU time per frame drops from about 5.9 ms (light) / 3.1 ms (dark) windowed to about 0.4 ms fullscreen. The next step on Linux is handing the client's buffer straight to the display (direct scanout), skipping even that.
- **Layers.** The landscape is scaled about the camera (`kDepthScale`). The picture is unchanged, but every part of it sits far behind the UI, so the dock and windows can never intersect it.
- **Anti-aliasing.** MSAA and FXAA are off. Displays under 1.5× density get 1.5× supersampling instead. The glass uses specular anti-aliasing and fades its clear coat at grazing angles, so thin silhouettes don't sparkle.
- **Theme.** Every colour and light level lives in `scene/Theme.h` (`Theme::light()`, `Theme::dark()`). Switching calls `Shell::setTheme`: the environment (sky, reflections, sun) is regenerated, and every other component recolours itself through its `setTheme()`, without rebuilding anything. Each theme has its own landscape in `Background`: one is shown at a time. The retro sun and the stars are baked into a 3072 px sky with its own 1024 px cubemap so they stay crisp. In the dark theme the fog stops short of the sky, so the night sky stays dark.
- **Glass and the sun.** The glass cubes are on their own light channel: they take the environment's reflections but not the directional sun, whose highlight on a perfectly smooth face would bloom into a white blob.

### Plugging in Wayland

Implement `ClientBackend` as a `WaylandBackend`:

1. **Set up the display.** Run a `wl_display` and add its event-loop fd to the frame loop. Do the event processing in `dispatch()`.
2. **Map toplevels to windows.** On `xdg_toplevel` creation call `WindowManager::addWindow`; on destruction call `removeWindow`. Then implement `configure`, `setActivated` and `requestClose` with `xdg_toplevel.configure` and `xdg_toplevel.close`. The WindowManager already calls these through its hooks.
3. **Show client buffers.** Import each committed buffer into a `filament::Texture`: on Linux, an `Texture::import` of a dmabuf or EGLImage, or a CPU upload for `wl_shm`. Return it from `contentTexture()` (a new texture object for each new size). The overlay view then shows it 1:1, and `setOutputScale` / `setPreferDark` give clients the buffer scale and colour scheme to render for. `MockBackend` shows the whole flow with drawn mock content.
4. **Route input.** `pointerMotion`, `pointerButton` and `key` are already called with surface-local coordinates. Forward them to `wl_pointer` and `wl_keyboard`.
5. **Change the host.** On Linux, swap SDL+Metal for DRM/KMS (or a nested Wayland window) and replace `MacRasterizer` with FreeType + an icon theme.

## Notes / limitations

- Menus and status items are mock data. The battery drains slowly, then charges back up.
- The app links Homebrew's SDL3 dylib, so the bundle is for local use and is not redistributable as is.
