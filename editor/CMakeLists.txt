project(editor CXX)

set(EDITOR_SOURCES
    "src/main.cpp"
    "src/core/editor_app.cpp"
    "src/core/editor_offline_render.cpp"
    "src/learn/code_exercise.cpp"
    "src/learn/code_painter.cpp"
    "src/learn/code_view.cpp"
    "src/learn/editor_learn.cpp"
    "src/learn/figures.cpp"
    "src/learn/figures_space.cpp"
    "src/learn/figures_rays.cpp"
    "src/learn/figures_light.cpp"
    "src/learn/figures_noise.cpp"
    "src/learn/figures_filter.cpp"
    "src/learn/figures_speed.cpp"
    "src/learn/figures_raster.cpp"
    "src/learn/figures_shading.cpp"
    "src/learn/learn_panel.cpp"
    "src/learn/lessons.cpp"
    "src/panels/animation_panel.cpp"
    "src/panels/camera_preview_panel.cpp"
    "src/panels/console_panel.cpp"
    "src/panels/content_browser_panel.cpp"
    "src/panels/inspector_panel.cpp"
    "src/panels/path_inspector_panel.cpp"
    "src/panels/project_hub_panel.cpp"
    "src/panels/scene_hierarchy_panel.cpp"
    "src/panels/trail_view_panel.cpp"
    "src/panels/viewport_panel.cpp"
    "src/ui/about.cpp"
    "src/ui/code_box.cpp"
    "src/ui/code_text.cpp"
    "src/ui/i18n.cpp"
    "src/ui/rich_text.cpp"
    "src/ui/toast.cpp"
    "src/ui/ui.cpp"
    "src/utils/file_dialogs.cpp"
    "${CMAKE_SOURCE_DIR}/vendor/imguizmo/ImGuizmo.cpp"
)

add_executable(editor ${EDITOR_SOURCES})

# The product is "Raytrail"; the editor ships as Raytrail.exe.
set_target_properties(editor PROPERTIES OUTPUT_NAME "Raytrail")

# Windows file icon (the window/taskbar icon is set at runtime from assets/icon.png).
if(WIN32)
    target_sources(editor PRIVATE "resources/app.rc")
endif()

# Tell the editor where its own headers and ImGuizmo are
target_include_directories(editor PRIVATE 
    "include"
    "${CMAKE_SOURCE_DIR}/vendor/imguizmo"
)

# Link the Engine, ImGui, and Raylib
target_link_libraries(editor PRIVATE engine imgui raylib Jolt)

# Copy runtime assets next to the executable after every build:
#  - engine/assets: shaders (owned by the engine, shared by any front-end)
#  - editor/assets: editor-only assets (shipped default layouts)
add_custom_command(TARGET editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_SOURCE_DIR}/engine/assets"
    "$<TARGET_FILE_DIR:editor>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    "$<TARGET_FILE_DIR:editor>/assets"
    # Help > About opens the notices beside the executable, as in the package.
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt"
    "$<TARGET_FILE_DIR:editor>"
    COMMENT "Copying engine + editor assets to build directory..."
)

# The lessons and the languages' words are edited by hand, the editor untouched:
# copy them on every build, not only when the editor relinks, or an edited file
# would leave the old one in its place. Each folder is emptied first: a file
# renamed or taken out would stay behind.
add_custom_target(editor_lessons ALL
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:editor>/assets/lessons"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/lessons"
    "$<TARGET_FILE_DIR:editor>/assets/lessons"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:editor>/assets/lang"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/lang"
    "$<TARGET_FILE_DIR:editor>/assets/lang"
    COMMENT "Copying the lessons and the languages to the build directory..."
)
add_dependencies(editor_lessons editor)
