#pragma once

#include "core/math/vector3.h"

class Node3D;

// Positions and distances are in the waterfall node's local space.
void add_crimson_waterfall_strike(Node3D *p_parent, const Vector3 &p_landing, const Vector3 &p_downstream,
		real_t p_width, real_t p_drop, real_t p_receiving_grade, uint32_t p_seed, bool p_has_placed_foam = false);
