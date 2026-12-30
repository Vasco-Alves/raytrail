// Dev tool: renders a scene file headlessly through the editor's path tracer and
// reports the time per sample.
//
// It drives RaytracerSystem exactly as File > Export to PNG does (same settings,
// same accumulation loop, same PNG writer), from the editor's default camera, so
// its images match an export from the editor. Uses: reproducible figures, and
// timing the CPU and GPU backends on the same scene at equal settings.
//
//   render_bench <scene.json> <out.png> [options]
//     --size W H         output resolution            (default 1080 1080)
//     --samples N        samples per pixel            (default 64)
//     --bounces N        max bounces                  (default 8, as the export)
//     --backend cpu|gpu  path tracer backend          (default gpu, as the editor)
//     --exposure X  --sky X  --ambient X              (Raytracer Settings; the last two change
//                                                      the scene's sky, its intensity and ambient fill)
//     --firefly X                                     the firefly clamp (0: off; default 20)
//     --sky-map PATH [--sky-rotation DEG]             the scene's sky an HDR map (a .hdr, on disk or
//                                                      game://...), turned DEG degrees; --sky-map none:
//                                                      the gradient
//     --aperture X  --focus D                         depth of field (0 = pinhole)
//     --camera X Y Z TX TY TZ [FOV]                   view, instead of the editor's default
//     --no-gi  --no-soft-shadows  --no-reflections  --no-refraction
//     --game DIR         project assets folder, for scenes that load models
//     --rasterizer       draw with the real-time renderer (the viewport's) instead
//                        of path tracing; --no-shadows drops the shadow pass
//     --frames N         rasterizer only: time N frames after a short warm-up and
//                        report ms/frame (default 1, a single cold frame)
//     --rebuilds N       after the first build, rebuild the BVH and the GPU buffers
//                        N more times and report ms per rebuild: what RT Play pays
//                        each frame something in the scene moves
//     --play N           time N RT Play frames (render_realtime_frame, as Play with
//                        the path tracer renders them) of --samples samples each,
//                        after a short warm-up, and report ms/frame
//     --seed N           salt the random streams (default 0). Renders with
//                        different seeds are independent: render a reference with
//                        one seed and the images you compare to it with another,
//                        or they share their first samples and look less noisy.
//     --view V           what to render: image (default), normals, albedo, cost
//                        (the BVH Cost view), bounces, light (Light by bounce) or
//                        noise (each pixel's relative error), as Render mode's View
//     --cost-max N       the BVH Cost view's scale: the cost shown brightest
//     --noise-max X      the Noise view's scale: the relative error shown brightest (0.1)
//     --bounce N         Light by bounce: the light of bounces 0 to N (default 1); between
//                        two whole bounces (2.25) the next one fades in, as the animation does
//     --only             Light by bounce: of bounce N alone
//     --no-nee  --uniform  --no-roulette  --no-mis  --no-spread  --no-bvh   Techniques: no next event
//                        estimation, uniform diffuse bounces, no Russian roulette, no multiple importance
//                        sampling, independent random numbers, no BVH (every ray tests every shape)
//     --filter           the noise filter, over the finished image (with --play, over each frame)
//     --compare nee|cosine|roulette|mis|spread|bvh|filter [--split F]   the split screen: from F of the
//                        width (default 0.5) on, that technique, or the noise filter, the other way
//
// The GPU backend needs a GL 4.3 context, so the tool opens a hidden window and
// is not registered with CTest. Time it in the Release build.

#include <raylib.h>
#include <rlgl.h>

#include <raytrail/core/engine.hpp>
#include <raytrail/core/vfs.hpp>
#include <raytrail/core/discrete_gpu.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/scene/scene_manager.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/systems/transform_system.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using Clock = std::chrono::steady_clock;
using raytrail::systems::DebugView;
using raytrail::systems::RenderBackend;

namespace {

	// Prints warnings and the GL vendor/renderer lines, so every run states
	// which GPU it measured.
	void trace_log(int level, const char* text, va_list args) {
		char line[512];
		std::vsnprintf(line, sizeof(line), text, args);
		if (level >= LOG_WARNING || std::strstr(line, "> Vendor:") || std::strstr(line, "> Renderer:"))
			std::fprintf(stderr, "%s\n", line);
	}

