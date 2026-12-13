/**************************************************************************/
/*  crimson_valley_props.h                                                */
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

#include "core/math/vector3.h"
#include "core/string/ustring.h"

#include <cstdint>

class Node3D;

class CrimsonValleyProps {
	enum class Interaction {
		NONE,
		DOOR,
		ITEM,
	};

	struct State {
		bool door_open = false;
		bool item_collected = false;
	};

	Node3D *parent = nullptr;
	Node3D *root = nullptr;
	Node3D *door_base = nullptr;
	Node3D *door_hinge = nullptr;
	Node3D *item_base = nullptr;
	Node3D *item = nullptr;
	State regions[2];
	int region_index = 0;

	void _build_props(const Vector3 &p_position);
	void _unload_props();
	void _apply_state();
	Interaction _find_interaction(const Vector3 &p_player_position) const;

public:
	static constexpr int64_t CELL_X = 1;
	static constexpr int64_t CELL_Z = 0;

	void setup(Node3D *p_parent);
	void update(bool p_far, bool p_cell_live, int64_t p_origin_x, int64_t p_origin_z);
	String get_hint(const Vector3 &p_player_position) const;
	bool interact(const Vector3 &p_player_position);
	bool is_door_open() const;
	bool is_item_collected() const;
};
