# Headless tests for the engine (no window / GPU / audio device required).

add_executable(scene_roundtrip_test scene_roundtrip.cpp)

# raylib is PRIVATE-linked into `engine`, so it isn't propagated transitively;
# link it (and Jolt) explicitly to resolve the symbols engine.lib references.
target_link_libraries(scene_roundtrip_test PRIVATE engine raylib Jolt)

add_test(NAME scene_roundtrip COMMAND scene_roundtrip_test)

# Headless animation-evaluator tests (keyframe lerping, easing, JSON lerp).
# Uses the editor's scene_animation.hpp header, hence the extra include dir.
add_executable(animation_eval_test animation_eval.cpp)
target_include_directories(animation_eval_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_link_libraries(animation_eval_test PRIVATE engine raylib Jolt)

add_test(NAME animation_eval COMMAND animation_eval_test)

# Headless gameplay-Lua-API tests (Vector3/Color maths, sandbox, Entity bindings).
add_executable(lua_api_test lua_api.cpp)
target_link_libraries(lua_api_test PRIVATE engine raylib Jolt)

add_test(NAME lua_api COMMAND lua_api_test)

# Headless collision-event + raycast tests (Jolt world, no window needed).
add_executable(physics_events_test physics_events.cpp)
target_link_libraries(physics_events_test PRIVATE engine raylib Jolt)

add_test(NAME physics_events COMMAND physics_events_test)

# Headless tests for the path tracer's GGX BRDF: sampling weights against the
# evaluated BRDF and pdf, reflected energy, finite results at the extremes.
add_executable(brdf_test brdf.cpp)
target_link_libraries(brdf_test PRIVATE engine raylib Jolt)

add_test(NAME brdf COMMAND brdf_test)

# Headless tests for the path inspector: a recorded path adds up to its sample,
# lands where it should and samples the lights (CPU tracer, no window or GPU);
# and the editor's view of it (editor/panels/path_view.hpp, hence the extra
# include dir): the playback's steps and clock, and the projection over the image.
add_executable(path_record_test path_record.cpp)
target_include_directories(path_record_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_link_libraries(path_record_test PRIVATE engine raylib Jolt)

add_test(NAME path_record COMMAND path_record_test)

# Headless tests for a path's random numbers, spread evenly over a pixel's samples
# (render/random.hpp): one to each cell of the square, alike everywhere, unrelated from
# one choice to the next; and what the tracer gets from them, less noise and the same
# image (CPU tracer, no window or GPU; raster_check compares the GPU's with it).
add_executable(spread_samples_test spread_samples.cpp)
target_link_libraries(spread_samples_test PRIVATE engine raylib Jolt)

add_test(NAME spread_samples COMMAND spread_samples_test)

# Headless tests for the noise filter (render/noise_filter.hpp), by its version on the CPU,
# over pictures whose right colours are known: it takes the noise off, and leaves edges,
# textures, shadows and what has no noise as they were (no window or GPU; raster_check
# compares the GPU's filter with this one, and its images with the tracers').
add_executable(noise_filter_test noise_filter.cpp)
target_link_libraries(noise_filter_test PRIVATE engine raylib Jolt)

add_test(NAME noise_filter COMMAND noise_filter_test)

# Headless tests for planes that glow, which light sampling aims at: a panel's light at
# a point against its exact formula, and in any pose (turned, mirrored, skewed by its
# parent, from behind) against a fine grid over it; its shadow rays end on it; and next
# to it nothing breaks (CPU tracer, no window or GPU).
add_executable(plane_lights_test plane_lights.cpp)
target_link_libraries(plane_lights_test PRIVATE engine raylib Jolt)

add_test(NAME plane_lights COMMAND plane_lights_test)

# Headless tests for where the rays that leave a surface start: closed rooms are black
# inside under a bright sky, no shape hides the light from itself, and a scene looks the
# same at any size (CPU tracer, no window or GPU; raster_check asks the GPU's the same).
add_executable(ray_starts_test ray_starts.cpp)
target_link_libraries(ray_starts_test PRIVATE engine raylib Jolt)

add_test(NAME ray_starts COMMAND ray_starts_test)

# Headless tests for the light of what glows with hard shadows: by how big the shape itself
# looks, near what soft shadows give (CPU tracer, no window or GPU; raster_check asks the
# GPU's the same, and of models).
add_executable(hard_shadows_test hard_shadows.cpp)
target_link_libraries(hard_shadows_test PRIVATE engine raylib Jolt)

add_test(NAME hard_shadows COMMAND hard_shadows_test)

# Headless tests for the light that comes through glass from what glows and from the sky's
# map: behind a pane it counts once, as by the bounces alone, with every technique; and a
# ball's shadow is light, with no bright spot in it (CPU tracer, no window or GPU;
# raster_check compares the GPU's with it).
add_executable(glass_lights_test glass_lights.cpp)
target_link_libraries(glass_lights_test PRIVATE engine raylib Jolt)

add_test(NAME glass_lights COMMAND glass_lights_test)

# Headless tests for the debug views: the heat scale, the BVH's counted query
# and probe_pixel's normals, colours, costs and bounces (CPU tracer, no window).
add_executable(debug_views_test debug_views.cpp)
target_link_libraries(debug_views_test PRIVATE engine raylib Jolt)

add_test(NAME debug_views COMMAND debug_views_test)

# Headless tests for rotations and picking: the Euler angles a rotation is shown
# with stay near those it had, a light shines the way it is turned on all three
# axes, and a click in the Scene View lands on what it should
# (editor/core/picking.hpp, hence the extra include dir).
add_executable(transforms_test transforms.cpp)
target_include_directories(transforms_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_link_libraries(transforms_test PRIVATE engine raylib Jolt)

add_test(NAME transforms COMMAND transforms_test)

# Headless tests for the BVH walk (raytracing/bvh_walk.hpp): a walk recorded as
# the tracer's query runs finds what the query finds, counts what the BVH Cost
# view counts and keeps the query's stack, in the scene and inside a model.
add_executable(bvh_walk_test bvh_walk.cpp)
target_include_directories(bvh_walk_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_link_libraries(bvh_walk_test PRIVATE engine raylib Jolt)

add_test(NAME bvh_walk COMMAND bvh_walk_test)

# Headless tests for a model's smooth normals in the path tracer (raytracing_math.hpp):
# how they are packed, which ones a triangle keeps, and what a ray that meets a coarse
# ball finds there: the round ball's normal, and where the rays that leave it start.
# That it finds the same whatever units the model's file counts in. And which models are
# closed, which is what lets the real-time views draw them from outside alone.
add_executable(smooth_normals_test smooth_normals.cpp)
target_link_libraries(smooth_normals_test PRIVATE engine raylib Jolt)

add_test(NAME smooth_normals COMMAND smooth_normals_test)

# Headless tests for the sky's light in the rasterized views (render/sky_light.hpp):
# the gradient's and a map's irradiance in spherical harmonics against the
# integrals they stand for, a map's sun found and its light counted once, the
# turn into a map's frame, and the demo's sky, read from editor/assets/demo.
add_executable(sky_light_test sky_light.cpp)
target_compile_definitions(sky_light_test PRIVATE RAYTRAIL_DEMO_SKY="${CMAKE_SOURCE_DIR}/editor/assets/demo/environments/kloofendal_48d_partly_cloudy_puresky_1k.hdr")
target_link_libraries(sky_light_test PRIVATE engine raylib Jolt)

add_test(NAME sky_light COMMAND sky_light_test)

# Headless tests for the lessons' code exercises (editor/learn/code_exercise.hpp): the
# file's parser and its errors, what the reader's Lua can reach, how it's stopped, what
# it's told about its mistakes, its checks and its picture; and Lua code as text
# (editor/ui/code_text.hpp), for the box it's written in.
set(CODE_EXERCISE_SOURCES
    "${CMAKE_SOURCE_DIR}/editor/src/learn/code_exercise.cpp"
    "${CMAKE_SOURCE_DIR}/editor/src/learn/code_painter.cpp"
    "${CMAKE_SOURCE_DIR}/editor/src/ui/code_text.cpp"
    "${CMAKE_SOURCE_DIR}/editor/src/ui/i18n.cpp"
)
add_executable(code_exercise_test code_exercise.cpp ${CODE_EXERCISE_SOURCES})
target_include_directories(code_exercise_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_link_libraries(code_exercise_test PRIVATE engine raylib Jolt)

add_test(NAME code_exercise COMMAND code_exercise_test)

# Headless tests for the lessons (editor/learn/lessons.hpp): the format's parser and
# its errors, steps adding up, and every lesson shipped in editor/assets/lessons:
# it reads, its scene opens, the pixels its steps inspect are on the image, and its
# code exercises can be solved; and its translations
# (editor/assets/lessons/<language>), one per language the editor has.
add_executable(lessons_test lessons.cpp "${CMAKE_SOURCE_DIR}/editor/src/learn/lessons.cpp" ${CODE_EXERCISE_SOURCES})
target_include_directories(lessons_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_compile_definitions(lessons_test PRIVATE RAYTRAIL_LESSONS_DIR="${CMAKE_SOURCE_DIR}/editor/assets/lessons")
target_link_libraries(lessons_test PRIVATE engine raylib Jolt)

add_test(NAME lessons COMMAND lessons_test)

# Headless tests for the editor's languages (editor/ui/i18n.hpp): each file in
# editor/assets/lang reads and keeps every format's conversions; every word the
# editor's sources show through tr() and the like has a translation, and none is
# left over; a window's ID stays its English name's in every language (ImHashStr,
# hence imgui).
add_executable(i18n_test i18n.cpp "${CMAKE_SOURCE_DIR}/editor/src/ui/i18n.cpp")
target_include_directories(i18n_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_compile_definitions(i18n_test PRIVATE RAYTRAIL_EDITOR_DIR="${CMAKE_SOURCE_DIR}/editor")
target_link_libraries(i18n_test PRIVATE engine imgui raylib Jolt)

add_test(NAME i18n COMMAND i18n_test)

# Headless tests for a window that can't open (core/window_error.hpp): init() and run()
# give false before the application starts, and why is told in English and in the editor's
# languages. On Linux, the editor and the game run too, with no screen to open one on.
add_executable(window_error_test window_error.cpp "${CMAKE_SOURCE_DIR}/editor/src/ui/i18n.cpp")
target_include_directories(window_error_test PRIVATE "${CMAKE_SOURCE_DIR}/editor/include")
target_compile_definitions(window_error_test PRIVATE RAYTRAIL_EDITOR_DIR="${CMAKE_SOURCE_DIR}/editor")
target_link_libraries(window_error_test PRIVATE engine raylib Jolt)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_dependencies(window_error_test editor game)
    add_test(NAME window_error COMMAND window_error_test "$<TARGET_FILE:editor>" "$<TARGET_FILE:game>")
else()
    add_test(NAME window_error COMMAND window_error_test)
endif()

# Dev tool: regenerates the specular albedo table in raytracing_math.cpp from
# the GGX lobe itself; run it after changing the BRDF or its sampling
# (specular_albedo_lut <repo root>). Writes files, so not in CTest.
add_executable(specular_albedo_lut specular_albedo_lut.cpp)
target_link_libraries(specular_albedo_lut PRIVATE engine raylib Jolt)

# Dev tool: compiles the engine's shaders to validate GLSL edits. Opens a hidden GL
# window (compute needs a 4.3 context), so it's not registered with CTest.
add_executable(shader_check shader_check.cpp)
target_link_libraries(shader_check PRIVATE engine raylib Jolt)

# Dev tool: checks that the real-time views light a few small scenes, of spheres and
# of coarse models, as the path tracer does on the CPU and on the GPU (lighting.fs and
# raytracer.comp have their own copies of its formulas), and that they show the models
# a rasterizer easily gets wrong, and their shadows, as it does: without normals, open,
# mirrored, or seen from inside. Run it after changing any side's shading, or how
# models are loaded or drawn. The views need a GL context, so it opens a hidden window
# and stays out of CTest too.
add_executable(raster_check raster_check.cpp)
target_compile_definitions(raster_check PRIVATE RAYTRAIL_ENGINE_ASSETS="${CMAKE_SOURCE_DIR}/engine/assets"
	RAYTRAIL_DEMO_SKY="${CMAKE_SOURCE_DIR}/editor/assets/demo/environments/kloofendal_48d_partly_cloudy_puresky_1k.hdr")
target_link_libraries(raster_check PRIVATE engine raylib Jolt)

# Dev tool: benchmarks the path tracer's BVH against an exhaustive search over the
# same primitives (build time, time per ray, tree depth). It reports timings rather
# than assertions, so it's not registered with CTest either — run the Release build.
add_executable(bvh_bench bvh_bench.cpp)
target_compile_definitions(bvh_bench PRIVATE RAYTRAIL_DEMO_MODEL="${CMAKE_SOURCE_DIR}/editor/assets/demo/models/dragon.obj")
target_link_libraries(bvh_bench PRIVATE engine raylib Jolt)

# Dev tool: renders a scene file headlessly through the path tracer, as Export to PNG
# does, and reports the time per sample (figures; CPU vs GPU timing). The GPU backend
# needs a GL 4.3 context, so it opens a hidden window and stays out of CTest.
add_executable(render_bench render_bench.cpp)
target_compile_definitions(render_bench PRIVATE RAYTRAIL_ENGINE_ASSETS="${CMAKE_SOURCE_DIR}/engine/assets")
target_link_libraries(render_bench PRIVATE engine raylib Jolt)
