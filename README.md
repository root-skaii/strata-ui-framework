# strata

A fast, zero-allocation-in-steady-state immediate-mode UI framework in modern C++ with **Direct3D 11**, **Direct3D 12**, **OpenGL 3.3+**, **Vulkan**, **WebGPU**, **Metal**, and **CPU software** backends - plus multi-viewport support and in-game overlays.

> **Work in progress:** core widgets and backends are settling, while experimental integrations (OpenXR / OpenVR) may change.

## **Live WebGPU Demo** >> https://root-skaii.github.io/strata-ui-framework/

[**Features**](#why-strata) · [**Screenshots**](#screenshots) · [**Backends**](#backends--platforms) · [**Benchmarks**](#benchmarks) · [**Quickstart**](#quickstart) · [**Build**](#build--test) · [**Docs**](#documentation)

![Strata Showcase overview with responsive two-pass layout, per-corner SDF geometry, live frame-budget plot, and syntax-highlighted C++23 code editor](docs/screenshots/home.png)

## Why strata?

- **Zero heap traffic in steady state** - geometry buffers use reserved virtual memory (`vmem_array`) committed in 64 KiB chunks; unchanged frames hash identical and let hosts sleep (`ui.can_idle()`).
- **Universal per-corner SDF surfaces & refractive glass** - one quad per panel evaluates round, 45° chamfer, G2 squircle, scoop, or sharp corners per vertex, selective border sides, dashed strokes, Gaussian (`erf`) and inset shadows, gradients, and refractive frosted-glass blur directly in the shader.
- **Two-pass Flexbox/Grid layout & motion** - zero-heap `layout_solver` with `@container`-style auto-fit grids (`grid_min_col`), responsive breakpoints, closed-form analytical springs (`animate_spring`), and 4-DOF FLIP transitions (`animate_rect`).
- **Universal graphics & platform reach** - C++20 concept-driven backends (`D3D11`, `D3D12`, `OpenGL 3.3+`, `Vulkan`, `WebGPU/WASM`, `Metal`, `CPU software`, `Null`) with Win32, GLFW, and SDL3 platform adapters plus a ready-made multi-backend `strata::app` host.
- **Built-in pro-tool widgets & semantic UX auditing** - docking & tear-off multi-viewport OS windows, syntax-highlighted code editor (`Ctrl+/`, find/replace), node graph editor, interactive charts & heatmaps, timeline/sequencer, Bezier curves, rich text, 100k-row virtualized tables, and an opt-in semantic UI tree with automated overlap/contrast auditing (`--audit`).
- **Perceptual OKLCH theming & lean static footprint** - built-in OKLCH / APCA theme generator (`themes::generate`) with `.theme` hot-reload, SDF glyph baking, UTF-8/RTL/IME, zero-dependency SVG paths, no exceptions, no RTTI, static library only, `<windows.h>` kept out of public headers.

## Screenshots

Captured from the shared showcase (`strata_sandbox --scene NAME --theme THEME --shot FILE` - identical UI runs live in the browser via WebGPU in [`web/`](web/)).

![Surface Studio - Prism Liquid Glass](docs/screenshots/surfaces_prism.png)
**Surface Studio (Prism Liquid Glass)** - per-corner round, chamfer, G2 squircle, and scoop SDF shapes, selective borders, dashed strokes, recessed wells, inset neon glow, refractive frosted glass, analytical springs, and FLIP magic-move transitions

| | |
|---|---|
| ![Home Light](docs/screenshots/home_light.png)<br>**Home (Light Theme)** - adaptive light polarity, live frame-budget telemetry curve, one-click theme switcher, and live syntax-highlighted C++23 code editor | ![Surface Studio - Tactical HUD](docs/screenshots/surfaces_tactical.png)<br>**Surface Studio (Tactical HUD)** - chamfered corners with sharp top-right mask (`corners::tl \| corners::br \| corners::bl`), Gaussian shadows, and live scoped `ui.with_corners()` overrides |
| ![Responsive Layouts](docs/screenshots/layouts.png)<br>**Responsive Layouts (Nord)** - two-pass `layout_solver` with auto-fit grid columns (`grid_min_col`), live simulated container width, sidebar splits, and centered sheets | ![Docking Studio](docs/screenshots/docking.png)<br>**Docking Studio (Tactical)** - drag-and-drop split/tab/float workspace with scene hierarchy, viewport, and property inspector |
| ![Core Controls](docs/screenshots/controls.png)<br>**Core Controls (Dracula)** - switches, sliders, range sliders, drag vectors, rotary knobs, color pickers, tags, collapsible trees, and sortable virtualized tables | ![Theme Lab](docs/screenshots/themes.png)<br>**Theme Lab (Obsidian)** - 12 built-in themes plus an interactive Custom Theme Builder with live preview and `.theme` config export |

## Backends & platforms

| Category | Supported | Status |
|---|---|---|
| **GPU Renderers** | Direct3D 11 (`d3d11_renderer`), Direct3D 12 (`d3d12_renderer`), OpenGL 3.3+ (`gl_renderer`), Vulkan 1.0+ (`vulkan_renderer`), WebGPU (`wgpu_renderer` - Dawn / WASM) | Tested (Windows / Linux / Browser) |
| **Apple GPU** | Metal (`metal_renderer` - macOS / iOS) | Compile-tested (macOS CI) |
| **Headless Renderers** | CPU Software (`software_renderer` with partial damage-rect redraw), Null (`null_renderer` validator) | Tested (CI + golden suite) |
| **Platform Adapters** | Win32 (`win32_platform` + IME + file drop), GLFW (`glfw_platform`), SDL3 (`sdl3_platform`), ready-made `strata::app` (D3D11 / OpenGL / Vulkan) | Tested (Win32) / Header-only (GLFW, SDL3) |
| **In-Game Overlays** | Direct3D 11/12 (DXGI vtable), OpenGL (`SwapBuffers` IAT), Vulkan (`VK_LAYER_strata_overlay`) | Tested (Windows) |
| **VR / XR Overlays** | OpenXR (`xr_session`), OpenVR (`vr_overlay`) | Experimental (not hardware-tested, off by default) |

All shaders are compiled at build time (DXBC / SPIR-V) or embedded as WGSL / MSL / GLSL - zero runtime shader compiler dependencies.

## Benchmarks

Measured with `strata_bench` (`x64-dev`, MSVC Release without LTO, 400 steady-state frames after 10 warmup frames, headless `null_renderer`):

| Scenario | Median (µs/frame) | Vertices | Draw Cmds | Steady Heap Allocs | `can_idle()` |
|---|---:|---:|---:|---:|---|
| `inspector_25_widgets` (typical tool panel) | 9.7 | 588 | 2 | **0** | yes |
| `workspace_4_panels` (4-panel studio layout) | 18.5 | 1310 | 6 | **0** | yes |
| `table_100k_rows` (virtualized 4-column table) | 29.0 | 1830 | 1 | **0** | yes |
| `dense_1k_widgets` (1,000 interactive controls) | 175.8 | 846 | 2 | **0** | yes |

Reproduce locally: build `strata_bench` (`STRATA_BUILD_TESTS=ON`) and run `build/x64-dev/bin/strata_bench.exe`. `ctest` also runs `strata_bench_smoke` to verify the zero-allocation and idle invariants.

## Quickstart

```cpp
auto ui = strata::context::create().value();
strata::win32_platform platform;  platform.attach(hwnd); // or glfw_platform / sdl3_platform

strata::d3d11_renderer renderer;  // or d3d12_renderer / gl_renderer / vulkan_renderer / wgpu_renderer
renderer.create(device, device_context, ui.font());
ui.release_font_pixels();

// per frame
if (strata::run_frame(ui, platform, [&](strata::context& ui) {
        if (auto w = ui.window("Inspector", {24, 24}, 320.0f)) {
            ui.textf("{:.1f} fps", fps);
            ui.checkbox("Enabled", enabled);
            ui.slider("Speed", speed, 0.0f, 4.0f);
            if (ui.button("Reset")) { speed = 1.0f; }
        }
    })) {
    renderer.render(ui.render_data());
}
```

Or pull `strata` into any CMake project with `FetchContent` (also packaged as a vcpkg overlay port in [`packaging/vcpkg/`](packaging/vcpkg/vcpkg.json)):

```cmake
include(FetchContent)
FetchContent_Declare(strata GIT_REPOSITORY https://github.com/root-skaii/strata-ui-framework.git GIT_TAG main)
set(STRATA_MINIMAL ON CACHE BOOL "" FORCE) # core + software/null only; enable STRATA_BUILD_OPENGL / VULKAN / DX11 as needed
FetchContent_MakeAvailable(strata)
target_link_libraries(my_app PRIVATE strata::strata)
```

For complete copy-pasteable projects, see [`examples/minimal_app/`](examples/minimal_app/) (desktop `strata::app`) and [`examples/minimal_overlay/`](examples/minimal_overlay/) (in-game DLL via `strata::overlay`).

## Build & test

Requires CMake 3.28+ and a C++23/latest compiler (MSVC, `clang-cl`, GCC, Clang, or Emscripten).

| Platform / Tool | Command |
|---|---|
| **Windows (MSVC / `clang-cl`)** | `.\build_vs.cmd x64-release` (fast iteration: `x64-dev`; Clang: `x64-clang-release`) |
| **Visual Studio** | `cmake --preset vs2022` and open `build/vs2022/strata.sln` |
| **Linux (headless + OpenGL)** | `cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/linux` |
| **WebAssembly (Emscripten)** | `emcmake cmake --preset wasm-release && cmake --build build/wasm-release` (serves `build/wasm-release/web/index.html`; auto-deployed to GitHub Pages by `.github/workflows/pages.yml`) |
| **Headless tests** | `ctest --test-dir build/x64-release -LE gpu --output-on-failure` |

Key CMake options (`-D<OPT>=ON|OFF`):

- **Backends:** `STRATA_BUILD_DX11`, `STRATA_BUILD_DX12`, `STRATA_BUILD_OPENGL`, `STRATA_BUILD_VULKAN`, `STRATA_BUILD_WEBGPU`, `STRATA_BUILD_METAL`, `STRATA_BUILD_OPENXR`, `STRATA_BUILD_OPENVR`
- **Components:** `STRATA_MINIMAL`, `STRATA_BUILD_SANDBOX`, `STRATA_BUILD_WEB_DEMO`, `STRATA_BUILD_OVERLAY`, `STRATA_BUILD_TESTS`, `STRATA_BUILD_FUZZERS`
- **Build:** `STRATA_STATIC_CRT`, `STRATA_LTO`, `STRATA_FAST_MATH`, `STRATA_AVX2`, `STRATA_WERROR`, `STRATA_PCH`, `STRATA_DIAGNOSTICS`, `STRATA_ASAN`

## Documentation

| Guide | Covers |
|---|---|
| **[Widgets & Layout](docs/widgets.md)** | Controls, inputs, tables, trees, docking, multi-viewport, timeline/sequencer, Bezier curves, property grid, charts/heatmaps, code editor, rich text, node editor |
| **[Architecture & Styling](docs/architecture.md)** | Zero-heap design, SDF shapes & acrylic blur, DPI & SDF fonts, SVG path icons, themes & hot-reload, keybinds/config, idling, diagnostics, footprint |
| **[Backends & Platforms](docs/backends-and-bindings.md)** | D3D11/12, OpenGL, Vulkan, WebGPU, Metal, software partial redraw, Win32/GLFW/SDL3, `strata::app`, sandbox CLI |
| **[In-Game Overlays](docs/overlays.md)** | D3D11/12 DXGI hook, OpenGL IAT hook, Vulkan explicit layer (`VK_LAYER_strata_overlay`), runtime scaling, and experimental OpenXR / OpenVR |
| **[Changelog](CHANGELOG.md)** | Release notes and version history |

## Repository layout

```text
strata/     static library (strata::strata) + optional app host (strata::app)
examples/   standalone FetchContent starter projects (minimal_app, minimal_overlay)
showcase/   shared showcase library (strata_showcase: Home, Layouts, Surfaces, Controls, Themes; desktop + web)
sandbox/    desktop showcase host & test harness (D3D11, D3D12, OpenGL, Vulkan, software, VR)
web/        browser WebGPU + WASM live showcase (shares strata_showcase, with CPU software fallback)
overlay/    in-game overlays (DXGI D3D11/12, OpenGL IAT, Vulkan explicit layer, injector)
packaging/  vcpkg overlay port
docs/       detailed documentation and screenshots
cmake/      options, compiler flags, HLSL / SPIR-V embedding, package config
tests/      self-tests, benchmarks, offscreen GPU tests, fuzz targets
```

## Built with strata

- **[PrismFS](https://github.com/root-skaii/prism-file-suite)** - Fast, dual-pane Windows file explorer with tabs, instant search, virtualized 200k-file folders, Quick Look, disk usage treemap, and Git status badges.

## License

Licensed under the [MIT License](LICENSE).

## Acknowledgments

Portions of this project's documentation and code were developed with assistance from Claude (Anthropic) and Gemini (Google). Design decisions, architecture, and direction are the author's own.
