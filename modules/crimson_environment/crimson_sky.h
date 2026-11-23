/**************************************************************************/
/*  crimson_sky.h                                                         */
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

#include "crimson_cloud_textures.h"

#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/math/vector4.h"
#include "scene/resources/material.h"
#include "scene/resources/texture.h"

struct CrimsonSkyState {
	static constexpr int MAX_CLOUD_LAYERS = 32;

	struct CloudLayer {
		CrimsonCloudTextureSource from_texture;
		CrimsonCloudTextureSource to_texture;
		Color tint = Color(1.0f, 1.0f, 1.0f);
		Vector2 offset;
		Vector4 from_projection;
		Vector4 to_projection;
		Vector2 from_band;
		Vector2 to_band;
		float from_coverage = 0.0f;
		float to_coverage = 0.0f;
		float opacity = 0.0f;
	};

	Color sky_top = Color(0.26f, 0.52f, 0.85f);
	Color sky_lower = Color(0.44f, 0.63f, 0.86f);
	Color sky_horizon = Color(0.60f, 0.74f, 0.87f);
	Color sun_color = Color(1.0f, 0.95f, 0.86f);
	Color sun_disc_color = Color(1.0f, 0.95f, 0.86f);
	Color sun_glare_color = Color(0.0f, 0.0f, 0.0f);
	Color stars_color = Color(1.0f, 1.0f, 1.0f);
	Color moon_color = Color(0.87f, 0.90f, 1.0f);
	Color second_moon_color = Color(0.96f, 0.84f, 0.75f);
	Vector3 sun_direction = Vector3(0.0f, 1.0f, 0.0f);
	Vector3 sun_disc_direction = Vector3(0.0f, 1.0f, 0.0f);
	Vector3 moon_direction = Vector3(0.0f, -1.0f, 0.0f);
	Vector3 second_moon_direction = Vector3(0.0f, -1.0f, 0.0f);
	float sun_energy = 1.0f;
	float sun_disc_visibility = 1.0f;
	float sun_disc_radius = 0.00469f;
	float sun_glare_strength = 0.0f;
	float layered_atmosphere = 0.0f;
	bool use_celestial_timing = false;
	float moon_phase = 0.5f;
	float second_moon_phase = 0.5f;
	float moon_visibility = 0.0f;
	float second_moon_visibility = 0.0f;
	float moon_angular_radius = 0.012f;
	float second_moon_angular_radius = 0.008f;
	Vector2 lunar_mask_opacity;
	float stars_visibility = 0.0f;
	float star_rotation = 0.0f;
	float cloud_transition = 0.0f;
	int cloud_layer_count = 0;
	CloudLayer cloud_layers[MAX_CLOUD_LAYERS];
};

Ref<ShaderMaterial> create_crimson_sky_material();
void update_crimson_sky_material(const Ref<ShaderMaterial> &p_material, const CrimsonSkyState &p_state, CrimsonCloudTextures &r_cloud_textures);
