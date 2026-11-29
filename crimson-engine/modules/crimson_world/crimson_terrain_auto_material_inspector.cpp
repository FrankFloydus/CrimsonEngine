#ifdef TOOLS_ENABLED

#include "crimson_terrain_auto_material.h"

#include "editor/inspector/editor_properties.h"
#include "editor/inspector/editor_properties_vector.h"
#include "editor/plugins/editor_plugin.h"

namespace {
class CrimsonTerrainAutoMaterialInspector : public EditorInspectorPlugin {
	GDCLASS(CrimsonTerrainAutoMaterialInspector, EditorInspectorPlugin);

public:
	bool can_handle(Object *p_object) override {
		return Object::cast_to<CrimsonTerrainAutoMaterial>(p_object) != nullptr;
	}

	bool parse_property(Object *p_object, Variant::Type p_type, const String &p_path, PropertyHint p_hint, const String &p_hint_text, BitField<PropertyUsageFlags> p_usage, bool p_wide) override {
		struct Field {
			const char *property;
			const char *label;
			const char *description;
		};
		static const Field fields[] = {
			{ "base_material", TTRC("Base Ground"), TTRC("Default surface where no placement rule or hand-painted layer takes over.") },
			{ "rock_material", TTRC("Cliff Rock"), TTRC("Surface used on steep slopes and at the optional elevation range.") },
			{ "mud_material", TTRC("Shore Mud"), TTRC("Surface used near the terrain water level.") },
			{ "ground_cover_material", TTRC("Ground Cover"), TTRC("Surface used for patches such as grass or leaf litter.") },
			{ "slope_degrees", TTRC("Rock by Slope"), TTRC("Cliff coverage increases between these two slope angles.") },
			{ "rock_elevation_enabled", TTRC("Add Rock by Elevation"), TTRC("Apply rock above a height range, including on flat shelves.") },
			{ "rock_elevation", TTRC("Rock by Elevation"), TTRC("Cliff coverage increases between these two heights above terrain zero.") },
			{ "shore_height", TTRC("Mud Above Water"), TTRC("Height in metres above the water surface where mud fades out.") },
			{ "ground_cover_amount", TTRC("Ground Cover Amount"), TTRC("How much of the eligible ground receives the cover material.") },
			{ "pattern_scale", TTRC("Patch Size"), TTRC("Size of the large placement pattern in metres.") },
			{ "transition_breakup", TTRC("Edge Breakup"), TTRC("Amount of variation along the boundaries between materials.") },
			{ "macro_variation", TTRC("Broad Color Variation"), TTRC("Amount of color variation across large areas of terrain.") },
			{ "height_blend", TTRC("Texture Height Blend"), TTRC("Strength of height-map blending where surfaces overlap. Requires a height channel on a surface texture.") },
			{ "far_blend", TTRC("Distance Fade"), TTRC("Distances over which the larger-scale texture sample fades in.") },
		};
		for (const Field &field : fields) {
			if (p_path != field.property) {
				continue;
			}
			EditorProperty *editor = EditorInspectorDefaultPlugin::get_editor_for_property(p_object, p_type, p_path, p_hint, p_hint_text, p_usage, p_wide);
			if (!editor) {
				return false;
			}
			const String description = TTR(field.description);
			if (EditorPropertyVector2 *range = Object::cast_to<EditorPropertyVector2>(editor)) {
				if (p_path == "far_blend") {
					range->set_component_caption(0, TTR("Start"), TTR("Distance where the larger texture scale starts blending in."));
					range->set_component_caption(1, TTR("End"), TTR("Distance where the larger texture scale is fully visible."));
				} else {
					range->set_component_caption(0, TTR("Starts"), description);
					range->set_component_caption(1, TTR("Full"), description);
				}
			} else {
				for (int index = 0; index < editor->get_child_count(); ++index) {
					if (Control *control = Object::cast_to<Control>(editor->get_child(index))) {
						control->set_tooltip_text(description);
					}
				}
			}
			add_property_editor(p_path, editor, false, TTR(field.label));
			return true;
		}
		return false;
	}
};

class CrimsonTerrainAutoMaterialEditor : public EditorPlugin {
	GDCLASS(CrimsonTerrainAutoMaterialEditor, EditorPlugin);

public:
	CrimsonTerrainAutoMaterialEditor() {
		Ref<CrimsonTerrainAutoMaterialInspector> inspector;
		inspector.instantiate();
		add_inspector_plugin(inspector);
	}
};
} // namespace

void register_crimson_terrain_auto_material_inspector() {
	EditorPlugins::add_by_type<CrimsonTerrainAutoMaterialEditor>();
}

#endif // TOOLS_ENABLED
