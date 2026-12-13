#pragma once

#include "cave_graph.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <future>
#include <memory>
#include <unordered_map>

namespace cave { class CaveRayMesh; struct EditSurfaceSnapshot; struct LocalClip; struct SectionFrame; }

namespace godot {
class MeshInstance3D;
class SpotLight3D;

class Cave : public Node3D {
	GDCLASS(Cave, Node3D)

	struct Build;
	struct Draw;
	enum class BuildPurpose { PREVIEW, RUNTIME, BAKE };
	Ref<CaveGraph> graph;
	Ref<Environment> cave_environment;
	Ref<Material> stone;
	int64_t cave_seed = 4187;
	bool live_preview = true;
	bool cutaway = false;
	bool authoring_active = false;
	bool build_pending = false;
	double delay_remaining = 0.0;
	uint64_t revision = 0;
	uint64_t running_revision = 0;
	uint64_t installed_revision = 0;
	std::shared_ptr<std::atomic_bool> cancel;
	std::future<std::unique_ptr<Build>> worker;
	std::unique_ptr<Draw> draw;
	Node3D *generated = nullptr;
	MeshInstance3D *bedrock = nullptr;
	SpotLight3D *preview_lamp = nullptr;
	Transform3D preview_camera;
	bool has_preview_camera = false;
	TypedArray<PackedVector3Array> paths;
	TypedArray<PackedVector3Array> walk_paths;
	String preview_error;
	std::unordered_map<uint64_t, bool> edit_contribution;

	bool prepare(cave::BuildInput &input, Draw &draw_info, String &error) const;
	static std::unique_ptr<Build> build(cave::BuildInput input, BuildPurpose purpose, bool material_groups);
	void start_worker();
	void finish(std::unique_ptr<Build> result, bool editor);
	void install(Build &result, bool editor);
	void on_edited();
	void on_authored_edit(uint64_t id);
	void watch_edit_added(Node *node);
	void watch_edit_removed(Node *node);
	void collect_edits(Node *parent, const Transform3D &to_cave, cave::BuildInput &input, Draw &draw_info) const;
	void clear_scene();
	void report_failure(const String &message);
	Ref<Material> stone_material();
	void set_spawn();

protected:
	static void _bind_methods();

public:
	Cave();
	~Cave() override;
	void _ready() override;
	void _exit_tree() override;
	void _process(double delta) override;

	Ref<CaveGraph> get_graph() const { return graph; }
	void set_graph(const Ref<CaveGraph> &value);
	int64_t get_cave_seed() const { return cave_seed; }
	void set_cave_seed(int64_t value);
	Ref<Environment> get_cave_environment() const { return cave_environment; }
	void set_cave_environment(const Ref<Environment> &value);
	void set_live_preview(bool enabled);
	bool is_live_preview() const { return live_preview; }
	void set_cutaway(bool enabled);
	bool get_cutaway() const { return cutaway; }
	void set_authoring_active(bool enabled);
	void set_preview_camera(const Transform3D &camera);
	void request_preview(bool immediate = false);
	bool regenerate_cave();
	Dictionary validate_layout() const;
	Dictionary benchmark() const;
	Dictionary pick_surface(const Vector3 &origin, const Vector3 &direction) const;
	Dictionary find_support(const Vector3 &origin, const Vector3 &direction) const;
	Array get_preview_paths() const { return paths; }
	TypedArray<PackedVector3Array> get_test_paths() const { return walk_paths; }
	PackedVector3Array get_test_route() const;
	String get_preview_error() const { return preview_error; }
	Ref<Texture2D> get_plan_mask() const { return plan_mask; }
	Rect2 get_plan_bounds() const { return plan_bounds; }
	Ref<ArrayMesh> get_full_mesh() const { return full_mesh; }
	std::shared_ptr<const cave::EditSurfaceSnapshot> get_edit_surface() const { return edit_surface; }
	const cave::LocalClip *get_local_clip() const { return local_clip.get(); }
	Node3D *get_generated() const { return generated; }
	bool is_preview_current() const { return full_mesh.is_valid() && installed_revision == revision; }
	Ref<ArrayMesh> get_editor_shell_mesh() const { return cutaway && cutaway_mesh.is_valid() ? cutaway_mesh : full_mesh; }
	void set_local_cutaway_mesh(const Ref<ArrayMesh> &mesh, const cave::LocalClip &clip);
	void clear_local_cutaway_mesh();
	bool get_section_frame(const String &passage, const Vector3 &position, cave::SectionFrame &frame) const;
	Dictionary bake_to_scene(const String &path);
	Dictionary inspect_walk_route(const String &from, const String &to);

private:
	Ref<ArrayMesh> full_mesh;
	Ref<ArrayMesh> cutaway_mesh;
	Ref<ArrayMesh> local_cutaway_mesh;
	std::shared_ptr<const cave::EditSurfaceSnapshot> edit_surface;
	std::unique_ptr<cave::LocalClip> local_clip;
	Ref<Texture2D> plan_mask;
	Rect2 plan_bounds;
	std::unique_ptr<cave::CaveRayMesh> picking_mesh;
};

} // namespace godot
