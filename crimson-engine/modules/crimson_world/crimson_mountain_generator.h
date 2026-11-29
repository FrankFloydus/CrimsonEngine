#pragma once

#include "core/object/ref_counted.h"
#include "scene/resources/mesh.h"

class CrimsonMountainGenerator : public RefCounted {
	GDCLASS(CrimsonMountainGenerator, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary get_presets();
	static Ref<ArrayMesh> generate(const Dictionary &p_options = Dictionary());
};
