#pragma once

#include "core/error/error_list.h"
#include "core/variant/typed_array.h"

class Node3D;

class CrimsonPlantVariationLibrary {
public:
	static Array catalogue();
	static Node3D *generate(const Dictionary &p_options, Dictionary &r_stats, String &r_error);
	static Error save(Node3D *p_generated, const String &p_path);
};
