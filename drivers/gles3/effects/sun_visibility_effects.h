/**************************************************************************/
/*  sun_visibility_effects.h                                              */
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

#pragma once

#ifdef GLES3_ENABLED

#include "platform_gl.h"

#ifdef GL_API_ENABLED

#include "drivers/gles3/shaders/effects/sun_visibility.glsl.gen.h"

namespace GLES3 {

class SunVisibilityEffects {
	struct QueryPair {
		GLuint ids[2] = {};
		RID target;
		uint64_t generation = 0;
	};

	SunVisibilityShaderGLES3 shader;
	RID shader_version;
	GLuint quad_array = 0;
	QueryPair queries[3];

public:
	struct Result {
		RID target;
		uint64_t generation = 0;
		uint32_t visible = 0;
		uint32_t total = 0;
	};

	bool initialize();
	bool read_result(Result &r_result);
	void sample(RID p_target, uint64_t p_generation, const Vector4 &p_center, const Vector4 &p_right, const Vector4 &p_up);
	~SunVisibilityEffects();
};

} // namespace GLES3

#endif // GL_API_ENABLED
#endif // GLES3_ENABLED
