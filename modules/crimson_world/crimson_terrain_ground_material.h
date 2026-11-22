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

class Texture2D;

inline constexpr const char *CRIMSON_GROUND_MATERIAL_FILE = "ground_material.res";

Ref<ShaderMaterial> create_crimson_terrain_ground_material();
void update_crimson_terrain_ground_material(const Ref<ShaderMaterial> &p_material);
void set_crimson_terrain_ground_paint_palette(const Ref<ShaderMaterial> &p_material, const TypedArray<Texture2D> &p_textures);

void set_crimson_terrain_ground_materials(const Ref<ShaderMaterial> &p_material, const TypedArray<Material> &p_materials);
void set_crimson_terrain_ground_auto(const Ref<ShaderMaterial> &p_material, bool p_enabled, const Ref<Material> &p_rock, const Ref<Material> &p_mud, Vector2 p_slope_degrees, real_t p_shore_height, real_t p_water_level, bool p_water_enabled);
bool is_crimson_terrain_material_supported(const Ref<Material> &p_material);
Ref<Texture2D> get_crimson_terrain_material_preview_texture(const Ref<Material> &p_material);
