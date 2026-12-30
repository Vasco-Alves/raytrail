// The shipped game runtime: a minimal raytrail::Application that loads a packaged
// project and runs it in play mode. Next to this executable the editor's
// "File > Export Game..." places:
//
//   <GameName>.exe       this runtime, renamed
//   game_config.json     window settings + which scene to boot
//   assets/shaders/      the engine's runtime shaders   (mounted as engine://)
//   data/                the project's exported content (mounted as game://)
//
// No editor, no ImGui — just the engine loop: scripts -> physics -> transforms,
// rendered from the scene's active CameraComponent.

#include <raytrail/core/discrete_gpu.hpp>
#include <raytrail/core/engine.hpp>
#include <raytrail/core/application.hpp>
#include <raytrail/core/vfs.hpp>
#include <raytrail/core/events.hpp>
#include <raytrail/core/logger.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/scene/environment.hpp>
#include <raytrail/scene/scene_manager.hpp>
#include <raytrail/systems/physics_system.hpp>
#include <raytrail/systems/audio_system.hpp>
#include <raytrail/systems/raytracer_system.hpp>
#include <raytrail/ecs/components.hpp>
#include <raytrail/ecs/ecs.hpp>

#include <raylib.h>
#include <raymath.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

	// Capability marker the editor's exporter scans for inside this binary, so
	// it can refuse to package a feature the runtime was built without (e.g. a
	// raytraced export with a stale game.exe — the game would silently fall
	// back to raster). Logged at boot, which also keeps the string referenced
	// and alive through release-build optimization. One self-contained marker
	// per capability; never reword existing ones.
	constexpr const char* kCapRaytraced = "me-runtime-cap:raytraced;";

	struct GameConfig {
		std::string name = "Raytrail Game";
		std::string main_scene = "game://scenes/main.json";
		int width = 1280;
		int height = 720;
		bool vsync = true;
		// The tone curve's exposure: the path-traced image's, or the raster view's.
		float exposure = 0.6f;

		// "raytraced": render through the real-time path tracer instead of the
		// rasterizer (retro/pixelated games — the low internal resolution is what
		// buys the per-frame samples). Settings captured at export time.
		bool raytraced = false;
		float rt_resolution_scale = 0.25f;
		int rt_samples_per_frame = 8;
		int rt_bounces = 3;
		bool rt_lock_noise_pattern = true;
		bool rt_noise_filter = false;
		float rt_firefly_clamp = 20.0f;
		bool rt_soft_shadows = true;
		bool rt_reflections = true;
		bool rt_refraction = true;
		bool rt_indirect = true;
	};

	GameConfig load_game_config(const std::filesystem::path& dir) {
		GameConfig cfg;
		std::ifstream ifs(dir / "game_config.json");
		if (!ifs) return cfg; // defaults still give a window + clear error logs
		try {
			nlohmann::json j;
			ifs >> j;
			cfg.name = j.value("name", cfg.name);
			cfg.main_scene = j.value("main_scene", cfg.main_scene);
			cfg.width = j.value("width", cfg.width);
			cfg.height = j.value("height", cfg.height);
			cfg.vsync = j.value("vsync", cfg.vsync);
			cfg.exposure = j.value("exposure", cfg.exposure);
			cfg.raytraced = (j.value("renderer", "raster") == "raytraced");
			if (cfg.raytraced && j.contains("rt")) {
				const auto& rt = j["rt"];
				cfg.rt_resolution_scale = rt.value("resolution_scale", cfg.rt_resolution_scale);
				cfg.rt_samples_per_frame = rt.value("samples_per_frame", cfg.rt_samples_per_frame);
				cfg.rt_bounces = rt.value("bounces", cfg.rt_bounces);
				cfg.rt_lock_noise_pattern = rt.value("lock_noise_pattern", cfg.rt_lock_noise_pattern);
				cfg.rt_noise_filter = rt.value("noise_filter", cfg.rt_noise_filter);
				cfg.rt_firefly_clamp = rt.value("firefly_clamp", cfg.rt_firefly_clamp);
				cfg.rt_soft_shadows = rt.value("soft_shadows", cfg.rt_soft_shadows);
				cfg.rt_reflections = rt.value("reflections", cfg.rt_reflections);
				cfg.rt_refraction = rt.value("refraction", cfg.rt_refraction);
				cfg.rt_indirect = rt.value("indirect", cfg.rt_indirect);
			}
		} catch (...) {
			raytrail::logger::warn("game_config.json could not be parsed - using defaults.");
		}
		return cfg;
	}

	class GameApp : public raytrail::Application {
	public:
		explicit GameApp(GameConfig cfg) : m_Config(std::move(cfg)) {}

		void on_start() override {
			// The engine logs through the event bus (the editor shows them in its
			// console panel); a shipped game has no console panel, so echo them to
			// stdout — otherwise load errors in an exported game vanish silently.
			raytrail::get_event_bus().subscribe<raytrail::events::LogEvent>([](raytrail::events::LogEvent* e) {
				const char* tag = e->level == raytrail::logger::LogLevel::Error ? "[ERROR] "
					: e->level == raytrail::logger::LogLevel::Warning ? "[WARN]  " : "[INFO]  ";
				std::printf("%s%s\n", tag, e->message.c_str());
				std::fflush(stdout);
				});

			raytrail::logger::info(std::string("Runtime capabilities: ") + kCapRaytraced);

			// Mounts mirror the editor's: engine shaders next to the exe, the
			// packaged project content under data/.
			raytrail::vfs::mount("engine", "assets");
			raytrail::vfs::mount("game", "data");

			// Lua's Engine.quit(): in the shipped game it closes the window.
			// (The flag is only read after the frame, so firing mid-script is safe.)
			raytrail::get_event_bus().subscribe<raytrail::events::QuitRequestedEvent>([](raytrail::events::QuitRequestedEvent*) {
				raytrail::close_application();
				});

			raytrail::render::init();
			raytrail::physics::init();

			if (!raytrail::scene_manager::load(m_Config.main_scene)) {
				raytrail::logger::error("Could not load the main scene: " + m_Config.main_scene);
			}

			// Raytraced renderer: the real-time path tracer at a low internal
			// resolution, upscaled to the window (nearest filter = crisp pixels).
			if (m_Config.raytraced) {
				m_Raytracer = std::make_unique<raytrail::systems::RaytracerSystem>();
				m_Raytracer->play_samples_per_frame = m_Config.rt_samples_per_frame;
				m_Raytracer->lock_noise_pattern = m_Config.rt_lock_noise_pattern;
				m_Raytracer->noise_filter = m_Config.rt_noise_filter;
				m_Raytracer->max_bounces = m_Config.rt_bounces;
				m_Raytracer->resolution_scale = m_Config.rt_resolution_scale;
				m_Raytracer->exposure = m_Config.exposure;
				m_Raytracer->firefly_clamp = m_Config.rt_firefly_clamp;
				// (Its sky is the scene's: the tracer takes it from the registry.)
				m_Raytracer->enable_soft_shadows = m_Config.rt_soft_shadows;
				m_Raytracer->enable_reflections = m_Config.rt_reflections;
				m_Raytracer->enable_refraction = m_Config.rt_refraction;
				m_Raytracer->enable_indirect = m_Config.rt_indirect;
				// The first run on a PC waits for the driver to compile its shader, a
				// second or more: the game starts rasterized rather than frozen.
				m_Raytracer->compile_in_background = true;
				m_Raytracer->on_start(internal_w(raytrail::get_window_width()), internal_h(raytrail::get_window_height()));
				raytrail::logger::info("Renderer: raytraced (" + std::to_string(m_Raytracer->get_width()) + "x"
					+ std::to_string(m_Raytracer->get_height()) + " internal, "
					+ std::to_string(m_Config.rt_samples_per_frame) + " spp/frame" + (m_Config.rt_noise_filter ? ", noise filter)" : ")"));
			}

			// The runtime IS play mode: start simulating immediately.
			raytrail::physics::on_play(raytrail::get_registry());
			raytrail::set_playing(true);
			raytrail::get_event_bus().publish<raytrail::events::PlayStateChangedEvent>(true);
		}

		void on_update(float dt) override {
			(void)dt; // scripts/physics advance in the engine's world_update

			// 3D audio follows the active camera.
			const raytrail::components::TransformComponent* t = nullptr;
			const raytrail::components::CameraComponent* c = nullptr;
			find_view(t, c);

			Vector3 pos = { t->position.x, t->position.y, t->position.z };
			Vector3 target = { c->target.x, c->target.y, c->target.z };
			Vector3 fwd = Vector3Normalize(Vector3Subtract(target, pos));
			Vector3 up = Vector3Normalize({ c->up.x, c->up.y, c->up.z });
			raytrail::systems::audio_update(raytrail::get_registry(), pos, fwd, up);

			// The path-traced frame is rendered here, outside the draw bracket
			// (same flow the editor uses); on_render just blits the result.
			if (m_Raytracer) {
				m_Raytracer->render_realtime_frame(raytrail::get_registry(), *c, *t);
				limit_while_compiling();
			}
		}

		void on_render() override {
			if (m_Raytracer && m_Raytracer->has_image()) {
				ClearBackground(BLACK);
				Texture2D* tex = m_Raytracer->get_texture();
				Rectangle src = { 0, 0, (float)tex->width, (float)tex->height };
				Rectangle dst = { 0, 0, (float)GetScreenWidth(), (float)GetScreenHeight() };
				// raylib textures default to point filtering — chunky pixels for free.
				DrawTexturePro(*tex, src, dst, { 0, 0 }, 0.0f, WHITE);
				return;
			}

			const raytrail::components::TransformComponent* t = nullptr;
			const raytrail::components::CameraComponent* c = nullptr;
			find_view(t, c);

			// Shadow pass first (it binds its own framebuffer), then the scene's
			// sky, then the world in front of it.
			raytrail::render::render_shadows({ t->position.x, t->position.y, t->position.z });
			raytrail::render::clear_world(raytrail::Color{ 30, 30, 30, 255 });
			raytrail::render::draw_sky(raytrail::scene::environment(raytrail::get_registry()), *t, *c, m_Config.exposure);
			raytrail::render::render_world(t, c, m_Config.exposure);
		}

		void on_resize(int width, int height) override {
			if (m_Raytracer) m_Raytracer->resize(internal_w(width), internal_h(height));
		}

		void on_shutdown() override {
			if (m_Raytracer) m_Raytracer->on_stop();
			raytrail::physics::on_stop();
		}

	private:
		// A game without vsync draws hundreds of frames a second, and the driver's
		// compiler can then take twice as long (measured): no more than the screen
		// shows until it's done.
		void limit_while_compiling() {
			if (m_Config.vsync || m_Raytracer->compiling() == m_Limited) return;
			m_Limited = !m_Limited;
			const int refresh = GetMonitorRefreshRate(GetCurrentMonitor());
			raytrail::set_target_fps(!m_Limited ? 0 : refresh > 0 ? refresh : 60);
		}

		int internal_w(int window_w) const { return std::max(1, (int)(window_w * m_Config.rt_resolution_scale)); }
		int internal_h(int window_h) const { return std::max(1, (int)(window_h * m_Config.rt_resolution_scale)); }

		// The scene's active camera — or a fixed fallback view, so a scene
		// without a camera shows the world instead of a black screen.
		void find_view(const raytrail::components::TransformComponent*& out_t,
			const raytrail::components::CameraComponent*& out_c) {
			static raytrail::components::TransformComponent s_fallback_t{
				{ 0.0f, 5.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } };
			static raytrail::components::CameraComponent s_fallback_c{};
			out_t = &s_fallback_t;
			out_c = &s_fallback_c;

			auto& reg = raytrail::get_registry();
			for (auto [e, cam] : reg.view<raytrail::components::CameraComponent>()) {
				if (!cam.active) continue;
				if (auto* t = reg.try_get_component<raytrail::components::TransformComponent>(e)) {
					out_t = t;
					out_c = &cam;
					return;
				}
			}
		}

		GameConfig m_Config;
		std::unique_ptr<raytrail::systems::RaytracerSystem> m_Raytracer; // null = raster renderer
		bool m_Limited = false; // the frame rate, by limit_while_compiling()
	};

} // namespace

int main() {
	// Run relative to the executable so double-clicking from anywhere works.
	std::filesystem::path app_dir = GetApplicationDirectory();
	std::error_code ec;
	std::filesystem::current_path(app_dir, ec);

	GameConfig cfg = load_game_config(app_dir);

	raytrail::AppConfig engine_cfg;
	engine_cfg.title = cfg.name;
	engine_cfg.width = cfg.width;
	engine_cfg.height = cfg.height;
	engine_cfg.vsync = cfg.vsync;

	GameApp app(cfg);
	if (!raytrail::run(app, engine_cfg)) {
		raytrail::show_error(cfg.name, raytrail::window_error().text(cfg.name));
		return 1;
	}
	return 0;
}
