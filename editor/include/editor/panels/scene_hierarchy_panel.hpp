#pragma once
#include <raylib.h>
#include <raytrail/ecs/ecs.hpp>

#include "editor/core/icommands.hpp"

#include <vector>

namespace editor {

	class SceneHierarchyPanel {
	public:
		SceneHierarchyPanel() = default;

		void set_context(raytrail::Registry* context);
		void on_imgui_render(editor::CommandHistory& command_history);

		// --- Selection ---
		// One entity is active: the Inspector shows it and the gizmo sits on it.
		// Others can be selected along with it (Ctrl/Shift+click) for what
		// applies to all of them: delete, duplicate, move, reparent, paste.

		// The active entity (invalid when nothing is selected).
		raytrail::Entity get_selected_entity() const {
			if (m_SelectionContext == raytrail::entity::null || m_Context == nullptr) {
				return raytrail::Entity(); // Returns an invalid entity
			}
			return m_Context->get_entity(m_SelectionContext);
		}

		// Every selected entity, the active one included. May hold an id that
		// was destroyed this frame: check is_alive.
		const std::vector<raytrail::entity::entity_id>& get_selection() const { return m_Selection; }
		bool is_selected(raytrail::entity::entity_id entity) const;

		// Selects only `entity` (null clears the selection).
		void set_selected_entity(raytrail::entity::entity_id entity);
		void set_selected_entity(raytrail::Entity entity) { set_selected_entity(entity.get_id()); }
		// Adds `entity` to the selection as the active one, or removes it.
		void toggle_selected(raytrail::entity::entity_id entity);
		void set_selection(const std::vector<raytrail::entity::entity_id>& entities, raytrail::entity::entity_id active);
		void select_all();

		// The selected entities with no selected ancestor: moving or reparenting
		// these carries the rest of the selection along.
		std::vector<raytrail::entity::entity_id> selection_roots() const;

		// Drops ids of entities that were destroyed (an undo, a delete). Call
		// at the start of a frame: mini-ecs recycles a destroyed id at the end
		// of the frame, and a stale id would then select whatever reuses it.
		void prune_selection();

		// Undoable operations on the whole selection (shortcuts, Edit menu and
		// the context menu share them).
		void delete_selection(editor::CommandHistory& command_history);
		void duplicate_selection(editor::CommandHistory& command_history);
		void unparent_selection(editor::CommandHistory& command_history);

		// Starts inline-renaming `entity` (F2 / double-click / context menu).
		void begin_rename(raytrail::entity::entity_id entity);

		// The editor camera's position and look-at point: new entities appear
		// where the view meets the ground, and a new camera takes this view.
		void set_view(Vector3 eye, Vector3 target) { m_ViewEye = eye; m_ViewTarget = target; }

	private:
		// One row (and, unless `flat`, its children). Flat rows are leaves: the
		// search results list matches without their subtrees.
		void draw_entity_node(raytrail::entity::entity_id entity, editor::CommandHistory& command_history, bool flat = false);
		void draw_rename_field(raytrail::entity::entity_id entity, editor::CommandHistory& command_history);
		// Create-entity menu items, shared by the "+" button and right-click
		// on empty space. New entities go under `parent` (null = root).
		void draw_create_menu(editor::CommandHistory& command_history, raytrail::entity::entity_id parent);
		// Flat list of the entities whose name contains the search text.
		void draw_filtered(editor::CommandHistory& command_history);

		// Shift+click: the rows between the anchor and `to`, as last drawn.
		void select_range(raytrail::entity::entity_id to);
		// The entities a drag of `dragged` moves: the selection's roots when
		// it's part of the selection, otherwise just itself.
		std::vector<raytrail::entity::entity_id> drag_movers(raytrail::entity::entity_id dragged) const;

	private:
		raytrail::Registry* m_Context = nullptr;
		raytrail::entity::entity_id m_SelectionContext = raytrail::entity::null; // the active entity
		std::vector<raytrail::entity::entity_id> m_Selection;              // all selected, active included
		raytrail::entity::entity_id m_RangeAnchor = raytrail::entity::null;      // Shift+click pivot

		// A plain click on a row of a multi-selection selects only that row
		// on release, unless it started a drag (which moves the whole set).
		raytrail::entity::entity_id m_PendingClick = raytrail::entity::null;
		bool m_DragStarted = false;

		// Rows in the order they were drawn (last frame / this frame).
		std::vector<raytrail::entity::entity_id> m_RowOrder;
		std::vector<raytrail::entity::entity_id> m_RowOrderBuilding;

		// --- Search ---
		char m_Filter[128] = {};

		// --- Editor view (set_view) ---
		Vector3 m_ViewEye = { 7.07f, 5.0f, 7.07f };
		Vector3 m_ViewTarget = { 0.0f, 0.0f, 0.0f };

		// --- Inline rename state ---
		raytrail::entity::entity_id m_RenamingEntity = raytrail::entity::null;
		char m_RenameBuffer[256] = {};
		bool m_RenameFocusPending = false;
	};

}
