/**************************************************************************/
/*  crimson_terrain_ground_material.h                                    */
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
#pragma once

#include "core/variant/typed_array.h"
#include "scene/resources/material.h"

class Image;
class Mesh;
class Shader;
class ShaderInclude;
class Texture2D;
class Texture2DArray;

inline constexpr const char *CRIMSON_GROUND_MATERIAL_FILE = "ground_material.res";
inline constexpr int CRIMSON_TERRAIN_SLOPE_MASK_SEGMENTS = 128;

struct CrimsonGroundAutoPattern {
	Ref<Material> ground_cover;
	real_t cover_amount = 0.45;
	real_t pattern_scale = 85.0;
	real_t transition_breakup = 0.55;
	real_t macro_variation = 0.28;
	Vector2 far_blend = Vector2(42, 180);
	real_t height_blend = 0.55;
};

Ref<ShaderMaterial> create_crimson_terrain_ground_material();
void release_crimson_terrain_ground_shaders();
String create_crimson_terrain_diffuse_gloss_code(const Ref<ShaderInclude> &p_lighting);
void set_crimson_terrain_ground_paint_palette(const Ref<ShaderMaterial> &p_material, const TypedArray<Texture2D> &p_textures);

void configure_crimson_terrain_ground_material(const Ref<ShaderMaterial> &p_material,
		const TypedArray<Material> &p_materials, bool p_auto_enabled, const Ref<Material> &p_rock, const Ref<Material> &p_mud,
		Vector2 p_slope_degrees, bool p_rock_elevation_enabled, Vector2 p_rock_elevation, real_t p_shore_height, real_t p_water_level, bool p_water_enabled,
		const CrimsonGroundAutoPattern &p_pattern, bool p_include_specular, const String &p_diffuse_gloss_code);
void set_crimson_terrain_fine_paint_parameters(const Ref<ShaderMaterial> &p_material, const Ref<Texture2D> &p_mask, const Vector4 &p_uv);
void set_crimson_terrain_named_paint(const Ref<ShaderMaterial> &p_material, const TypedArray<Material> &p_layers, const Ref<Texture2DArray> &p_masks, const Vector4 &p_uv);
void clear_crimson_terrain_named_paint(const Ref<ShaderMaterial> &p_material);
void set_crimson_terrain_slope_mask(const Ref<ShaderMaterial> &p_material, const Ref<Image> &p_mask, Vector2i p_cell, int p_cell_size);
Ref<Image> create_crimson_terrain_slope_mask_from_mesh(const Ref<Mesh> &p_mesh, int p_cell_size);
bool is_crimson_terrain_material_supported(const Ref<Material> &p_material);
bool crimson_terrain_ground_has_snow(const Ref<ShaderMaterial> &p_material);
Ref<Texture2D> get_crimson_terrain_material_preview_texture(const Ref<Material> &p_material);
#ifdef TOOLS_ENABLED
Ref<Shader> create_crimson_terrain_visualization_shader(bool p_wireframe);
#endif
