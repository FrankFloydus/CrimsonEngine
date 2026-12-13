#pragma once

#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/typedefs.h"
#include "scene/resources/texture.h"

class Node3D;

enum class CrimsonWaterfallFoamKind {
	SKIRT_JETS,
	CREST_STRIP,
	UPSTREAM_PATCH,
	POOL_RAPIDS,
};

// +X is cross-stream, +Y is the surface normal and +Z is downstream.
// p_size is the wet width and length in meters. Only the skirt jets begin
// at the frame origin; the shallow foam patches are centered around it.
void add_crimson_waterfall_placed_foam(Node3D *p_parent, CrimsonWaterfallFoamKind p_kind,
		const Transform3D &p_water_frame, const Vector2 &p_size, real_t p_flow_speed,
		const Ref<Texture2D> &p_foam_texture, uint32_t p_seed);
