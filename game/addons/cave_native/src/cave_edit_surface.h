#pragma once

#include "cave_data.h"

namespace cave {

// Data from the installed editor preview. The guide worker can outlive that preview.
struct EditSurfaceSnapshot {
	BuildInput input;
	Surface surface;
	Vector3 origin;
	Vector3i dimensions;
};

} // namespace cave
