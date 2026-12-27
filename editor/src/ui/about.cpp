#include "editor/ui/about.hpp"
#include "editor/ui/ui.hpp"

#include "editor/ui/i18n.hpp"
#include <imgui.h>
#include <raylib.h>
#include <raytrail/core/version.hpp>

// Only for their versions: each library's own macros, so the list follows the submodules.
#include <Jolt/Jolt.h>
#include <lua.h>
#include <nlohmann/json_fwd.hpp>
#include <sol/version.hpp>

#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>

#define RAYTRAIL_ABOUT_STR_(x) #x
#define RAYTRAIL_ABOUT_STR(x) RAYTRAIL_ABOUT_STR_(x)

namespace editor::ui {

	namespace {

		constexpr const char* kJoltVersion = RAYTRAIL_ABOUT_STR(JPH_VERSION_MAJOR) "." RAYTRAIL_ABOUT_STR(JPH_VERSION_MINOR) "." RAYTRAIL_ABOUT_STR(JPH_VERSION_PATCH);
		constexpr const char* kLuaVersion = LUA_VERSION_MAJOR "." LUA_VERSION_MINOR "." LUA_VERSION_RELEASE;
		constexpr const char* kJsonVersion = RAYTRAIL_ABOUT_STR(NLOHMANN_JSON_VERSION_MAJOR) "." RAYTRAIL_ABOUT_STR(NLOHMANN_JSON_VERSION_MINOR) "." RAYTRAIL_ABOUT_STR(NLOHMANN_JSON_VERSION_PATCH);

		struct Credit {
			const char* name;
			const char* url;
			const char* version; // "" when the library gives none
			const char* license;
			const char* use;     // what it does in Raytrail
		};

		// What Raytrail is built on. THIRD_PARTY_NOTICES.txt gives each one's copyright and
		// license text: a library added here goes there too.
		constexpr Credit kCredits[] = {
			{ "raylib", "https://www.raylib.com", RAYLIB_VERSION, "zlib", N_("the window, input, OpenGL, sound, model files") },
			{ "Dear ImGui", "https://github.com/ocornut/imgui", IMGUI_VERSION, "MIT", N_("the editor's interface") },
			{ "rlImGui", "https://github.com/raylib-extras/rlImGui", "", "zlib", N_("Dear ImGui drawn with raylib") },
			{ "ImGuizmo", "https://github.com/CedricGuillemet/ImGuizmo", "", "MIT", N_("the move, rotate and scale gizmos") },
			{ "Jolt Physics", "https://github.com/jrouwe/JoltPhysics", kJoltVersion, "MIT", N_("rigid bodies and collisions in Play") },
			{ "Lua", "https://www.lua.org", kLuaVersion, "MIT", N_("the scripts, and the lessons' code") },
			{ "sol2", "https://github.com/ThePhD/sol2", SOL_VERSION_STRING, "MIT", N_("Lua bound to C++") },
			{ "nlohmann/json", "https://github.com/nlohmann/json", kJsonVersion, "MIT", N_("scenes, projects, animations, settings") },
			{ "mini-ecs", "https://github.com/Vasco-Alves/mini-ecs", "", "MIT", N_("entities and their components") },
			{ "Portable File Dialogs", "https://github.com/samhocevar/portable-file-dialogs", "", "WTFPL", N_("the system's file dialogs") },
			{ "Roboto", "https://fonts.google.com/specimen/Roboto", "", "Apache 2.0", N_("the interface's font") },
			{ "ProggyForever", "https://github.com/ocornut/proggyforever", "", "MIT", N_("the code's font") },
			{ "Font Awesome", "https://fontawesome.com", "6", "SIL OFL 1.1", N_("the icons") },
			{ "Kloofendal 48d (Poly Haven)", "https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky", "1K", "CC0",
				N_("the demo's HDR sky, by Greg Zaal and Jarod Guest") },
		};

		struct Link {
			const char* name;
			const char* url;
		};

		// The libraries raylib builds in (the notices list them all).
		constexpr Link kInsideRaylib[] = {
			{ "GLFW", "https://www.glfw.org" },
			{ "miniaudio", "https://miniaud.io" },
			{ "stb", "https://github.com/nothings/stb" },
			{ "cgltf", "https://github.com/jkuhlmann/cgltf" },
			{ "tinyobjloader-c", "https://github.com/syoyo/tinyobjloader-c" },
		};