	void usage() {
		std::fprintf(stderr,
			"usage: render_bench <scene.json> <out.png> [--size W H] [--samples N] [--bounces N]\n"
			"       [--backend cpu|gpu] [--exposure X] [--sky X] [--ambient X] [--sky-map PATH|none]\n"
			"       [--sky-rotation DEG] [--firefly X] [--no-gi]\n"
			"       [--no-soft-shadows] [--no-reflections] [--no-refraction] [--game DIR]\n"
			"       [--aperture X] [--focus D] [--camera X Y Z TX TY TZ [FOV]]\n"
			"       [--rasterizer [--no-shadows] [--frames N]] [--rebuilds N] [--play N] [--seed N]\n"
			"       [--view image|normals|albedo|cost|bounces|light|noise] [--cost-max N] [--noise-max X]\n"
			"       [--bounce N] [--only]\n"
			"       [--no-nee] [--uniform] [--no-roulette] [--no-mis] [--no-spread] [--no-bvh] [--filter]\n"
			"       [--compare nee|cosine|roulette|mis|spread|bvh|filter [--split F]]\n");
	}

	double ms_since(Clock::time_point t0) {
		return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
	}

}

int main(int argc, char** argv) {
	if (argc < 3) { usage(); return 2; }
	const std::string scene = argv[1];
	const std::string out = argv[2];

	int width = 1080, height = 1080, samples = 64, bounces = 8;
	RenderBackend backend = RenderBackend::GPU;
	float exposure = -1.0f, sky = -1.0f, ambient = -1.0f; // < 0: keep the default
	float firefly = -1.0f;                                 // < 0: keep the default
	std::string sky_map;                                   // "": keep the scene's ("none": the gradient)
	float sky_rotation = -1000.0f;                         // below -360: keep the scene's
	float aperture = 0.0f, focus = -1.0f;
	bool gi = true, soft = true, refl = true, refr = true;
	bool rasterizer = false, shadows = true;
	int frames = 1;
	int rebuilds = 0;
	int play_frames = 0;
	unsigned int seed = 0;
	DebugView view = DebugView::Image;
	int cost_max = 0; // 0: keep the default
	float noise_max = 0.0f; // 0: keep the default
	float light_bounce = 1.0f;
	bool light_bounce_only = false;
	raytrail::systems::RaytracerSystem::Techniques techniques;
	raytrail::systems::RaytracerSystem::Compare compare = raytrail::systems::RaytracerSystem::Compare::None;
	float split = 0.5f;
	bool filter = false;
	std::string game_dir;

	// The editor's default view (EditorApp::m_EditorCamera / m_EditorCameraTransform).
	Vector3 eye = { 7.07f, 5.0f, 7.07f }, target = { 0.0f, 0.0f, 0.0f };
	float fov = 45.0f;

	for (int i = 3; i < argc; ++i) {
		const char* a = argv[i];
		auto next = [&]() -> const char* {
			if (i + 1 >= argc) { usage(); std::exit(2); }
			return argv[++i];
		};
		if (!std::strcmp(a, "--size")) { width = std::atoi(next()); height = std::atoi(next()); }
		else if (!std::strcmp(a, "--samples")) samples = std::atoi(next());
		else if (!std::strcmp(a, "--bounces")) bounces = std::atoi(next());
		else if (!std::strcmp(a, "--backend")) backend = std::strcmp(next(), "cpu") ? RenderBackend::GPU : RenderBackend::CPU;
		else if (!std::strcmp(a, "--exposure")) exposure = (float)std::atof(next());
		else if (!std::strcmp(a, "--sky")) sky = (float)std::atof(next());
		else if (!std::strcmp(a, "--ambient")) ambient = (float)std::atof(next());
		else if (!std::strcmp(a, "--firefly")) firefly = (float)std::atof(next());
		else if (!std::strcmp(a, "--sky-map")) sky_map = next();
		else if (!std::strcmp(a, "--sky-rotation")) sky_rotation = (float)std::atof(next());
		else if (!std::strcmp(a, "--aperture")) aperture = (float)std::atof(next());
		else if (!std::strcmp(a, "--focus")) focus = (float)std::atof(next());
		else if (!std::strcmp(a, "--camera")) {
			eye = { (float)std::atof(next()), (float)std::atof(next()), (float)std::atof(next()) };
			target = { (float)std::atof(next()), (float)std::atof(next()), (float)std::atof(next()) };
			if (i + 1 < argc && argv[i + 1][0] != '-') fov = (float)std::atof(next());
		}
		else if (!std::strcmp(a, "--no-gi")) gi = false;
		else if (!std::strcmp(a, "--no-soft-shadows")) soft = false;
		else if (!std::strcmp(a, "--no-reflections")) refl = false;
		else if (!std::strcmp(a, "--no-refraction")) refr = false;
		else if (!std::strcmp(a, "--rasterizer")) rasterizer = true;
		else if (!std::strcmp(a, "--no-shadows")) shadows = false;
		else if (!std::strcmp(a, "--frames")) frames = std::atoi(next());
		else if (!std::strcmp(a, "--rebuilds")) rebuilds = std::atoi(next());
		else if (!std::strcmp(a, "--play")) play_frames = std::atoi(next());
		else if (!std::strcmp(a, "--seed")) seed = (unsigned int)std::strtoul(next(), nullptr, 10);
		else if (!std::strcmp(a, "--game")) game_dir = next();
		else if (!std::strcmp(a, "--view")) {
			const char* v = next();
			if (!std::strcmp(v, "image")) view = DebugView::Image;
			else if (!std::strcmp(v, "normals")) view = DebugView::Normals;
			else if (!std::strcmp(v, "albedo")) view = DebugView::Albedo;
			else if (!std::strcmp(v, "cost")) view = DebugView::BvhCost;
			else if (!std::strcmp(v, "bounces")) view = DebugView::Bounces;
			else if (!std::strcmp(v, "light")) view = DebugView::LightByBounce;
			else if (!std::strcmp(v, "noise")) view = DebugView::Noise;
			else { usage(); return 2; }
		}
		else if (!std::strcmp(a, "--cost-max")) cost_max = std::atoi(next());
		else if (!std::strcmp(a, "--noise-max")) noise_max = static_cast<float>(std::atof(next()));
		else if (!std::strcmp(a, "--bounce")) light_bounce = static_cast<float>(std::atof(next()));
		else if (!std::strcmp(a, "--only")) light_bounce_only = true;
		else if (!std::strcmp(a, "--no-nee")) techniques.nee = false;
		else if (!std::strcmp(a, "--uniform")) techniques.cosine = false;
		else if (!std::strcmp(a, "--no-roulette")) techniques.roulette = false;
		else if (!std::strcmp(a, "--no-mis")) techniques.mis = false;
		else if (!std::strcmp(a, "--no-spread")) techniques.spread = false;
		else if (!std::strcmp(a, "--no-bvh")) techniques.bvh = false;
		else if (!std::strcmp(a, "--filter")) filter = true;
		else if (!std::strcmp(a, "--compare")) {
			using Compare = raytrail::systems::RaytracerSystem::Compare;
			const char* c = next();
			if (!std::strcmp(c, "nee")) compare = Compare::Nee;
			else if (!std::strcmp(c, "cosine")) compare = Compare::Cosine;
			else if (!std::strcmp(c, "roulette")) compare = Compare::Roulette;
			else if (!std::strcmp(c, "mis")) compare = Compare::Mis;
			else if (!std::strcmp(c, "spread")) compare = Compare::Spread;
			else if (!std::strcmp(c, "bvh")) compare = Compare::Bvh;
			else if (!std::strcmp(c, "filter")) compare = Compare::Filter;
			else { usage(); return 2; }
		}
		else if (!std::strcmp(a, "--split")) split = static_cast<float>(std::atof(next()));
		else { usage(); return 2; }
	}
	if (width < 1 || height < 1 || samples < 1 || bounces < 1 || frames < 1) { usage(); return 2; }

	SetTraceLogCallback(trace_log);
	SetTraceLogLevel(LOG_INFO);
	raytrail::AppConfig config;
	config.title = "render_bench";
	config.width = 64;
	config.height = 64;
	config.hidden = true;
	if (!raytrail::init(config)) return 1;

	raytrail::vfs::mount("engine", RAYTRAIL_ENGINE_ASSETS);
	if (!game_dir.empty()) raytrail::vfs::mount("game", game_dir);

	if (!raytrail::scene_manager::load(scene)) {
		std::fprintf(stderr, "could not load %s\n", scene.c_str());
		return 1;
	}
	raytrail::systems::transform_update(); // world matrices, before the BVH is built

	// The sky is the scene's: --sky, --ambient, --sky-map and --sky-rotation change the scene's own.
	if (sky >= 0.0f || ambient >= 0.0f || !sky_map.empty() || sky_rotation > -360.0f) {
		raytrail::scene::Environment env = raytrail::scene::environment(raytrail::get_registry());
		if (sky >= 0.0f) env.intensity = sky;
		if (ambient >= 0.0f) env.ambient = ambient;
		if (!sky_map.empty()) env.map = sky_map == "none" ? std::string() : sky_map;
		if (sky_rotation > -360.0f) env.rotation = sky_rotation;
		raytrail::scene::set_environment(raytrail::get_registry(), env);
	}

	raytrail::components::CameraComponent camera;
	camera.target = target;
	camera.fov = fov;
	raytrail::components::TransformComponent camera_transform;
	camera_transform.position = eye;

	// --- The real-time renderer, as the editor's viewport draws it ---
	if (rasterizer) {
		raytrail::render::init();
		RenderTexture2D rt_tex = LoadRenderTexture(width, height);
		auto draw_frame = [&]() {
			// The shadow pass binds its own framebuffer, so it runs before the target.
			if (shadows) raytrail::render::render_shadows(eye);
			BeginTextureMode(rt_tex);
			raytrail::render::clear_world(raytrail::Color{ 30, 30, 30, 255 });
			// At the path tracer's exposure: 0.6 unless --exposure says otherwise.
			const float view_exposure = exposure >= 0.0f ? exposure : 0.6f;
			raytrail::render::draw_sky(raytrail::scene::environment(raytrail::get_registry()), camera_transform, camera, view_exposure);
			raytrail::render::render_world(&camera_transform, &camera, view_exposure);
			EndTextureMode();
		};
		// Timing several frames, skip a few first: the first one pays for driver-side
		// shader and buffer setup, which is not the steady state being measured.
		if (frames > 1)
			for (int i = 0; i < 3; ++i) draw_frame();
		auto t0 = Clock::now();
		for (int i = 0; i < frames; ++i) draw_frame();
		// Draw calls are asynchronous; the readback waits for all of them, so it
		// belongs inside the timing (once, amortized over the frames).
		Image img = LoadImageFromTexture(rt_tex.texture);
		const double frame_ms = ms_since(t0) / frames;

		ImageFlipVertical(&img); // the render texture is stored bottom-up
		ExportImage(img, out.c_str());
		UnloadImage(img);
		UnloadRenderTexture(rt_tex);
		std::printf("%s | %dx%d | rasterizador | sombras %s | %d fotogramas | %.2f ms/fotograma | %.0f fps\n",
			out.c_str(), width, height, shadows ? "sí" : "no", frames, frame_ms, 1000.0 / frame_ms);
		raytrail::render::shutdown();
		CloseWindow();
		return 0;
	}

	raytrail::systems::RaytracerSystem rt;
	rt.current_backend = backend;
	rt.seed_salt = seed;
	if (exposure >= 0.0f) rt.exposure = exposure;
	if (firefly >= 0.0f) rt.firefly_clamp = firefly;
	rt.aperture = aperture;
	if (focus >= 0.0f) rt.focus_distance = focus;
	rt.enable_indirect = gi;
	rt.enable_soft_shadows = soft;
	rt.enable_reflections = refl;
	rt.enable_refraction = refr;
	rt.debug_view = view;
	if (cost_max > 0) rt.bvh_cost_max = cost_max;
	if (noise_max > 0.0f) rt.noise_max = noise_max;
	rt.light_bounce = light_bounce;
	rt.light_bounce_only = light_bounce_only;
	rt.techniques = techniques;
	rt.compare = compare;
	rt.compare_split = split;
	rt.noise_filter = filter;
	rt.filter_finished_only = true; // as the export

	rt.on_start(width, height);
	if (backend == RenderBackend::GPU && rt.get_texture()->id == 0) {
		std::fprintf(stderr, "no output texture\n");
		return 1;
	}
	// Without its compute shader the tracer renders on the CPU instead, which
	// would be timed and reported as the GPU.
	if (backend == RenderBackend::GPU && !rt.gpu_ready()) {
		std::fprintf(stderr, "the GPU backend is unavailable (no raytracer.comp)\n");
		return 1;
	}

	// Export configuration (EditorApp's "Render & Save").
	rt.accumulate = true;
	rt.preview_samples = samples;
	rt.max_bounces = bounces;

	auto t_build = Clock::now();
	rt.reset_accumulation(&raytrail::get_registry()); // BVH + GPU buffers
	double build_ms = ms_since(t_build);

	double rebuild_ms = 0.0;
	if (rebuilds > 0) {
		auto t_rebuild = Clock::now();
		for (int i = 0; i < rebuilds; ++i) rt.reset_accumulation(&raytrail::get_registry());
		rebuild_ms = ms_since(t_rebuild) / rebuilds;
	}

	// RT Play: whole frames of `samples` samples, as the editor's Play mode with
	// the path tracer and the game runtime render them (the image restarts each
	// frame). Timed after a short warm-up, with one readback at the end.
	if (play_frames > 0) {
		rt.play_samples_per_frame = samples;
		auto wait_gpu = [&]() {
			if (backend != RenderBackend::GPU) return;
			Texture2D* tex = rt.get_texture();
			RL_FREE(rlReadTexturePixels(tex->id, tex->width, tex->height, tex->format));
		};
		for (int i = 0; i < 3; ++i) rt.render_realtime_frame(raytrail::get_registry(), camera, camera_transform);
		wait_gpu();
		auto t_play = Clock::now();
		for (int i = 0; i < play_frames; ++i) rt.render_realtime_frame(raytrail::get_registry(), camera, camera_transform);
		wait_gpu();
		const double frame_ms = ms_since(t_play) / play_frames;
		if (filter && !rt.can_filter()) {
			std::fprintf(stderr, "the noise filter is unavailable: the frames went without it\n");
			return 1;
		}
		rt.export_to_png(out);
		std::printf("%s | %dx%d | RT Play | %d spp/frame | %d bounces | %s | %s%d frames | %.3f ms/frame\n",
			out.c_str(), width, height, samples, bounces, backend == RenderBackend::GPU ? "GPU" : "CPU",
			filter ? "noise filter | " : "", play_frames, frame_ms);
		rt.on_stop();
		CloseWindow();
		return 0;
	}

	auto t0 = Clock::now();
	while (rt.get_sample_count() < samples)
		rt.on_update(raytrail::get_registry(), camera, camera_transform);
	if (backend == RenderBackend::GPU) {
		// Dispatches are asynchronous: a readback waits for all of them.
		Texture2D* tex = rt.get_texture();
		void* px = rlReadTexturePixels(tex->id, tex->width, tex->height, tex->format);
		RL_FREE(px);
	}
	double render_ms = ms_since(t0);
	// Without a build it needs (a debug view's, or one without the BVH), the
	// GPU leaves the image to the CPU.
	if (backend == RenderBackend::GPU && !rt.gpu_builds_ready(view, rt.techniques, rt.compare)) {
		std::fprintf(stderr, "a GPU build of raytracer.comp is unavailable (DEBUG_VIEWS, NOISE_VIEW or NO_BVH failed): "
			"it rendered on the CPU\n");
		return 1;
	}
	if ((filter || compare == raytrail::systems::RaytracerSystem::Compare::Filter) && !rt.can_filter()) {
		std::fprintf(stderr, "the noise filter is unavailable: the image went without it\n");
		return 1;
	}
	rt.export_to_png(out);

	if (rebuilds > 0) std::printf("rebuild %.3f ms (mean of %d)\n", rebuild_ms, rebuilds);
	std::printf("%s | %dx%d | %d spp | %d bounces | %s | GI %s | %sbuild %.1f ms | "
		"render %.1f ms | %.3f ms/sample\n",
		out.c_str(), width, height, rt.get_sample_count(), bounces,
		backend == RenderBackend::GPU ? "GPU" : "CPU", gi ? "on" : "off", filter ? "noise filter | " : "",
		build_ms, render_ms, render_ms / rt.get_sample_count());

	rt.on_stop();
	CloseWindow();
	return 0;
}
