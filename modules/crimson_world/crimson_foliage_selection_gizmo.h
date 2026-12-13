#pragma once

#ifdef TOOLS_ENABLED

#include "editor/scene/3d/node_3d_editor_gizmos.h"

class CrimsonFoliageSelectionGizmo : public EditorNode3DGizmoPlugin {
	GDCLASS(CrimsonFoliageSelectionGizmo, EditorNode3DGizmoPlugin);

public:
	bool has_gizmo(Node3D *p_node) override;
	String get_gizmo_name() const override;
	bool can_be_hidden() const override;
	Transform3D get_subgizmo_transform(const EditorNode3DGizmo *p_gizmo, int p_id) const override;
	void set_subgizmo_transform(const EditorNode3DGizmo *p_gizmo, int p_id, Transform3D p_transform) override;
	void commit_subgizmos(const EditorNode3DGizmo *p_gizmo, const Vector<int> &p_ids, const Vector<Transform3D> &p_restore, bool p_cancel) override;
};

#endif // TOOLS_ENABLED
