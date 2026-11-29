#pragma once

#include "core/math/color.h"
#include "core/math/transform_3d.h"
#include "core/math/vector3.h"
#include "scene/resources/material.h"
#include "scene/resources/texture.h"

class Node3D;

inline bool crimson_waterfall_uses_surface_impact(real_t p_drop) {
	return p_drop >= 4.8;
}

struct CrimsonWaterfallTransition {
	Ref<ShaderMaterial> river_material;
	real_t course_distance = 0.0;
	real_t visibility_distance = 0.0;
	bool inlet = false;
	bool outlet = false;
	// Phase is distance divided by the local speed multiplier, integrated along the course.
	Vector3 crest_flow;
	Vector3 outlet_flow;
	real_t outlet_impact_strength = 0.0;
	const Node3D *effect_layout = nullptr;
	Transform3D effect_layout_to_river;
};

// All positions and directions are relative to the caller's parent space.
// Add the returned node as a child without changing its position.
Node3D *create_crimson_waterfall_visual(const Vector3 &p_top, const Vector3 &p_bottom,
		const Vector3 &p_downstream, real_t p_width, real_t p_flow_speed, const Color &p_tint,
		uint32_t p_seed = 0, real_t p_landing_width = 0.0, const Vector3 &p_upstream = Vector3(),
		const Ref<Texture2D> &p_foam_texture = Ref<Texture2D>(), const CrimsonWaterfallTransition &p_transition = CrimsonWaterfallTransition(),
		const Ref<Texture2D> &p_mist_atlas = Ref<Texture2D>());
