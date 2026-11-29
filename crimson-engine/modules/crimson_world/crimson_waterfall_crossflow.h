#pragma once

#include "core/math/transform_3d.h"
#include "core/typedefs.h"
#include "scene/resources/texture.h"

class Node3D;

// The frame is relative to p_parent. Its origin is the strike waterline,
// with +X across the flow, +Y along the surface normal and +Z downstream.
// Width and run are the available wet footprint measured from the strike.
void add_crimson_waterfall_crossflow(Node3D *p_parent, const Transform3D &p_water_frame,
		real_t p_width, real_t p_run, real_t p_flow_speed, const Ref<Texture2D> &p_foam_texture,
		uint32_t p_seed, bool p_split_around_rock = false);
