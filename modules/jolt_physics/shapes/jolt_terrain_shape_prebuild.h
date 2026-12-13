#pragma once

#include "core/io/resource.h"

class ConcavePolygonShape3D;
struct JoltTerrainShapePrebuild;

bool jolt_can_prebuild_terrain_shape();
JoltTerrainShapePrebuild *jolt_begin_terrain_shape_prebuild(const Ref<ConcavePolygonShape3D> &p_shape, bool p_startup = false);
bool jolt_finish_terrain_shape_prebuild(JoltTerrainShapePrebuild *&r_prebuild, bool p_discard = false, bool *r_cached = nullptr, bool p_wait = false);
