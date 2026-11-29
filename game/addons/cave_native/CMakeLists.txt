cmake_minimum_required(VERSION 3.20)
project(CaveNative LANGUAGES CXX)

set(GODOT_CPP_PATH "" CACHE PATH "Path to a godot-cpp checkout")
set(GODOT_CPP_LIBRARY "" CACHE FILEPATH "Optional prebuilt godot-cpp library")
if(NOT GODOT_CPP_PATH)
    message(FATAL_ERROR "Set GODOT_CPP_PATH to a Godot 4.7-compatible godot-cpp checkout")
endif()

add_library(cave_native SHARED
    src/register.cpp
    src/cave_density.cpp
    src/cave_edit_overlay.cpp
    src/cave_editor.cpp
    src/cave_editor_bake.cpp
    src/cave_editor_clearance.cpp
    src/cave_editor_fit.cpp
    src/cave_editor_markers.cpp
    src/cave_editor_modules.cpp
    src/cave_editor_point_profile.cpp
    src/cave_editor_section.cpp
    src/cave_editor_shape_handles.cpp
    src/cave_editor_shelf.cpp
    src/cave_editor_slice.cpp
    src/cave_editor_stock_bounds.cpp
    src/cave_editor_ui.cpp
    src/cave_editor_volume_guides.cpp
    src/cave_editor_volume_settings.cpp
    src/cave_editor_walk.cpp
    src/cave_fit.cpp
    src/cave_graph.cpp
    src/cave_node.cpp
    src/cave_pick.cpp
    src/cave_sculpt.cpp
    src/cave_sculpt_outline.cpp
    src/cave_section.cpp
    src/cave_shelf.cpp
    src/cave_slice.cpp
    src/cave_stairs.cpp
    src/cave_surface.cpp
    src/cave_waypoint_edit.cpp
    src/cave_walk.cpp
    src/cave_workshop.cpp
    src/cave_workshop_brush.cpp
    src/cave_workshop_editor.cpp
    src/cave_workshop_gizmos.cpp
)
target_compile_features(cave_native PRIVATE cxx_std_17)
if(GODOT_CPP_LIBRARY)
    target_include_directories(cave_native SYSTEM PRIVATE
        "${GODOT_CPP_PATH}/include" "${GODOT_CPP_PATH}/gen/include" "${GODOT_CPP_PATH}/gdextension")
    target_link_libraries(cave_native PRIVATE "${GODOT_CPP_LIBRARY}")
    target_compile_definitions(cave_native PRIVATE TYPED_METHOD_BIND)
    if(MSVC)
        set_property(TARGET cave_native PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
    endif()
else()
    add_subdirectory("${GODOT_CPP_PATH}" godot-cpp EXCLUDE_FROM_ALL)
    target_link_libraries(cave_native PRIVATE godot-cpp)
endif()
if(MSVC)
    target_compile_definitions(cave_native PRIVATE NOMINMAX)
    target_compile_options(cave_native PRIVATE /bigobj /utf-8 /EHsc)
endif()
set_target_properties(cave_native PROPERTIES PREFIX "")
add_custom_command(TARGET cave_native POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/bin"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:cave_native>"
        "${CMAKE_CURRENT_SOURCE_DIR}/bin/$<TARGET_FILE_NAME:cave_native>"
)
