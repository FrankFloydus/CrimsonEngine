#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace cave { struct BuildInput; }

namespace godot {

class Material;
class MeshInstance3D;

class CaveWorkshopPoint : public Node3D {
	GDCLASS(CaveWorkshopPoint, Node3D)

public:
	void set_width(double value);
	double get_width() const { return width; }
	void set_height(double value);
	double get_height() const { return height; }
	void set_previous(const NodePath &value);
	NodePath get_previous() const { return previous; }

protected:
	static void _bind_methods();
	void _notification(int what);

private:
	void changed(bool dimensions);
	double width = 4.0;
	double height = 3.2;
	NodePath previous;
};

class CaveWorkshop : public Node3D {
	GDCLASS(CaveWorkshop, Node3D)

public:
	CaveWorkshop();
	~CaveWorkshop() override;
	void _ready() override;
	void _exit_tree() override;
	void _process(double delta) override;

	void request_preview(bool immediate = false);
	bool is_preview_current() const;
	String get_preview_error() const;
	Ref<ArrayMesh> get_preview_mesh() const;
	Ref<ArrayMesh> get_full_mesh() const;
	Node3D *get_generated() const;
	Dictionary pick_surface(const Vector3 &origin, const Vector3 &direction) const;
	Transform3D get_spawn_transform() const;

	void set_seed(int64_t value);
	int64_t get_seed() const { return seed; }
	void set_cutaway(bool value);
	bool get_cutaway() const { return cutaway; }
	void set_rock_material(const Ref<Material> &value);
	Ref<Material> get_rock_material() const;

protected:
	static void _bind_methods();
	void _notification(int what);

private:
	struct Build;
	struct Preview;
	std::unique_ptr<Preview> preview;
	std::vector<uint64_t> authored_order;
	bool active = false;
	int64_t seed = 4187;
	bool cutaway = false;
	Ref<Material> rock_material;

	void watch_children();
	void on_edit_changed();
	bool capture(cave::BuildInput &input, String &error) const;
	static std::unique_ptr<Build> build(cave::BuildInput input, bool make_cutaway);
	void start(bool asynchronous);
	void install(Build &result, uint64_t revision);
	void fail_preview(const String &error, bool empty);
	void show_editor_mesh();
	void set_spawn(const Build &result);
};

} // namespace godot
