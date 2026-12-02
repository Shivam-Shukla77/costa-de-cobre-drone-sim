# Costa de Cobre // Las Negras Drone Runner

Custom C++17 / Raylib / R3D quadcopter flight game and telemetry sandbox set over real Las Negras coastal elevation data (`36.8783°N, -2.0044°W`) with RAGE-inspired sliding-window terrain streaming, RK4 aerodynamics, Blender-rigged animated world props, custom TTF Sun-Bleached Almería Avionics UI, and a Raspberry Pi 3A+ (`--pi`) forward-lite rendering preset.

## Core Architecture

- **Sliding-Window Terrain Streaming (`src/engine/world_streamer.*`)**: Loads `las_negras_dem.bin` (`257×257` coastal elevation grid) and blends into procedural Mediterranean ridges/canyons across `64m × 64m` chunks (`512` tris/chunk), dynamically loading and evicting chunks + colliders + `WindVolume`s + `WorldEncounter`s around the aircraft.
- **RK4 6-DOF Flight Physics & Control (`src/engine/physics_engine.*`, `control_engine.*`)**: Classical 4th-order Runge-Kutta rigid-body integration (`1/120s` sub-stepping), unit quaternion kinematics, anisotropic rotor H-force drag, blade-flapping torque, Effective Translational Lift, ground/water cushion effect, and terrain-cleared AI waypoints.
- **Dual-Path Render Engine (`src/engine/render_engine.*`)**:
  - `BALANCED` / `HIGH_PBR`: `r3d` deferred PBR with frustum culling, `R3D_DrawModelInstanced`, `R3D_DrawAnimatedModelInstanced`, render scaling (`0.75x` / `1.0x`), and throttled shadow updates.
  - `PI_3A_TURBO` (`--pi`): Lightweight `BeginMode3D` forward-lite renderer with runtime GLSL (`#version 100` / `120` / `300 es` / `330`), zero HDRI/shadow/G-buffer overhead for Raspberry Pi 3A+ / VideoCore IV / integrated GPUs.
- **Blender-Rigged Props & Asset Loader (`src/engine/model_loader.*`, `prop_animator.*`, `build_animated_props.py`)**: Dynamically loads `.glb` drones and props (`rf_relay_dish`, `lighthouse_tower`, `trawler_boat`, `coastal_palm`, `race_gate`), driving pooled & instanced `R3D_AnimationPlayer` clips cleanly.
- **Custom Almería Avionics UI (`src/engine/ui_engine.*`)**: Rendered exclusively with loaded TTF fonts (`space_grotesk_bold.ttf`, `jetbrains_mono_med.ttf`), brass-riveted copper panels, analog airspeed/capacitor dial, `[U]` Field Workbench upgrade shop, and `[T]` live profiler/PID drawer.
- **Live IP Telemetry GCS (`src/engine/comm_engine.*`, `telemetry_server.py`)**: Streams 20 Hz UDP telemetry packets (`127.0.0.1:14550` / command RX `14551`) to an HTTP dashboard (`http://127.0.0.1:8080`).

## Build Instructions

### Prerequisites
- Clone with submodules (`r3d` + vendored `raylib` and `assimp`):
  ```bash
  git clone --recursive <REPO_URL>
  ```
- First build `r3d` (Desktop GL3.3):
  ```bash
  cmake -S r3d -B r3d/build -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build r3d/build
  ```

### Windows (MSYS2 UCRT64 + Ninja)
```powershell
cmake -S . -B build_game -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_game
```
Output executable runs from `r3d/build/bin/quad_game.exe`.

### Raspberry Pi 3A+ / ARM Linux Build Option
```bash
cmake -S . -B build_game -DCMAKE_BUILD_TYPE=Release -DQUAD_PI_BUILD=ON -DQUAD_PI_LOW_SPEC=ON
cmake --build build_game -j4
./r3d/build/bin/quad_game --pi
```

## Runtime Flags & Controls

- `--pi` / `--turbo` / `--low-spec`: Start in `PI_3A_TURBO` forward-lite mode (minimal RAM/VRAM, no MSAA/HDRI/shadows)
- `--balanced` / `--high`: Start in `BALANCED` (`0.75x` PBR) or `HIGH_PBR` (`1.0x` + SSAO/Bloom)
- `--smoke-frames <N>` / `--hidden`: Headless/automated N-frame exit check

| Key | Action |
|---|---|
| `W / A / S / D` | Pitch & Roll |
| `Space` / `Left Ctrl` (`Z`) | Climb / Descend |
| `Q / E` | Yaw Left / Right |
| `1 / 2 / 3` | Hover / Sport / Acro mode |
| `Shift` | Boost (charged by Skim-to-Charge, free in Solar Overdrive) |
| `U` | Open `[U]` Field Workbench upgrade shop |
| `T` | Toggle `[T]` Live Profiler, PID Tuner & Quality Switcher |
| `C` (`F`) | Cycle Camera (`Chase`, `FPV Cockpit`, `Free Orbit`) |

## Telemetry Dashboard
```bash
python telemetry_server.py
```
Then open `http://127.0.0.1:8080` while running `quad_game.exe`.
