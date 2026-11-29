#pragma once

#include "cave_data.h"

namespace cave {

Surface extract_surface(const DensityField &field, const std::atomic_bool *cancel = nullptr, bool record_edges = false);
Surface extract_changed_patch(const Surface &installed, const DensityField &comparison, const std::atomic_bool *cancel = nullptr);

} // namespace cave
