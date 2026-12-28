#pragma once

#include <raylib.h>

#include <string>
#include <vector>
#include <filesystem>
#include <functional>

namespace editor {

	class ProjectHubPanel {
	public:
		void on_imgui_render(float dt); // the whole frame, ImGui's own included: `dt` seconds after the last

		// Frees the background texture once a project is loaded (the hub is gone).
		void unload_background();

		void set_recent_projects(const std::vector<std::string>& recents) { m_RecentProjects = recents; }
		// Folder new projects are created in (remembered by the editor config).
		void set_project_location(const std::string& location);

		// Which side the hub shows: Learn (the course) or Create (projects).
		bool learn_tab() const { return m_LearnTab; }
		void set_learn_tab(bool learn) { m_LearnTab = learn; }
		// Create's side, its name field ready to type in (File > New Project...).
		void show_new_project();

		// Callbacks back to the Editor App
		std::function<void(const std::filesystem::path&)> on_project_open;
		std::function<void(const std::filesystem::path&)> on_project_create;
		// A recent entry pointed at a folder that no longer exists — drop it.
		std::function<void(const std::string&)> on_recent_remove;
		// The Learn side's contents (the course's map), and a side chosen.
		std::function<void()> draw_learn;
		std::function<void()> on_tab_changed;
		// A language chosen beside the version (its code, "es"): the editor shows it from
		// the next frame on, and keeps it.
		std::function<void(const std::string& code)> on_language;

	private:
		// Learn and Create, two cards to choose between.
		void draw_tabs();
		void draw_new_project();
		void draw_recent_projects();
		// Folder picker for the new-project location; returns "" if cancelled.
		std::string pick_location();
		// "Open...": a project folder that isn't in the recents list.
		void open_existing_project();

	private:
		char m_ProjectName[128] = "MyGame";
		char m_ProjectLocation[512] = "";
		std::vector<std::string> m_RecentProjects;
		std::string m_Error; // shown under the buttons; empty = no error
		bool m_LearnTab = true;
		bool m_FocusName = false; // the name field takes the keyboard next frame

		Texture2D m_Background{};
		Texture2D m_Logo{};
		bool m_TriedLoadBackground = false;
	};

}
