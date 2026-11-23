/**************************************************************************/
/*  crimson_cloud_textures.h                                              */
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

#include "core/variant/variant.h"
#include "scene/resources/image_texture.h"

struct CrimsonSkyState;

struct CrimsonCloudTextureSource {
	Ref<Texture2D> texture;
	ObjectID texture_owner;
	uint64_t revision = 0;
	int pattern = 0;
	bool rgba = false;
	bool enabled = false;
};

class CrimsonCloudTextures {
public:
	static constexpr int MAX_LAYERS = 32;

private:
	static constexpr int ENDPOINT_COUNT = MAX_LAYERS * 2;
	static constexpr int BUILTIN_PATTERN_COUNT = 6;

	struct CachedSource {
		CrimsonCloudTextureSource source;
		Ref<Image> image;
		int slice = -1;
	};

	bool initialized = false;
	Ref<Texture2DArray> atlas;
	PackedVector4Array slices;
	CrimsonCloudTextureSource previous_endpoints[ENDPOINT_COUNT];
	Vector<CachedSource> cached_sources;
	Ref<Image> builtin_images[BUILTIN_PATTERN_COUNT];

	static int _find_source(const Vector<CachedSource> &p_cache, const CrimsonCloudTextureSource &p_source);
	Ref<Image> _get_image(const CrimsonCloudTextureSource &p_source);

public:
	Ref<Texture2DArray> update(const CrimsonSkyState &p_state, PackedVector4Array &r_slices);
	void clear();
};
