/**************************************************************************/
/*  crimson_weather_effects.h                                             */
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

#include "core/math/random_pcg.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/object/object_id.h"

class Camera3D;
class GPUParticlesCollisionHeightField3D;
class MultiMeshInstance3D;
class AudioStreamPlayer;
class Node;
class Node3D;

class CrimsonWeatherEffects {
	ObjectID root_id;
	MultiMeshInstance3D *rain_mesh = nullptr;
	MultiMeshInstance3D *snow_mesh = nullptr;
	MultiMeshInstance3D *rain_distance_mesh = nullptr;
	MultiMeshInstance3D *snow_distance_mesh = nullptr;
	AudioStreamPlayer *thunder_audio = nullptr;
	AudioStreamPlayer *rain_audio = nullptr;
	GPUParticlesCollisionHeightField3D *shelter_field = nullptr;
	uint64_t shelter_next_update = 0;
	RandomPCG random{ 0xfa563c10 };
	double next_flash = -1.0;
	double flash_age = 2.0;
	double thunder_delay = -1.0;
	real_t flash_strength = 0.0;
	real_t lightning_energy = 0.0;
	Vector2 horizontal_drift;
	Vector3 last_center;
	real_t rain_fall = 0.0;
	real_t snow_fall = 0.0;

	void _update_lightning(real_t p_thunder, double p_delta);
	void _update_audio(Node3D *p_root, real_t p_rain, bool p_has_audio_output);
	void _update_shelter(Node3D *p_root, const Vector3 &p_center, const Vector2 &p_wind, real_t p_fall_speed);

public:
	void update(Node *p_owner, Camera3D *p_camera, real_t p_rain, real_t p_snow, real_t p_thunder, const Vector2 &p_wind, real_t p_rain_fall_speed, real_t p_snow_fall_speed, real_t p_shelter_fall_speed, double p_delta, bool p_play_audio, real_t p_luminance);
	real_t get_lightning_energy() const { return lightning_energy; }
	void reset(bool p_exiting_tree = false);
};
