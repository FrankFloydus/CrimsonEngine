/**************************************************************************/
/*  register_types.cpp                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "register_types.h"

#include "crimson_foliage_attachment.h"
#include "crimson_foliage_type.h"
#include "crimson_landscape_brush_settings.h"
#include "crimson_landscape_spline.h"
#include "crimson_mountain_generator.h"
#include "crimson_mountain_material_3d.h"
#include "crimson_river.h"
#include "crimson_terrain.h"
#include "crimson_terrain_auto_material.h"
#include "crimson_terrain_ground_material.h"
#include "crimson_terrain_script_brush.h"
#include "crimson_water_profile.h"
#include "crimson_water_surface_material.h"
#include "player_character.h"
#include "streaming_world.h"
#include "streaming_world_landmark.h"

#ifdef TOOLS_ENABLED
#include "crimson_landscape_spline_editor.h"
#include "crimson_mountain_generator_editor.h"
#include "crimson_plant_variations_editor.h"
#include "crimson_terrain_editor.h"
#include "streaming_world_editor.h"
#endif

#include "core/object/class_db.h"

void initialize_crimson_world_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		CrimsonLandscapeBrushSettings::register_project_settings();
		GDREGISTER_CLASS(CrimsonWaterProfile);
		GDREGISTER_CLASS(CrimsonFoliageType);
		GDREGISTER_CLASS(CrimsonMountainGenerator);
		GDREGISTER_CLASS(CrimsonMountainMaterial3D);
		GDREGISTER_INTERNAL_CLASS(CrimsonFoliageAttachment);
		GDREGISTER_CLASS(CrimsonTerrainAutoMaterial);
		GDREGISTER_CLASS(CrimsonTerrain);
		GDREGISTER_CLASS(CrimsonLandscapeSplineMesh);
		GDREGISTER_CLASS(CrimsonLandscapeSplineSocket);
		GDREGISTER_CLASS(CrimsonLandscapeSplinePoint);
		GDREGISTER_CLASS(CrimsonLandscapeSplineSegment);
		GDREGISTER_CLASS(CrimsonLandscapeSpline);
		GDREGISTER_CLASS(CrimsonTerrainScriptBrush);
		GDREGISTER_CLASS(CrimsonRiver);
		GDREGISTER_CLASS(CrimsonRiverPoint);
		GDREGISTER_CLASS(StreamingWorldCell);
		GDREGISTER_ABSTRACT_CLASS(StreamingWorldDistantScene);
		GDREGISTER_CLASS(StreamingWorldLandmark);
		GDREGISTER_CLASS(StreamingWorldVegetation);
		GDREGISTER_CLASS(StreamingWorld);
		GDREGISTER_CLASS(PlayerCharacter);
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<CrimsonTerrainEditorPlugin>();
		EditorPlugins::add_by_type<CrimsonLandscapeSplineEditorPlugin>();
		register_crimson_terrain_auto_material_inspector();
		EditorPlugins::add_by_type<CrimsonPlantVariationsEditorPlugin>();
		EditorPlugins::add_by_type<CrimsonMountainGeneratorEditorPlugin>();
		EditorPlugins::add_by_type<StreamingWorldEditorPlugin>();
	}
#endif
}

void uninitialize_crimson_world_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		CrimsonMountainMaterial3D::cleanup_shader();
		release_crimson_terrain_ground_shaders();
		release_crimson_water_surface_material_resources();
	}
}
