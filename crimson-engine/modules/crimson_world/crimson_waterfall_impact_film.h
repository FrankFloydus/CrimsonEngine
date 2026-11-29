#pragma once

#include "core/math/transform_3d.h"
#include "core/typedefs.h"

class Node3D;

// The frame origin is the strike. Its axes are cross-stream, up, and downstream.
void add_crimson_waterfall_impact_film(Node3D *p_parent, const Transform3D &p_frame,
		real_t p_width, real_t p_drop, uint32_t p_seed);