		constexpr const char* kProjectUrl = "https://github.com/Vasco-Alves/raytrail";
		constexpr const char* kStanfordUrl = "https://graphics.stanford.edu/data/3Dscanrep/";
		constexpr const char* kNoticesFile = "THIRD_PARTY_NOTICES.txt";
		// Their copy on the repository's default branch, for when none is beside the executable.
		constexpr const char* kNoticesUrl = "https://github.com/Vasco-Alves/raytrail/blob/HEAD/THIRD_PARTY_NOTICES.txt";

		// THIRD_PARTY_NOTICES.txt beside the executable (the package has it there, and the build
		// copies it there), in UTF-8 as ImGui's shell takes it; empty if it isn't there.
		std::string local_notices() {
			namespace fs = std::filesystem;
			std::error_code ec;
			const fs::path path = fs::path(GetApplicationDirectory()) / kNoticesFile;
			if (!fs::is_regular_file(path, ec)) return {};
			const std::u8string utf8 = path.u8string();
			return std::string(utf8.begin(), utf8.end());
		}

		// Opens the notices beside the executable in the system's viewer, or their copy online if
		// there are none or nothing opens them.
		void open_notices(const std::string& local) {
			ImGuiPlatformIO& io = ImGui::GetPlatformIO();
			if (!io.Platform_OpenInShellFn) return;
			if (!local.empty() && io.Platform_OpenInShellFn(ImGui::GetCurrentContext(), local.c_str())) return;
			io.Platform_OpenInShellFn(ImGui::GetCurrentContext(), kNoticesUrl);
		}

		void faint(const char* text) {
			ImGui::TextColored(col::text_faint, "%s", text);
		}

	} // namespace

	void about_contents() {
		heading("Raytrail");
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(col::text_faint, "v%s", RAYTRAIL_VERSION_STRING);
		dim_text(tr("A lab for learning how a path tracer makes an image."));
		dim_text(tr("Build a scene, watch it trace, open any pixel to see how it formed."));
		ImGui::Spacing();
		ImGui::TextUnformatted(tr("(c) 2025-2026 Vasco Alves - MIT License"));
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 2.0f);
		ImGui::TextLinkOpenURL("github.com/Vasco-Alves/raytrail", kProjectUrl);

		ImGui::Spacing();
		ImGui::Spacing();
		ImGui::TextColored(col::text_dim, "%s", tr("Built on"));
		constexpr ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;
		if (ImGui::BeginTable("##credits", 4, flags)) {
			ImGui::TableSetupColumn(tr("Library"));
			ImGui::TableSetupColumn(tr("Version"));
			ImGui::TableSetupColumn(tr("License"));
			ImGui::TableSetupColumn(tr("Used for"));
			ImGui::TableHeadersRow();
			for (const Credit& c : kCredits) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextLinkOpenURL(c.name, c.url);
				ImGui::TableNextColumn();
				faint(c.version);
				ImGui::TableNextColumn();
				ImGui::TextColored(col::text_dim, "%s", c.license);
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(tr(c.use));
			}
			ImGui::EndTable();
		}

		ImGui::Spacing();
		ImGui::PushFont(nullptr, kFontSizeSmall);
		faint(tr("Inside raylib:"));
		for (size_t i = 0; i < std::size(kInsideRaylib); ++i) {
			ImGui::SameLine();
			ImGui::TextLinkOpenURL(kInsideRaylib[i].name, kInsideRaylib[i].url);
			ImGui::SameLine(0.0f, 0.0f);
			faint(i + 1 < std::size(kInsideRaylib) ? "," : tr(" and more."));
		}
		faint(tr("The demo's dragon is the Stanford Dragon, from the"));
		ImGui::SameLine();
		ImGui::TextLinkOpenURL("Stanford 3D Scanning Repository", kStanfordUrl);
		ImGui::SameLine(0.0f, 0.0f);
		faint(",");
		faint(tr("courtesy of the Stanford Computer Graphics Laboratory: not for commercial use."));
		faint(tr("Every license, in full:"));
		ImGui::SameLine();
		static const std::string local = local_notices();
		if (ImGui::TextLink(kNoticesFile)) open_notices(local);
		ImGui::SetItemTooltip(tr("Open '%s'"), local.empty() ? kNoticesUrl : local.c_str());
		ImGui::PopFont();
	}

} // namespace editor::ui

#undef RAYTRAIL_ABOUT_STR
#undef RAYTRAIL_ABOUT_STR_
