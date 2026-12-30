# Raytrail

[![CI](https://github.com/Vasco-Alves/raytrail/actions/workflows/ci.yml/badge.svg?branch=dev)](https://github.com/Vasco-Alves/raytrail/actions/workflows/ci.yml?query=branch%3Adev)

**A lab for learning how a path tracer makes an image, built on [raylib](https://www.raylib.com/). Build a scene, watch it trace on the CPU or the GPU, and open any pixel to see how it formed. The same scene also plays as a game.**

> Version 2.3.0 · C++23 · MIT · Windows (primary), Linux (built and tested on every push; the editor itself, only lightly), macOS (experimental: CPU path tracing only — Apple's OpenGL has no compute shaders)

![The editor in Render mode: a pixel's paths over the image in the Path Inspector, and in 3D in the Trail View](docs/images/editor_hero.png)

Raytrail was called Mini Engine Raylib up to version 1.1.1; that repository is archived.

## Learn and Create

The hub asks how you want in, and the menu bar switches between the two at any time, on the same project:

- **Learn** — a course, from the geometry of the plane to how a path tracer makes an image, a step at a time: forty-eight lessons in seven parts. *Geometry in 2D* (points and coordinates, vectors, adding and scaling them, length and direction, the dot product, lines, rays and segments, circles, and where a ray meets a circle) and *Space and transforms* (three dimensions, the cross product, what a matrix does, rotation and scale, translation, local and world, from space to the screen) are pages: figures that move by themselves and can be dragged, some of them in 3D and turned by dragging, formulas typeset, and an exercise in each lesson that checks itself as you let go, with a new target each time to practise on. *Ray tracing* builds a ray tracer up the way *Ray Tracing in One Weekend* does (one ray per pixel, surface normals, many objects, antialiasing, diffuse surfaces, metal, glass, placing the camera, defocus blur), with figures and exercises of the same kind, and most of its lessons in the lab. *Light* goes on in the same way (shadows and direct light, how much light, the sky as a light, light that bounces, the rendering equation), from a shadow ray to the equation every path tracer estimates, with an HDR sky's map, its sun and its importance sampling taken from the path tracer's own code. *Less noise* follows it (noise and the Monte Carlo method, importance sampling, multiple importance sampling, Russian roulette, filtering the noise), from π guessed with random points to a filter for the noise that is left, each idea a figure beside the lab where the path tracer does it. *Speed* comes next (rays and boxes, the BVH, building the tree, trees in trees), from the test of a single box to a scene of a million triangles, with a ray's walk down the tree to follow in a figure and in the scene itself. In *Graphics programming*, the last, you write the code, in Lua, a few lines at a time: first a small ray tracer (an image is a function, a ray and a sphere in code, a small ray tracer), then the way games draw, with triangles (from triangles to pixels, inside a triangle, what is in front, a vertex's journey, a pixel's colour, shadows without rays), and at the end one beside the other, on the same scene (two ways to draw). The picture appears as you type, with checks that say what is wrong, and beside your lines come Raytrail's own, in GLSL. A lesson in the lab has its page beside its scene, every step setting the lab up for what it says: the scene, the camera, the view, the techniques, the pixel the Path Inspector follows, the Trail View. Lessons end with what to read or watch next, a click away in the browser; *Open in Create* takes a lesson's scene over to Create as it is. Progress is kept, exercises solved too, and Continue goes on where you left off. From the hub, Learn works in a project of its own, made next to the executable the first time.
- **Create** — the editor: build scenes, light them, path-trace them, animate them and render them to images and videos.

Learn keeps a layout of its own, and when you go back to Create its scene, settings and camera come back. **File > New Project, Open Project, Open Recent and Close Project** move between projects and back to the hub, asking first about unsaved changes. Lessons are JSON files in `editor/assets/lessons`, ordered by `course.json`: the format is in `editor/include/editor/learn/lessons.hpp`, and the `lessons` test checks every lesson shipped. Where the course goes next: [docs/LEARNING.md](docs/LEARNING.md).

**In English and in Spanish.** The editor and the course come in English and in Spanish (castellano): the first time in the system's language, if it's one of them, and then the one you pick with the button beside the version on the hub, or **View > Language**. A language is a file of the editor's words, `editor/assets/lang/<code>.json` (the English words, and its own for them), and a folder of the lessons' words beside them, `editor/assets/lessons/<code>` (one file per lesson, its words only: the scenes, figures and setups stay the lesson's own). The `i18n` test reads the editor's sources for every word they show and checks each has a translation that keeps its `%d`s and `%s`s in order; the `lessons` test checks every lesson is translated whole, with its formulas, links and exercise targets as they were. Another language is a file and a folder more.

## The lab

Render mode is where the path tracer works in the open:

- **Path Inspector** — pick a pixel and see one of its paths drawn over the image: the camera ray, each bounce, the shadow rays toward the lights, and what happened at every vertex: the surface, the lights it sampled, the bounce it chose and what each step added to the pixel. Play it back ray by ray, each step explained, among the faint paths of the pixel's other samples. Click a ray to see all its properties (where it goes, how the tracer chose it, what it carries and what it brings back), or a point where the path bounced to see the light arriving there and what it sends on toward the camera. Or pick a point of the world and see the paths that leave it: the shape of its lobe, and the Monte Carlo estimate of the light it sends back settling sample by sample.
- **Trail View** — the same paths in 3D, from a camera of your own: the scene, the rays, and the render camera with its image on the image plane and the camera ray through the picked pixel, which from the render camera itself is a single point. Orbit it, fly it like the Scene View's camera, or let it follow the ray as the path plays.
- **The BVH at work** — take any ray of a path, a camera ray, a bounce or a shadow ray, and watch how the BVH finds what it hits, box by box: the root's box around the whole scene, how each box splits in two, the nearer half first and the other kept on a stack for later, the halves the ray misses left out with everything in them, the shapes of a leaf tested one by one, and once a hit is found, every box beyond it passed over. A model's triangles have a BVH of their own, walked inside it. A shadow ray stops at the first opaque surface it meets, nearest or not. The walk is recorded from the tracer's own query, so it counts exactly what the BVH Cost view shows.
- **Light by bounce** — the image made of the light of some bounces only: the direct light, then what each bounce ray brings back. Watch it build up bounce by bounce, or see one bounce alone, and read how any pixel's light splits between them.

  ![The demo scene's light, bounce by bounce](docs/images/light_by_bounce.jpg)
  *The direct light (bounce 0), most of it from the sun in the sky's map; bounce 1 alone, the reflections in the metals and the blue of the sky on every surface; bounce 2 alone, much dimmer, the light through the glass and colour bleeding off the spheres and the dragon; and all of them added up: the image.*

- **Techniques, side by side** — switch next event estimation, cosine-weighted bounces, the Russian roulette, multiple importance sampling, evenly spread random numbers and the BVH, and split the view to compare one both ways: each converges to the same image, with another noise or speed (with three exceptions, all without next event estimation: point and directional lights, which no ray can hit; a sun in the sky's map, which a bounce hits so rarely that the firefly clamp takes its light for noise; and the bright spots where curved glass gathers the light of what glows, which only the bounces show, since shadow rays go through glass in a straight line). Without the BVH every ray tests every shape: the very same image, pixel for pixel, at another cost. On the demo scene's dozen shapes it makes little difference; with 400 spheres it is over ten times slower. The Path Inspector traces with the techniques of its pixel's side, so its paths show the difference too.

  ![Next event estimation on the left, off on the right](docs/images/techniques_split.jpg)
  *Next event estimation on the left, off on the right, after 256 samples. Over two thirds of the light on the open floor comes from the sun in the sky's map, and the shadow rays aim at it. Without them only about one bounce in 1,800 happens to hit it, and the firefly clamp cuts that flash down: the right side is left with the blue of the sky, a third of the light, and more noise.*

- **With the noise filter and without it** — the same samples on both sides of the line, smoothed on one of them (*Noise filter*, below), to see what it cleans and what it gets wrong.

  ![The demo at 4 samples per pixel: with the noise filter on the left, without it on the right](docs/images/noise_filter.jpg)
  *The same four samples per pixel on both sides, filtered on the left. What the filter can't tell from noise shows too: soft blotches on the balls and in the shadows, whose edges waver. With more samples, less of both.*

- **Rays beside triangles** — split the view between the path tracer's image and the same scene drawn as games draw it, with triangles, and drag the line across a mirror, a lamp or a shadow's edge to see what only rays bring. Each side says how long it takes your graphics card, and the triangles' can also show every triangle in a colour of its own, or how far each pixel is.
- **Debug views** — the surface normals, the base colours, the BVH's cost per camera ray, the number of bounces per path or how noisy each pixel still is instead of the image, each with a key to its colours and, under the mouse, the numbers behind every pixel. The noise view shows the error halving each time the samples quadruple, and with Compare, a technique's noise pixel by pixel.
- **Made for videos** — all of it can be keyed on the timeline: the camera and the scene, the Trail View's camera, how far a path or a BVH walk has played back, how many of its samples show, the bounces of Light by bounce fading in one after another; and an animation can render the Trail View instead of the image.

### A first tour

1. On the hub, **Learn** is the guided way in. Or, in **Create**, make a project (every new one starts with the demo scene), press **RENDER** and look around:
2. In the **Path Inspector** panel, press **Pick a pixel** and click the blue cube: its paths fan out from the spot, one per sample. Press **Space** to play the path back, or step through it with **←/→**.
3. Click a ray to read its properties, or a numbered point to see the light arriving there. Under the ray's properties, **Walk the BVH** plays back how the BVH found what it hits.
4. Press the cube button for the **Trail View**: drag to orbit, hold the right button and use **WASD** to fly.
5. In **Raytracer Settings**, set **View** to *Light by bounce*; or under **Techniques**, set **Compare** to a technique and drag the line that splits the view.

## The three modes

| Mode | What it is | Frame pacing |
| --- | --- | --- |
| **EDIT** | Arrange the scene: gizmos, inspector, hierarchy, undo/redo | capped to monitor refresh; 10 FPS when left alone |
| **PLAY** *(green)* | The scene as a game: Jolt physics, Lua scripts, 3D audio | capped to monitor refresh |
| **RENDER** *(purple)* | The scene as film: progressive CPU/GPU path tracing | uncapped — every frame is a sample |

Switching is one click on the toolbar; the viewport frame, toolbar badge and window title show which mode you're in, and Edit and Render each remember their own panel layout (`Layout > Per-Mode Layouts`).

One scene description, many consumers: the ECS is the single source of truth, and the real-time rasterizer, the path tracer, the physics simulation, the scripting runtime and the animation system are all just different systems reading the same scene.

## Features

### Engine core

- **ECS** — entities are plain data; systems iterate component pools ([mini-ecs](vendor/mini-ecs)).
- **Component registry** — one registration per component drives scene serialization, duplication, native-handle cleanup, undoable add/remove *and* animation.
- **Scene serialization** — scenes are JSON; projects have their own asset folders.
- **Lua scripting** — per-entity scripts with `start`/`update` callbacks and hot-reload ([sol3](vendor/sol3) + Lua).
- **Physics** — rigid bodies and box/sphere colliders via [Jolt](vendor/joltphysics), with collision callbacks into Lua, trigger volumes, and raycasts.
- **Audio** — sound effects and streaming music with simple 3D spatialization.

### Game side

- Real-time forward renderer that **lights a scene as the path tracer does** (the same linear colors, light units, GGX surfaces, exposure and tone curve), so it has the same colors while you edit it and once it is rendered, but for what takes following rays (light between objects, mirrors, glass): point + directional lights, **directional-light shadow maps** (PCF-filtered, camera-following, per-light toggle), and the scene's sky: its irradiance from every side in spherical harmonics, and with no directional light on, an HDR map's sun.
- Play mode runs the full simulation loop (scripts → physics → transforms) with pause and single-step controls.

### Path tracer

![The demo scene, path-traced: 1024 samples per pixel](docs/images/render.jpg)

- **Path tracer** (CPU and GPU compute backends with matching features): a GGX microfacet BRDF (metallic-roughness) sampled through its visible normals, next-event estimation with multiple importance sampling (of emitters and the sky's map), soft shadows from area lights, inverse-square falloff, glass with Fresnel + Beer–Lambert tinting (with per-material tint strength), depth of field with click-to-focus, exposure, firefly clamping, ACES tonemapping, progressive accumulation. Models look as smooth as in the real-time views: each triangle mixes the normals of its vertices.
- **The scene's sky** — a gradient from the horizon to the zenith, or an **HDR map**: a Radiance `.hdr` panorama of the whole sky (equirectangular), turned to taste, that the path tracer shows behind the scene, in mirrors and through glass, and that lights it from every side, sampled as a light where its light is (a sun converges about as fast as the gradient); with its intensity and an ambient fill (the map's average), saved with the scene (Raytracer Settings > Environment, with undo; pick a `.hdr` from the project or drop one from the Content Browser). The Scene View, the Camera Preview and the game's raster view show it behind the world as the path tracer does, and are lit by it: the sky's light from every side, and an HDR map's sun, shadows and all, while the scene has no directional light on. New projects come with one, from Poly Haven.
- **RT Play** — choose *Path tracer* in the menu beside the toolbar's **Play** and the scene plays through it in real time, built for retro/pixelated games: low internal resolution buys the per-frame samples, and a locked noise pattern turns residual grain into stable dithering, or the noise filter takes it away. Export Game can ship the same renderer (its *Path-Traced* option).
- **Noise filter** — off until you turn it on (Raytracer Settings > *Sampling*). It averages each pixel with those around it that show the same surface, their colours set aside, as long as they differ by no more than noise, and a few samples look like many more: with 4, the demo comes as near the finished image as it does with 60 without it, and a closed room as with 400. It works over the average of the samples and leaves them as they are, on the GPU, whichever backend traces: in the viewport, PNG exports, animations, RT Play and exported games. It has a price: fine reflections fade, and where little light arrives, as indoors, it leaves soft blotches, which move in an animation. With more samples, less of either. *Filtering the noise*, in Learn, builds it up a question at a time.
- **Feature toggles + quality presets** (Full / Lite / Flat) — turn off the *stochastic* features (indirect GI, soft shadows) and the image is noise-free at one sample per pixel, mirrors and sharp glass still intact, running at full framerate. The Flat preset (direct light + hard shadows) is a crisp, zero-noise renderer ideal for a simple game; presets and toggles ship with raytraced exports.
- **Watchdog-safe GPU dispatch** — large frames render in row bands so heavy exports can't trigger an OS driver reset.
- **The discrete GPU, and a window that stays alive** — on a laptop with two GPUs, the editor and the games it exports ask for the discrete one. The first time, its driver has to compile the path tracer (up to a second on the GPUs it was measured on, perhaps more on others; then it keeps it): meanwhile the rasterizer's view stays on, with a notice, instead of a frozen window.
- **PNG export** — its own resolution/samples/bounces, with the noise filter or without it, independent of the viewport, with progress and cancel.
- **Animation** — keyframe the camera (position, look-at, FOV, exposure, focus), the sky *and* entity components (Transform, Material, lights, shapes); scrub, preview in the viewport, then render an image sequence ready for `ffmpeg`, at any speed. The lab can be keyed too (see above).

### Editor

- Dockable ImGui UI: hierarchy (drag-drop parenting, inline rename), inspector, content browser, console, animation timeline, stats overlay.
- **Camera Preview** — select a camera and see what it sees, in a floating window you can dock: the scene as the game draws it, at the game's aspect ratio. Pin a camera to keep it there whatever is selected; docked, it shows the camera Play looks through, and says when a camera is inactive or another one comes first.
- **Undo/redo for everything** — field edits, add/remove component, create/delete/ duplicate entity, the scene's sky.
- Scene management with unsaved-changes guard, Open/Save As, and a dirty marker in the title bar.
- **English and Spanish** — every word of the editor and of the course, switched from the hub or **View > Language** while it runs; layouts keep their windows' places in either.

## Repository layout

```
engine/     Static library `engine` — the runtime (no editor/UI dependencies)
  include/raytrail/   Public headers (the engine's API surface)
  src/                          Implementation
  assets/shaders/               Engine runtime shaders (lighting, the path tracer's
                                compute shader and its noise filter's),
                                copied next to any engine front-end's executable
editor/     Executable `editor` — the ImGui tool built on top of `engine`
game/       Executable `game` — the shipped game runtime (no editor, no ImGui);
            "File > Export Game..." packages it with a project into a standalone game
docs/       Documentation (see ARCHITECTURE.md)
tests/      Headless tests (serialization, animation, Lua API, physics events, the GGX BRDF,
            the path inspector, the debug views) + dev tools (shader compile check,
            BVH and render benchmarks, the specular albedo table)
tools/      Asset scripts (the synthesized demo jump sound)
vendor/     Third-party dependencies (raylib, imgui, lua, sol3, jolt, json, mini-ecs, …)
```

The engine is intentionally decoupled from the editor: `engine` knows nothing about ImGui.
The editor and the game runtime are two front-ends over the same engine API.

## Building

> **Just want to try it?** Grab a prebuilt zip from the [Releases](../../releases) page — no compiler needed. Building from source is for contributors, forks, and platforms without a prebuilt download.

Requires a C++23 compiler, CMake ≥ 3.22, and a GPU/driver with **OpenGL 4.3** (raylib requests a 4.3 context at startup; the GPU path-tracer backend uses compute shaders). The build statically links the MSVC runtime and pulls every dependency from `vendor/` via `add_subdirectory`, so make sure the submodules are present.

On Linux, raylib also needs the X11 and OpenGL development packages, and the CPU path tracer only runs multithreaded when TBB is installed (without it the build still succeeds and that backend runs on one thread). On Debian/Ubuntu (tested on a clean Ubuntu 22.04 and a clean 26.04):

```bash
sudo apt install build-essential cmake ninja-build git \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev \
    libtbb-dev
```

```bash
git clone --recursive https://github.com/Vasco-Alves/raytrail.git
cd raytrail
# (if you already cloned without submodules: git submodule update --init --recursive)
```

### With CMake presets (recommended)

```bash
cmake --preset x64-debug        # or: x64-release, linux-debug, linux-release
cmake --build --preset x64-debug
```

Presets use the Ninja generator. The editor builds as **`Raytrail`** (plus the `game` runtime) in `out/build/<preset>/bin/`, with `assets/` copied next to it automatically.

> Tip: CPU-backend path tracing is **10–30× faster** in a Release build — use `x64-release` for final CPU renders.

### Tests

Twenty-one headless tests — scene serialization round-trip, animation evaluation, the gameplay Lua API, physics events, the path tracer's GGX BRDF, where the rays that leave a surface start, the light of what glows (planes, with hard shadows, and through glass), the path inspector's recorded paths and their playback, how evenly a path's random numbers are spread, the noise filter, the debug views, the BVH walk, a model's smooth normals, the sky's light in the real-time views, rotations and what a click picks, the lessons and their translations, the course's code exercises, the editor's languages, and what the programs say when their window can't open — are registered with CTest. After building a preset, run them with the matching test preset:

```bash
ctest --preset x64-debug
```

Five dev tools build alongside them but stay out of CTest: `shader_check` compiles the engine's shaders (it opens a brief GL window), `raster_check` checks that the real-time views light a few small scenes as the path tracer does, on the CPU and on the GPU, and that the noise filter brings its image nearer the finished one (run it after changing the shading of any of them, or the filter), `specular_albedo_lut` regenerates the path tracer's specular albedo table from its GGX lobe, `bvh_bench` times the path tracer's BVH against an exhaustive search over the same primitives, and `render_bench` renders a scene file headlessly through the path tracer, as *Export to PNG* does, and reports the time per sample on either backend (`render_bench scene.json out.png --samples 256 --backend cpu`, `--view cost` for a debug view; run it without arguments for the options). Run the benchmarks from a Release build: `out/build/x64-release/bin/`.

[GitHub Actions](.github/workflows/ci.yml) builds the Release presets and runs the tests on every push to `dev` and `master` and on every pull request: on Windows with MSVC, and on Linux with GCC 11 (Ubuntu 22.04) and GCC 15 (Ubuntu 26.04), where it runs `raster_check` too, drawn by Mesa without a graphics card. Each run keeps a zip of its build for Windows and another for Linux, at the foot of its page.

## Running

Launch `Raytrail`. On first start you get the **Project Hub** — create a new project (which scaffolds `assets/{scenes,scripts,models,textures,audio}` under the chosen folder) or open a recent one.

It needs a graphics card and a driver with **OpenGL 4.3** (3.3 on macOS) and, on Linux, a desktop with X11 or Xwayland. If its window can't open, it says why: in a message box on Windows, and on stderr elsewhere, so start it from a terminal to read it.

**New projects start with the demo scene**: glass and mirror spheres, a gold dragon model, a glowing cube, a roughness lineup — and a physics cube with a Lua script and a sound attached, all under an HDR sky whose sun lights the scene, in the path tracer and in the real-time views alike (the scene's own Sun light is switched off: its inspector's *Enabled* turns it back on). Press **Play** and hit **SPACE** to make it jump; press **RENDER** to path-trace the same scene; open the **Animation** panel for a ready-made camera move + glow ramp to try **Render Animation** with. (`Ctrl+N` still creates a clean minimal scene.)

### Editor controls

| Action | Input |
| --- | --- |
| Fly camera | Hold **RMB** in the viewport, **WASD** + **Q/E** up/down |
| Camera sprint / precision | **Shift** / **Ctrl** while flying; **scroll** tunes base speed |
| Orbit camera | Hold **RMB** + **Alt** |
| Focus selected | **F** |
| The Trail View's camera | The same over the Trail View (**F** frames it when it's under the mouse or selected); drag to orbit, middle-drag to pan, scroll to zoom |
| Gizmo: none / move / rotate / scale | **Q / W / R / S** (hold **Ctrl** to snap) |
| Select | Left-click an object in the viewport |
| Add to / remove from the selection | **Ctrl+click** in the viewport or the hierarchy |
| Select a range / everything | **Shift+click** in the hierarchy / **Ctrl+A** |
| Rename | **F2** or double-click in the hierarchy |
| Duplicate / delete (all selected) | **Ctrl+D** / **Delete** |
| Copy / paste a component | Its **⋮** button, or right-click its header |
| Undo / redo | **Ctrl+Z** / **Ctrl+Y** (or **Ctrl+Shift+Z**) |
| Save / Save As / new scene | **Ctrl+S** / **Ctrl+Shift+S** / **Ctrl+N** |
| Play / stop | **Ctrl+P** (or the toolbar) |
| Fine-tune any drag field | Hold **Alt** (10× finer); **Ctrl+click** to type a value |

### Rendering stills and animations

1. Click **RENDER** on the toolbar — the path tracer takes over the viewport and accumulates progressively (click any object to set the depth-of-field focus).
2. **Export to PNG** in Raytracer Settings renders at its own resolution/samples without touching your viewport setup.
3. The **Animation** panel keyframes the camera and entity components: capture keys, scrub to check, then **Render Animation…** renders the path-traced image (or the Trail View, with the inspected paths in 3D) and writes `renders/anim_<timestamp>/frame_0001.png …` Join the frames with the `ffmpeg` one-liner printed in the console, e.g.:

```bash
ffmpeg -framerate 30 -i frame_%04d.png -c:v libx264 -pix_fmt yuv420p out.mp4
```

Animations are saved next to the scene as `<scene>.anim.json` and load with it.

### Exporting your game

**File > Export Game...** packages a standalone game — Godot-style, no compiler involved: the generic `game` runtime (compiled together with the engine) is copied and renamed, the engine shaders and your project's assets are copied next to it, and a `game_config.json` records the window settings and which scene to boot. The result is a folder you can zip and send to anyone:

```
MyGame/
  MyGame.exe          the game runtime
  game_config.json    window settings + boot scene
  assets/shaders/     engine shaders
  data/               your project's content (scenes, scripts, models, audio)
```

The exported game starts straight in play mode: physics, Lua scripts and audio run, and it renders from the scene's active Camera component. A path-traced game starts with the rasterizer's picture on a PC whose graphics driver hasn't compiled the path tracer yet, and changes over once it has. The player's PC needs what the editor does, OpenGL 4.3, and a game that can't open its window says so as the editor does, in English and with its own name. Build with `x64-release` before exporting for the fast runtime.

## Scripting

Attach a `.lua` file to an entity (drag it onto the Inspector's script drop-zone). Scripts define optional `start` and `update` functions and run while the scene is **playing**:

```lua
function start(self)
    -- self is the Entity this script is attached to
    print("spawned at", self:get_transform().position.x)
end

function update(self, dt)
    if Input.action_down("MoveRight") then
        self:set_velocity(5, 0, 0)            -- requires a RigidBody
    end
    if Input.action_pressed("Jump") then
        local fx = Scene.spawn(Scene.find("ExplosionTemplate")) -- prefab-style spawning
        fx:teleport(0, 2, 0)
        fx:play_sound()
    end
    if self:get_transform().position.y < -50 then
        Scene.load("game://scenes/game_over.json")  -- switch scenes (menus, levels, ...)
    end
end
```

Scripts can also define `on_collision_enter(self, other)` / `on_collision_exit(self, other)`, which fire after the physics step (mark a RigidBody **Is Trigger** for sensor volumes). The API covers entity lookup/spawning/destruction, transforms with full `Vector3` math, materials and lights, the camera, physics velocities/impulses/raycasts, sounds and music, scene switching and `Engine.quit()` — see the **[Lua scripting reference](docs/LUA_API.md)**. Saving the file hot-reloads it in play mode.

## Architecture

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the layering, the per-frame system order, the serialization model, and a checklist for adding a new component type.

## Vendored dependencies

- [**mini-ecs**](https://github.com/Vasco-Alves/mini-ecs) — a custom-built, lightweight Entity-Component-System engineered for contiguous component pools and fast iteration.
- [**raylib**](https://github.com/raysan5/raylib) — windowing, input, and the rendering context.
- [**Dear ImGui**](https://github.com/ocornut/imgui) + **ImGuizmo** (via `rlImGui`) — the entire editor UI.
- [**Jolt Physics**](https://github.com/jrouwe/JoltPhysics) — multi-threaded 3D collision and rigid-body simulation.
- [**sol3**](https://github.com/ThePhD/sol2) + **Lua** — the scripting environment bridge.
- [**nlohmann_json**](https://github.com/nlohmann/json) — scene, animation and config serialization.
- [**portable-file-dialogs**](https://github.com/samhocevar/portable-file-dialogs) — native OS folder/file dialogs.

Help > About Raytrail lists them, with the fonts, each with its version, license and a link; [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt) gives every copyright notice and license text, down to the libraries raylib builds in.

## Making a release zip

```bash
cmake --build --preset x64-release
cd out/build/x64-release && cpack -G ZIP -C Release
```

This produces `raytrail-<version>-win64.zip` containing the editor, the game runtime, the assets, the docs and the third-party notices — a standalone, redistributable build. On Linux, from `linux-release`, it is `raytrail-<version>-linux-x86_64.zip`; it needs TBB (`libtbb12`) and a glibc at least as new as that of the system it is made on, so the one to give out is GitHub Actions', made on Ubuntu 22.04, which runs from glibc 2.35 on.

## Roadmap / known limitations

- **The lab, next** — a light bake for the real-time viewport. Further out: rays that aren't light, such as sound.
- **Animation** — entity keys hold whole-component snapshots (edit them via "Update From Scene"); entity tracks re-bind by entity *name* across scene loads.
- **No 2D rendering** — the engine is 3D-focused; the early 2D scaffolding was removed and can return later (a component is one registry entry + one inspector row).
- **Adding a component type is one registration per side** — an entry in `engine/src/ecs/component_registry.cpp` and a row in the editor's `inspector_components()` table.

## License

Raytrail is released under the [MIT License](LICENSE). The libraries, fonts and model it ships with keep their own licenses: [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt), in the release zip too, gives each one's copyright notice and license text.

The demo's HDR sky (`editor/assets/demo/environments/kloofendal_48d_partly_cloudy_puresky_1k.hdr`, copied into every new project) is [Kloofendal 48d Partly Cloudy (Pure Sky)](https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky) by Greg Zaal and Jarod Guest, from Poly Haven, under CC0 (public domain).

The demo dragon (`editor/assets/demo/models/dragon.obj`, copied into every new project) is a reduced, 100,000-triangle version of the Stanford Dragon from the [Stanford 3D Scanning Repository](https://graphics.stanford.edu/data/3Dscanrep/), courtesy of the Stanford University Computer Graphics Laboratory. It is **not** covered by the MIT License: the repository allows research use and free redistribution, and asks that published images made with it credit the Stanford Computer Graphics Laboratory, but it may not be used commercially or appear in a product for sale without Stanford's permission. Replace it before shipping a commercial game.
