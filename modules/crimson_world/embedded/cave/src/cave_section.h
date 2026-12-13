#pragma once

#include "cave_data.h"

#include <godot_cpp/classes/node3d.hpp>

namespace godot {

class CaveSection : public Node3D {
	GDCLASS(CaveSection, Node3D)

public:
	void set_passage_id(const String &value);
	String get_passage_id() const;
	void set_left_wall_offset(float value);
	float get_left_wall_offset() const;
	void set_right_wall_offset(float value);
	float get_right_wall_offset() const;
	void set_floor_offset(float value);
	float get_floor_offset() const;
	void set_ceiling_offset(float value);
	float get_ceiling_offset() const;
	void set_length(float value);
	float get_length() const;
	void set_fade(float value);
	float get_fade() const;

	cave::SectionEdit get_section_edit(const Transform3D &cave_from_section) const;

protected:
	static void _bind_methods();
	void _notification(int what);

private:
	void changed();
	void set_dimension(float &dimension, float value, float minimum, float maximum);

	String passage_id;
	cave::SectionEdit dimensions;
};

} // namespace godot
