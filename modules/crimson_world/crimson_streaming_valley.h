/**************************************************************************/
/*  crimson_streaming_valley.h                                           */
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

#include "crimson_valley_hud.h"
#include "crimson_valley_props.h"
#include "crimson_valley_streamer.h"

#include "scene/3d/node_3d.h"

class Camera3D;
class CharacterBody3D;

class CrimsonStreamingValley : public Node3D {
	GDCLASS(CrimsonStreamingValley, Node3D);

	CrimsonValleyStreamer streamer;
	CrimsonValleyHud hud;
	CrimsonValleyProps props;

	CharacterBody3D *player = nullptr;
	Camera3D *camera = nullptr;
	Node3D *ruin = nullptr;

	int64_t origin_x = 0;
	int64_t origin_z = 0;
	int64_t origin_shifts = 0;
	int64_t lod_switches = 0;
	int64_t ground_misses = 0;
	int64_t streaming_wait_ticks = 0;

	bool running = false;
	bool graphical = false;
	bool far_region = false;
	bool spawn_ready = false;
	bool had_ground_contact = false;
	bool ruin_detail = false;
	bool test_walk = false;
	bool jumping = false;
	bool interact_requested = false;
	int pending_region = -1;

	real_t pitch = 0.0;
	double hud_refresh = 0.0;

	void _setup_world();
	void _start_region(bool p_far);
	void _physics_step(double p_delta);
	void _shift_origin();
	void _update_ruin();
	void _place_ruin();
	void _refresh_hud();

	int64_t _cell_x(real_t p_scene_x) const;
	int64_t _cell_z(real_t p_scene_z) const;

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void unhandled_input(const Ref<InputEvent> &p_event) override;

public:
	void teleport_to_test_area(bool p_far);
	void set_test_walk(bool p_enabled);
	Dictionary get_diagnostics() const;
};
