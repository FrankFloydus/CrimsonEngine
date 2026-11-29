#pragma once

#include "core/math/transform_3d.h"

class Node3D;

// The local axes are transverse, out of the water face, and downstream.
void add_crimson_waterfall_local_splash(Node3D *p_parent, const Transform3D &p_surface_frame,
		bool p_long_emitter, uint32_t p_seed);
