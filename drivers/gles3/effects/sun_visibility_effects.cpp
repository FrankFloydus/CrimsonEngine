/**************************************************************************/
/*  sun_visibility_effects.cpp                                            */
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
/* "Software"), to deal in the Software without restriction, including   */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.         */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "sun_visibility_effects.h"

#if defined(GLES3_ENABLED) && defined(GL_API_ENABLED)

#include "drivers/gles3/rasterizer_util_gles3.h"

using namespace GLES3;

bool SunVisibilityEffects::initialize() {
	if (!RasterizerUtilGLES3::is_gles_over_gl()) {
		return false;
	}
	GLint counter_bits = 0;
	glGetQueryiv(GL_SAMPLES_PASSED, GL_QUERY_COUNTER_BITS, &counter_bits);
	if (counter_bits <= 0) {
		return false;
	}

	shader.initialize();
	shader_version = shader.version_create();
	const bool shader_ready = shader.version_bind_shader(shader_version, SunVisibilityShaderGLES3::MODE_DEFAULT);
	glUseProgram(0);
	if (!shader_ready) {
		return false;
	}

	glGenVertexArrays(1, &quad_array);
	if (quad_array == 0) {
		return false;
	}
	for (QueryPair &pair : queries) {
		glGenQueries(2, pair.ids);
		if (pair.ids[0] == 0 || pair.ids[1] == 0) {
			return false;
		}
	}
	return true;
}

bool SunVisibilityEffects::read_result(Result &r_result) {
	for (QueryPair &pair : queries) {
		if (pair.target.is_null()) {
			continue;
		}
		GLuint total_ready = GL_FALSE;
		GLuint visible_ready = GL_FALSE;
		glGetQueryObjectuiv(pair.ids[0], GL_QUERY_RESULT_AVAILABLE, &total_ready);
		glGetQueryObjectuiv(pair.ids[1], GL_QUERY_RESULT_AVAILABLE, &visible_ready);
		if (total_ready == GL_FALSE || visible_ready == GL_FALSE) {
			continue;
		}
		GLuint total = 0;
		GLuint visible = 0;
		glGetQueryObjectuiv(pair.ids[0], GL_QUERY_RESULT, &total);
		glGetQueryObjectuiv(pair.ids[1], GL_QUERY_RESULT, &visible);
		r_result = { pair.target, pair.generation, visible, total };
		pair.target = RID();
		return true;
	}
	return false;
}

void SunVisibilityEffects::sample(RID p_target, uint64_t p_generation, const Vector4 &p_center, const Vector4 &p_right, const Vector4 &p_up) {
	QueryPair *available = nullptr;
	for (QueryPair &pair : queries) {
		if (pair.target == p_target && pair.generation == p_generation) {
			return;
		}
		if (!available && pair.target.is_null()) {
			available = &pair;
		}
	}
	if (!available) {
		return;
	}

	GLint old_program = 0;
	glGetIntegerv(GL_CURRENT_PROGRAM, &old_program);
	if (!shader.version_bind_shader(shader_version, SunVisibilityShaderGLES3::MODE_DEFAULT)) {
		glUseProgram(old_program);
		return;
	}
	shader.version_set_uniform(SunVisibilityShaderGLES3::CLIP_CENTER, p_center, shader_version, SunVisibilityShaderGLES3::MODE_DEFAULT);
	shader.version_set_uniform(SunVisibilityShaderGLES3::CLIP_RIGHT, p_right, shader_version, SunVisibilityShaderGLES3::MODE_DEFAULT);
	shader.version_set_uniform(SunVisibilityShaderGLES3::CLIP_UP, p_up, shader_version, SunVisibilityShaderGLES3::MODE_DEFAULT);

	GLint old_vao = 0;
	GLint old_depth_func = 0;
	GLboolean old_color_mask[4];
	GLboolean old_depth_mask = GL_FALSE;
	const bool depth_enabled = glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
	const bool cull_enabled = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &old_vao);
	glGetIntegerv(GL_DEPTH_FUNC, &old_depth_func);
	glGetBooleanv(GL_COLOR_WRITEMASK, old_color_mask);
	glGetBooleanv(GL_DEPTH_WRITEMASK, &old_depth_mask);

	glBindVertexArray(quad_array);
	glDisable(GL_CULL_FACE);
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	glDepthMask(GL_FALSE);
	glEnable(GL_DEPTH_TEST);

	glDepthFunc(GL_ALWAYS);
	glBeginQuery(GL_SAMPLES_PASSED, available->ids[0]);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glEndQuery(GL_SAMPLES_PASSED);

	// The projected quad is at reverse-Z depth zero. Only clear depth can pass.
	glDepthFunc(GL_GEQUAL);
	glBeginQuery(GL_SAMPLES_PASSED, available->ids[1]);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glEndQuery(GL_SAMPLES_PASSED);

	// Restore the actual state so it still agrees with the scene renderer's state cache.
	glDepthFunc(old_depth_func);
	if (!depth_enabled) {
		glDisable(GL_DEPTH_TEST);
	}
	if (cull_enabled) {
		glEnable(GL_CULL_FACE);
	}
	glDepthMask(old_depth_mask);
	glColorMask(old_color_mask[0], old_color_mask[1], old_color_mask[2], old_color_mask[3]);
	glBindVertexArray(old_vao);
	glUseProgram(old_program);

	available->target = p_target;
	available->generation = p_generation;
}

SunVisibilityEffects::~SunVisibilityEffects() {
	for (const QueryPair &pair : queries) {
		glDeleteQueries(2, pair.ids);
	}
	if (quad_array != 0) {
		glDeleteVertexArrays(1, &quad_array);
	}
	if (shader_version.is_valid()) {
		shader.version_free(shader_version);
	}
}

#endif // GLES3_ENABLED && GL_API_ENABLED
