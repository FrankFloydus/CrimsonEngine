#pragma once

#include <godot_cpp/classes/editor_inspector_plugin.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace godot {

class CaveWaypointEdit : public Node3D {
	GDCLASS(CaveWaypointEdit, Node3D)

public:
	void sync(const Dictionary &point, const Vector2 &scales);
	void set_editability(bool movable, bool has_profile, bool can_be_entry);
	void flush_transform();
	String get_waypoint_id() const;
	String get_title() const;
	String get_role() const;
	float get_width_scale() const;
	float get_ceiling_scale() const;
	bool can_request_entry() const;
	void request_entry();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &property) const;
	void _notification(int what);

private:
	void set_title(const String &value);
	String get_role_label() const;
	void set_width_scale(float value);
	void set_ceiling_scale(float value);
	void set_profile_scale(float &target, float value, const StringName &property);

	String waypoint_id;
	String title;
	String role = "poi";
	Vector3 observed_position;
	float width_scale = 1.0f;
	float ceiling_scale = 1.0f;
	bool movable = false;
	bool has_profile = false;
	bool can_be_entry = false;
};

class CaveWaypointInspector : public EditorInspectorPlugin {
	GDCLASS(CaveWaypointInspector, EditorInspectorPlugin)

public:
	bool _can_handle(Object *object) const override;
	void _parse_begin(Object *object) override;

protected:
	static void _bind_methods() {}
};

} // namespace godot
