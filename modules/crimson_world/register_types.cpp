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

#include "audio/audio_emitters.h"
#include "audio/audio_manager.h"
#include "audio/audio_records.h"
#include "crimson_foliage_attachment.h"
#include "crimson_foliage_type.h"
#include "crimson_landscape_brush_settings.h"
#include "crimson_landscape_spline.h"
#include "crimson_mountain_generator.h"
#include "crimson_mountain_material_3d.h"
#include "crimson_plant_variation_generator.h"
#include "crimson_plant_variation_library.h"
#include "crimson_river.h"
#include "crimson_snow_drift.h"
#include "crimson_terrain.h"
#include "crimson_terrain_auto_material.h"
#include "crimson_terrain_ground_material.h"
#include "crimson_terrain_script_brush.h"
#include "crimson_water_profile.h"
#include "crimson_water_surface_material.h"
#include "player_character.h"
#include "directional_material.h"
#include "dread_material_3d.h"
#include "streaming_world.h"
#include "streaming_world_landmark.h"

#ifdef TOOLS_ENABLED
#include "crimson_landscape_spline_editor.h"
#include "crimson_mountain_generator_editor.h"
#include "crimson_plant_variations_editor.h"
#include "crimson_region_conditions.h"
#include "crimson_terrain_editor.h"
#include "crimson_terrain_navigation.h"
#include "post_processing_preview.h"
#include "streaming_world_editor.h"
#endif

#include "core/extension/gdextension_function_loader.h"
#include "core/extension/gdextension_manager.h"
#include "core/object/class_db.h"

extern "C" GDExtensionBool crimson_world_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization);

void initialize_crimson_world_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SERVERS) {
		// Register the compiled-in world classes before scenes and editor plugins are initialized.
		Ref<GDExtensionFunctionLoader> loader;
		loader.instantiate();
		loader->set_initialization_function(crimson_world_library_init);
		const auto status = GDExtensionManager::get_singleton()->load_extension_with_loader("libgodot://crimson_world", loader);
		ERR_FAIL_COND_MSG(status != GDExtensionManager::LOAD_STATUS_OK, "Unable to initialize the built-in Cave and Dynamic Sky classes.");
	}
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		CrimsonLandscapeBrushSettings::register_project_settings();
		GDREGISTER_CLASS(WorldSoundDescriptor);
		GDREGISTER_CLASS(WorldReverbProfile);
		GDREGISTER_CLASS(WorldAcousticSpaceProfile);
		GDREGISTER_CLASS(WorldMusicType);
		GDREGISTER_CLASS(WorldWeatherSoundLayer);
		GDREGISTER_CLASS(WorldAudioManager);
		GDREGISTER_CLASS(WorldSoundMarker);
		GDREGISTER_CLASS(WorldAcousticZone);
		GDREGISTER_CLASS(WaterProfile);
		GDREGISTER_CLASS(FoliageType);
		GDREGISTER_CLASS(SnowProjection);
		GDREGISTER_CLASS(DirectionalMaterial);
		GDREGISTER_CLASS(DreadMaterial3D);
		GDREGISTER_CLASS(MountainGenerator);
		GDREGISTER_CLASS(RockFormation);
		GDREGISTER_CLASS(CliffScree);
		GDREGISTER_CLASS(SnowDrift);
		GDREGISTER_CLASS(PlantFormation);
		GDREGISTER_CLASS(MountainMaterial3D);
		GDREGISTER_INTERNAL_CLASS(FoliageAttachment);
		GDREGISTER_CLASS(TerrainAutoMaterial);
		GDREGISTER_CLASS(Terrain);
		GDREGISTER_CLASS(LandscapeSplineMesh);
		GDREGISTER_CLASS(LandscapeSplineSocket);
		GDREGISTER_CLASS(LandscapeSplinePoint);
		GDREGISTER_CLASS(LandscapeSplineSegment);
		GDREGISTER_CLASS(LandscapeSpline);
		GDREGISTER_CLASS(TerrainScriptBrush);
		GDREGISTER_CLASS(River);
		GDREGISTER_CLASS(RiverPoint);
		GDREGISTER_CLASS(StreamingWorldCell);
		GDREGISTER_ABSTRACT_CLASS(StreamingWorldDistantScene);
		GDREGISTER_CLASS(StreamingWorldLandmark);
		GDREGISTER_CLASS(StreamingWorldVegetation);
