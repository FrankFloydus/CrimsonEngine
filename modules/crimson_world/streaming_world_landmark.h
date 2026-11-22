/**************************************************************************/
/*  streaming_world_landmark.h                                          */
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

#include "scene/3d/node_3d.h"

class GeometryInstance3D;
class Mesh;
class MultiMesh;

class StreamingWorldDistantScene : public Node3D {
	GDCLASS(StreamingWorldDistantScene, Node3D);

	String detailed_scene_path;
	GeometryInstance3D *distant_instance = nullptr;
	ObjectID detailed_instance_id;
	Vector3 authored_position;
	Vector3 origin_offset;
	bool has_runtime_position = false;
	bool near_cell_attached = false;

	void _refresh_distant_mesh();
	void _refresh_detailed_scene();
	void _unload_detailed_scene();

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _distant_resource_changed();
	virtual bool _has_distant_resource() const = 0;
	virtual GeometryInstance3D *_prepare_distant_instance(GeometryInstance3D *p_instance) const = 0;

public:
	void set_detailed_scene_path(const String &p_path);
	String get_detailed_scene_path() const { return detailed_scene_path; }

	Vector3 get_authored_position() const;
	void apply_streaming_state(const Vector3 &p_origin_offset, bool p_near_cell_attached);
	bool is_using_distant_mesh() const;
	bool is_detail_loaded() const;
	PackedStringArray get_configuration_warnings() const override;
};

class StreamingWorldLandmark : public StreamingWorldDistantScene {
	GDCLASS(StreamingWorldLandmark, StreamingWorldDistantScene);

	Ref<Mesh> distant_mesh;

protected:
	static void _bind_methods();
	bool _has_distant_resource() const override;
	GeometryInstance3D *_prepare_distant_instance(GeometryInstance3D *p_instance) const override;

public:
	void set_distant_mesh(const Ref<Mesh> &p_mesh);
	Ref<Mesh> get_distant_mesh() const;
};

class StreamingWorldVegetation : public StreamingWorldDistantScene {
	GDCLASS(StreamingWorldVegetation, StreamingWorldDistantScene);

	Ref<MultiMesh> distant_multimesh;

protected:
	static void _bind_methods();
	bool _has_distant_resource() const override;
	GeometryInstance3D *_prepare_distant_instance(GeometryInstance3D *p_instance) const override;

public:
	void set_distant_multimesh(const Ref<MultiMesh> &p_multimesh);
	Ref<MultiMesh> get_distant_multimesh() const;
};
