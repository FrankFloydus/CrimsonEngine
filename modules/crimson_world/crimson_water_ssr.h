/**************************************************************************/
/*  crimson_water_ssr.h                                                   */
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

#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/object/object_id.h"
#include "scene/resources/compositor.h"
#include "scene/resources/texture.h"

class Camera3D;

class CrimsonWaterSSR {
	ObjectID camera_id;
	ObjectID world_id;
	RID viewport_rid;
	RID render_target;
	Ref<Compositor> authored_camera_compositor;
	Ref<Compositor> source_compositor;
	Ref<Compositor> active_compositor;
	TypedArray<CompositorEffect> source_effects;
	Ref<CompositorEffect> capture_effect;
	Ref<RefCounted> render_state;
	Ref<Texture2D> raw_texture;
	Ref<Texture2D> filtered_texture;
	Ref<Texture2D> camera_texture;
	uint64_t texture_frame = 0;

public:
	// The transform maps the water rectangle's local corner (0, 0, 0) onto the world.
	// The caller selects the current game or editor viewport camera and stops while submerged.
	void update(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent);
	void stop();

	Ref<Texture2D> get_raw_texture() const;
	Ref<Texture2D> get_filtered_texture() const;
	Ref<Texture2D> get_camera_texture() const;
	bool is_ready() const;

	~CrimsonWaterSSR();
};
