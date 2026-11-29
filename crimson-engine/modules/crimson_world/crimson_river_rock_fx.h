#pragma once

#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/typedefs.h"

class Node3D;

// The frame is relative to p_parent, with +X across the river, +Y normal to
// the receiving surface and +Z downstream. Its origin is at the waterline.
// The clearances are distances to the river banks and to the ends of the reach.
void add_crimson_river_rock_fx(Node3D *p_parent, const Transform3D &p_water_frame,
		const Vector2 &p_rock_radii, const Vector2 &p_bank_clearance, const Vector2 &p_reach_clearance, real_t p_flow_speed, uint32_t p_seed);
