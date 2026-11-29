#pragma once

#include "core/math/transform_3d.h"
#include "core/math/vector2.h"

class Node3D;

// Frame axes are across the current, up from the pool, and downstream.
// Size gives the full width and travel length of this placement in metres.
void add_crimson_waterfall_impact_vapor(Node3D *p_parent, const Transform3D &p_frame,
		const Vector2 &p_size, bool p_is_skirt, uint32_t p_seed);