#ifdef TOOLS_ENABLED
		GDREGISTER_ABSTRACT_CLASS(CrimsonRegionConditionPlan);
#endif
		GDREGISTER_CLASS(StreamingWorld);
		GDREGISTER_CLASS(PlayerCharacter);

		ClassDB::add_compatibility_class("CrimsonWaterProfile", "WaterProfile");
		ClassDB::add_compatibility_class("CrimsonFoliageType", "FoliageType");
		ClassDB::add_compatibility_class("CrimsonMountainGenerator", "MountainGenerator");
		ClassDB::add_compatibility_class("CrimsonRockFormation", "RockFormation");
		ClassDB::add_compatibility_class("CrimsonCliffScree", "CliffScree");
		ClassDB::add_compatibility_class("CrimsonSnowDrift", "SnowDrift");
		ClassDB::add_compatibility_class("CrimsonPlantFormation", "PlantFormation");
		ClassDB::add_compatibility_class("CrimsonMountainMaterial3D", "MountainMaterial3D");
		ClassDB::add_compatibility_class("CrimsonFoliageAttachment", "FoliageAttachment");
		ClassDB::add_compatibility_class("CrimsonTerrainAutoMaterial", "TerrainAutoMaterial");
		ClassDB::add_compatibility_class("CrimsonTerrain", "Terrain");
		ClassDB::add_compatibility_class("CrimsonLandscapeSplineMesh", "LandscapeSplineMesh");
		ClassDB::add_compatibility_class("CrimsonLandscapeSplineSocket", "LandscapeSplineSocket");
		ClassDB::add_compatibility_class("CrimsonLandscapeSplinePoint", "LandscapeSplinePoint");
		ClassDB::add_compatibility_class("CrimsonLandscapeSplineSegment", "LandscapeSplineSegment");
		ClassDB::add_compatibility_class("CrimsonLandscapeSpline", "LandscapeSpline");
		ClassDB::add_compatibility_class("CrimsonTerrainScriptBrush", "TerrainScriptBrush");
		ClassDB::add_compatibility_class("CrimsonRiver", "River");
		ClassDB::add_compatibility_class("CrimsonRiverPoint", "RiverPoint");
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
#ifndef NAVIGATION_3D_DISABLED
		initialize_crimson_terrain_navigation();
#endif
		EditorPlugins::add_by_type<CrimsonTerrainEditorPlugin>();
		EditorPlugins::add_by_type<CrimsonLandscapeSplineEditorPlugin>();
		register_crimson_terrain_auto_material_inspector();
		EditorPlugins::add_by_type<CrimsonPlantVariationsEditorPlugin>();
		EditorPlugins::add_by_type<CrimsonMountainGeneratorEditorPlugin>();
		EditorPlugins::add_by_type<StreamingWorldEditorPlugin>();
		EditorPlugins::add_by_type<PostProcessingPreviewEditorPlugin>();
	}
#endif
}

void uninitialize_crimson_world_module(ModuleInitializationLevel p_level) {
#if defined(TOOLS_ENABLED) && !defined(NAVIGATION_3D_DISABLED)
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		uninitialize_crimson_terrain_navigation();
	}
#endif
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		MountainMaterial3D::cleanup_shader();
		CrimsonPlantVariationLibrary::clear_cache();
		CrimsonPlantVariationGenerator::clear_cave_bark_cache();
		release_crimson_terrain_ground_shaders();
		release_crimson_water_surface_material_resources();
	}
}
