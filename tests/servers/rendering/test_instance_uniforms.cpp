/**************************************************************************/
/*  test_instance_uniforms.cpp                                             */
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

#include "tests/test_macros.h"

TEST_FORCE_LINK(test_instance_uniforms)

#ifndef _3D_DISABLED

#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "servers/rendering/rendering_server.h"

TEST_CASE("[SceneTree][InstanceUniforms] Clearing an instance shader override follows the current material default") {
	RenderingServer *rendering_server = RenderingServer::get_singleton();
	const StringName parameter = SNAME("strength");
	MeshInstance3D *instance = memnew(MeshInstance3D);
	Ref<BoxMesh> mesh;
	mesh.instantiate();
	instance->set_mesh(mesh);

	Ref<Shader> first_shader;
	first_shader.instantiate();
	first_shader->set_code("shader_type spatial; instance uniform float strength = 0.25; void fragment() { ALBEDO = vec3(strength); }");
	Ref<ShaderMaterial> first_material;
	first_material.instantiate();
	first_material->set_shader(first_shader);
	instance->set_material_override(first_material);
	List<PropertyInfo> parameters;
	rendering_server->instance_geometry_get_shader_parameter_list(instance->get_instance(), &parameters);
	CHECK(instance->get_instance_shader_parameter(parameter) == Variant(0.25));

	instance->set_instance_shader_parameter(parameter, 1.0);
	CHECK(instance->get_instance_shader_parameter(parameter) == Variant(1.0));
	rendering_server->instance_geometry_set_shader_parameter(instance->get_instance(), parameter, Variant());
	CHECK(instance->get_instance_shader_parameter(parameter) == Variant(0.25));

	instance->set_instance_shader_parameter(parameter, 1.0);
	instance->set_instance_shader_parameter(parameter, Variant());
	CHECK(instance->get_instance_shader_parameter(parameter) == Variant(0.25));

	Ref<Shader> second_shader;
	second_shader.instantiate();
	second_shader->set_code("shader_type spatial; instance uniform float strength = 0.75; void fragment() { ALBEDO = vec3(strength); }");
	Ref<ShaderMaterial> second_material;
	second_material.instantiate();
	second_material->set_shader(second_shader);
	instance->set_material_override(second_material);
	parameters.clear();
	rendering_server->instance_geometry_get_shader_parameter_list(instance->get_instance(), &parameters);
	CHECK(instance->get_instance_shader_parameter(parameter) == Variant(0.75));

	memdelete(instance);
}

#endif // _3D_DISABLED
