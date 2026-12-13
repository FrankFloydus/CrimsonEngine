#pragma once

#include "crimson_terrain_auto_material.h"

class Terrain;
class Node;

const Node *crimson_terrain_region_map(const Terrain &p_terrain);
Ref<ShaderMaterial> crimson_persistent_ground(const Ref<ShaderMaterial> &p_ground);
