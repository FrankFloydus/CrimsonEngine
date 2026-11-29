#pragma once

#ifdef TOOLS_ENABLED

#include "editor/scene/3d/node_3d_editor_gizmos.h"

class CrimsonRiverGizmoPlugin : public EditorNode3DGizmoPlugin {
	GDCLASS(CrimsonRiverGizmoPlugin, EditorNode3DGizmoPlugin);

public:
	bool has_gizmo(Node3D *p_node) override;
	String get_gizmo_name() const override;
	bool can_be_hidden() const override;
	void redraw(EditorNode3DGizmo *p_gizmo) override;
};

#endif // TOOLS_ENABLED
