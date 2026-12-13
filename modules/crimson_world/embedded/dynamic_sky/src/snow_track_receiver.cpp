#include "snow_tracks.hpp"
#include "surface_materials.hpp"
#include "surface_weather.hpp"

#include <cmath>

#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr const char *snow_coverage_changed = "snow_coverage_changed";
constexpr double sdfgi_depth_epsilon = 0.0001;
const Vector3 up(0, 1, 0);

constexpr const char *track_parameters[] = {
	"snow_tracks_enabled", "snow_track_field", "snow_track_rect", "snow_track_resolution",
	"snow_track_depth", "snow_track_compression", "snow_track_rim",
	"snow_track_normal_strength", "snow_track_retain_grazing_relief",
};

template <typename T>
T *resolve(ObjectID id) {
	return Object::cast_to<T>(ObjectDB::get_instance(id));
}

template <typename T>
T *get_node_property(const Node3D *owner, const StringName &name) {
	Object *object = owner->get(name);
	return Object::cast_to<T>(object);
}

ObjectID id_of(const Object *object) {
	return object ? ObjectID(object->get_instance_id()) : ObjectID();
}

void disconnect_if_connected(Object *object, const StringName &signal, const Callable &callable) {
	if (object && object->is_connected(signal, callable)) {
		object->disconnect(signal, callable);
	}
}

Rect2 track_rect(MeshInstance3D *geometry, const Rect2 &region) {
	const AABB bounds = geometry->get_mesh()->get_aabb();
	const Rect2 mesh_rect(Vector2(bounds.position.x, bounds.position.z), Vector2(bounds.size.x, bounds.size.z));
	return region.has_area() ? mesh_rect.intersection(region) : mesh_rect;
}

bool supports_track_geometry(const Ref<ShaderMaterial> &material) {
	if (material.is_null() || material->get_shader().is_null()) {
		return false;
	}
	Dictionary uniforms;
	const TypedArray<Dictionary> list = material->get_shader()->get_shader_uniform_list();
	for (int64_t index = 0; index < list.size(); ++index) {
		const Dictionary property = list[index];
		uniforms[property["name"]] = property["type"];
	}
	return int(uniforms.get(StringName("snow_tracks_enabled"), 0)) == Variant::BOOL &&
			int(uniforms.get(StringName("snow_track_rect"), 0)) == Variant::VECTOR4 &&
			int(uniforms.get(StringName("snow_track_resolution"), 0)) == Variant::VECTOR2 &&
			int(uniforms.get(StringName("snow_track_depth"), 0)) == Variant::FLOAT &&
			int(uniforms.get(StringName("snow_track_compression"), 0)) == Variant::FLOAT &&
			int(uniforms.get(StringName("snow_track_rim"), 0)) == Variant::FLOAT;
}
} // namespace

void register_snow_tracks_types() {
	ClassDB::register_internal_class<SkySnowTrackFieldNative>();
	ClassDB::register_internal_class<SkySnowTrackReceiverNative>();
	ClassDB::register_internal_class<SkySnowTrackStampNative>();
	ClassDB::register_class<DynamicSkySnowTrackSettings>();
	ClassDB::register_class<DynamicSkySnowTrackReceiver>();
	ClassDB::register_class<DynamicSkySnowTrackStamp>();
}

void SkySnowTrackReceiverNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bind", "receiver"), &SkySnowTrackReceiverNative::bind);
	ClassDB::bind_method(D_METHOD("unbind"), &SkySnowTrackReceiverNative::unbind);
	ClassDB::bind_method(D_METHOD("set_accumulation", "accumulation"), &SkySnowTrackReceiverNative::set_accumulation);
	ClassDB::bind_method(D_METHOD("set_settings", "settings"), &SkySnowTrackReceiverNative::set_settings);
	ClassDB::bind_method(D_METHOD("update_region"), &SkySnowTrackReceiverNative::update_region);
	ClassDB::bind_method(D_METHOD("get_snow_depth_meters"), &SkySnowTrackReceiverNative::get_snow_depth_meters);
	ClassDB::bind_method(D_METHOD("clear_tracks"), &SkySnowTrackReceiverNative::clear_tracks);
	ClassDB::bind_method(D_METHOD("resolve_contact", "point", "diameter", "excluded_body"), &SkySnowTrackReceiverNative::resolve_contact, DEFVAL(RID()));
	ClassDB::bind_method(D_METHOD("write_contact", "from", "to", "diameter", "pressure"), &SkySnowTrackReceiverNative::write_contact);
	ClassDB::bind_method(D_METHOD("advance", "delta"), &SkySnowTrackReceiverNative::advance);
}

void SkySnowTrackReceiverNative::bind(Node3D *receiver) {
	unbind();
	if (!receiver) {
		return;
	}
	receiver->set_physics_process(false);
	if (Engine::get_singleton()->is_editor_hint()) {
		accumulation = id_of(get_node_property<Node>(receiver, "accumulation"));
		settings = receiver->get("settings");
		return;
	}
	if (!get_warnings(receiver).is_empty()) {
		return;
	}
	MeshInstance3D *mesh = get_node_property<MeshInstance3D>(receiver, "geometry");
	const Ref<SkyWeatherMaterialSlotNative> slot = SkyWeatherMaterialSlotNative::acquire(mesh, SkyWeatherMaterialSlotNative::WHOLE_OVERRIDE, receiver->get_instance_id());
	if (slot.is_null()) {
		return;
	}
	material_slot = slot;
	owner = id_of(receiver);
	geometry = id_of(mesh);
	original_cull_margin = mesh->get_extra_cull_margin();
	material = slot->get_local_material();
	RenderingServer *renderer = RenderingServer::get_singleton();
	sdfgi_supported = renderer->get_current_rendering_method() == "forward_plus" && renderer->has_method("instance_invalidate_sdfgi");
	if (sdfgi_supported) {
		mesh->connect("visibility_changed", callable_mp(this, &SkySnowTrackReceiverNative::wake_sdfgi));
	}
	set_accumulation(get_node_property<Node>(receiver, "accumulation"));
	set_settings(receiver->get("settings"));
}

void SkySnowTrackReceiverNative::unbind() {
	if (settings.is_valid()) {
		disconnect_if_connected(settings.ptr(), "changed", callable_mp(this, &SkySnowTrackReceiverNative::bind_settings));
	}
	disconnect_accumulation();
	MeshInstance3D *mesh = resolve<MeshInstance3D>(geometry);
	disconnect_if_connected(mesh, "visibility_changed", callable_mp(this, &SkySnowTrackReceiverNative::wake_sdfgi));
	Node3D *receiver = resolve<Node3D>(owner);
	const Ref<SkyWeatherMaterialSlotNative> slot = material_slot;
	const bool owns_override = slot.is_valid() && slot->is_current();
	if (slot.is_valid()) {
		const Ref<ShaderMaterial> authored = slot->get_authored_material();
		if (material.is_valid() && authored.is_valid()) {
			for (const char *parameter : track_parameters) {
				material->set_shader_parameter(parameter, authored->get_shader_parameter(parameter));
			}
		}
		if (receiver) {
			slot->release(receiver->get_instance_id());
		}
		material_slot.unref();
	}
	if (mesh && owns_override) {
		if (sdfgi_supported && receiver && !receiver->is_ancestor_of(mesh) && has_static_sdfgi_geometry() &&
				Math::max(sdfgi_depth, sdfgi_submitted_depth) >= sdfgi_depth_epsilon) {
			invalidate_sdfgi();
		}
		mesh->set_extra_cull_margin(original_cull_margin);
	}
	owner = ObjectID();
	geometry = ObjectID();
	accumulation = ObjectID();
	sky = ObjectID();
	settings.unref();
	material.unref();
	field.unref();
	texture.unref();
	sdfgi_supported = false;
	sdfgi_depth = 0.0;
	sdfgi_submitted_depth = 0.0;
	sdfgi_quiet_seconds = 0.0;
	sdfgi_cooldown = 0.0;
	dirty = false;
}

void SkySnowTrackReceiverNative::set_accumulation(Node *value) {
	if (accumulation == id_of(value)) {
		return;
	}
	disconnect_accumulation();
	accumulation = id_of(value);
	if (sdfgi_supported) {
		connect_accumulation();
		update_sdfgi_depth();
	}
}

void SkySnowTrackReceiverNative::set_settings(const Ref<Resource> &value) {
	if (settings == value) {
		return;
	}
	const Callable changed = callable_mp(this, &SkySnowTrackReceiverNative::bind_settings);
	if (settings.is_valid()) {
		disconnect_if_connected(settings.ptr(), "changed", changed);
	}
	settings = value;
	if (settings.is_valid() && material.is_valid()) {
		settings->connect("changed", changed);
	}
	bind_settings();
}

void SkySnowTrackReceiverNative::update_region() {
	bind_settings();
}

void SkySnowTrackReceiverNative::connect_accumulation() {
	Node *surface = resolve<Node>(accumulation);
	if (surface && surface->has_signal(snow_coverage_changed)) {
		surface->connect(snow_coverage_changed, callable_mp(this, &SkySnowTrackReceiverNative::on_snow_coverage_changed));
	}
}

void SkySnowTrackReceiverNative::disconnect_accumulation() {
	Node *surface = resolve<Node>(accumulation);
	if (surface && surface->has_signal(snow_coverage_changed)) {
		disconnect_if_connected(surface, snow_coverage_changed, callable_mp(this, &SkySnowTrackReceiverNative::on_snow_coverage_changed));
	}
}

PackedStringArray SkySnowTrackReceiverNative::get_warnings(const Node3D *receiver) const {
	PackedStringArray warnings;
	if (!receiver) {
		return warnings;
	}
	MeshInstance3D *mesh = get_node_property<MeshInstance3D>(receiver, "geometry");
	const Ref<Resource> config = receiver->get("settings");
	if (!mesh || mesh->get_mesh().is_null() || !get_node_property<Node>(receiver, "accumulation") ||
			!get_node_property<CollisionObject3D>(receiver, "substrate") || config.is_null()) {
		warnings.append("Assign a mesh, its accumulation component, a substrate body, and track settings.");
		return warnings;
	}
	const Ref<ShaderMaterial> shader_material = mesh->get_material_override();
	if (!supports_track_geometry(shader_material)) {
		warnings.append("Assign a ShaderMaterial that includes Snow Track Geometry in Material Override.");
	} else if ((mesh->is_inside_tree() ? mesh->get_global_basis() : mesh->get_basis()).get_column(1).normalized().dot(up) < 0.999) {
		warnings.append("The receiving mesh's local +Y axis must point up. Author slopes in its vertices.");
	} else if (!track_rect(mesh, receiver->get("track_region")).has_area()) {
		warnings.append("Place the track region inside the mesh's local X/Z bounds.");
	}
	return warnings;
}

double SkySnowTrackReceiverNative::get_snow_depth_meters() const {
	Node *surface = resolve<Node>(accumulation);
	if (!surface || settings.is_null()) {
		return 0.0;
	}
	const Vector3 coating = surface->call("get_accumulation");
	return double(settings->get("snow_depth_meters")) * coating.y;
}

void SkySnowTrackReceiverNative::clear_tracks() {
	if (field.is_valid()) {
		field->clear();
		restore_elapsed = 0.0;
		dirty = true;
		if (Node3D *receiver = resolve<Node3D>(owner)) {
			receiver->set_physics_process(true);
		}
	}
}

Node3D *SkySnowTrackReceiverNative::resolve_sky() {
	Node3D *receiver = resolve<Node3D>(owner);
	if (!receiver || !receiver->is_inside_tree()) {
		return nullptr;
	}
	const Ref<World3D> world = receiver->get_world_3d();
	if (Node3D *explicit_sky = get_node_property<Node3D>(receiver, "sky_override")) {
		return explicit_sky->is_inside_tree() && explicit_sky->get_world_3d() == world ? explicit_sky : nullptr;
	}
	Node3D *cached = resolve<Node3D>(sky);
	if (cached && cached->is_inside_tree() && cached->get_world_3d() == world) {
		return cached;
	}
	sky = ObjectID();
	const TypedArray<Node> worlds = receiver->get_tree()->get_nodes_in_group("dynamic_sky_worlds");
	for (int64_t index = 0; index < worlds.size(); ++index) {
		Object *entry = worlds[index];
		auto *candidate = Object::cast_to<Node3D>(entry);
		if (candidate && candidate->is_inside_tree() && candidate->get_world_3d() == world) {
			sky = id_of(candidate);
			return candidate;
		}
	}
	return nullptr;
}

Dictionary SkySnowTrackReceiverNative::resolve_contact(Vector3 point, double diameter, RID excluded_body) {
	const double depth = get_snow_depth_meters();
	Node3D *receiver = resolve<Node3D>(owner);
	MeshInstance3D *mesh = resolve<MeshInstance3D>(geometry);
	if (!receiver || !mesh || field.is_null() || depth <= 0.02 || !point.is_finite() || !std::isfinite(diameter) || diameter <= 0.0) {
		return Dictionary();
	}
	Node3D *local_sky = resolve_sky();
	if (local_sky && bool(local_sky->call("is_space_mode"))) {
		return Dictionary();
	}
	const Vector3 local = mesh->to_local(point);
	const Vector2 field_position = (Vector2(local.x, local.z) - local_rect.position) * horizontal_scale;
	if (!field->contains(field_position)) {
		return Dictionary();
	}
	CollisionObject3D *substrate = get_node_property<CollisionObject3D>(receiver, "substrate");
	PhysicsDirectSpaceState3D *space = receiver->get_world_3d()->get_direct_space_state();
	if (!substrate || !space) {
		return Dictionary();
	}
	TypedArray<RID> excluded;
	if (excluded_body.is_valid()) {
		excluded.append(excluded_body);
	}
	const Ref<PhysicsRayQueryParameters3D> query = PhysicsRayQueryParameters3D::create(
			point + up * 0.05, point - up * (depth + diameter * 0.5), substrate->get_collision_layer(), excluded);
	const Dictionary hit = space->intersect_ray(query);
	if (hit.is_empty()) {
		return Dictionary();
	}
	Object *collider = hit["collider"];
	const Vector3 normal = hit["normal"];
	if (collider != substrate || normal.y < 0.5) {
		return Dictionary();
	}
	const Vector3 ground = hit["position"];
	if (local_sky) {
		Node *exposure = local_sky->get_node_or_null(NodePath("WeatherExposure"));
		if (exposure && exposure->has_method("get_water_level_at") && ground.y <= double(exposure->call("get_water_level_at", ground))) {
			return Dictionary();
		}
	}
	const uint32_t mask = int64_t(receiver->get("roof_mask"));
	const double roof_height = receiver->get("roof_probe_height");
	if (mask != 0 && roof_height > 0.05) {
		excluded.append(substrate->get_rid());
		const Ref<PhysicsRayQueryParameters3D> roof = PhysicsRayQueryParameters3D::create(ground + up * 0.05, ground + up * roof_height, mask, excluded);
		if (!space->intersect_ray(roof).is_empty()) {
			return Dictionary();
		}
	}
	const double pressure = Math::lerp(1.0, 0.2, Math::clamp((point.y - ground.y - depth) / (diameter * 0.5), 0.0, 1.0));
	Dictionary result;
	result[StringName("position")] = field_position;
	result[StringName("pressure")] = pressure;
	return result;
}

void SkySnowTrackReceiverNative::write_contact(Vector2 from, Vector2 to, double diameter, double pressure) {
	if (field.is_valid() && field->stamp(from, to, diameter, pressure)) {
		dirty = true;
		if (Node3D *receiver = resolve<Node3D>(owner)) {
			receiver->set_physics_process(true);
		}
	}
}

void SkySnowTrackReceiverNative::advance(double delta) {
	Node3D *receiver = resolve<Node3D>(owner);
	if (!receiver) {
		return;
	}
	if (field.is_valid() && field->has_marks()) {
		if (get_snow_depth_meters() <= 0.001) {
			field->clear();
			restore_elapsed = 0.0;
			dirty = true;
		} else {
			double snow = 0.0;
			if (Node3D *local_sky = resolve_sky()) {
				const Dictionary weather = local_sky->call("get_weather_at", receiver->get_global_position());
				snow = weather.get(StringName("snow"), 0.0);
			}
			const double interval = 15.0 / Math::lerp(1.0, 5.0, std::pow(snow, 3.0));
			restore_elapsed += delta;
			if (restore_elapsed >= interval) {
				restore_elapsed = std::fmod(restore_elapsed, interval);
				field->restore_step();
				dirty = true;
			}
		}
	}
	if (field.is_valid() && dirty) {
		texture->update(field->get_image());
		dirty = false;
	}
	const bool refreshing = advance_sdfgi_refresh(delta);
	receiver->set_physics_process(refreshing || (field.is_valid() && field->has_marks()));
}

bool SkySnowTrackReceiverNative::has_static_sdfgi_geometry() const {
	MeshInstance3D *mesh = resolve<MeshInstance3D>(geometry);
	if (!mesh || !mesh->is_inside_tree() || !mesh->is_visible_in_tree() || mesh->get_gi_mode() != GeometryInstance3D::GI_MODE_STATIC) {
		return false;
	}
	Viewport *viewport = mesh->get_viewport();
	const Ref<World3D> world = viewport ? viewport->find_world_3d() : Ref<World3D>();
	return world.is_valid() && world->get_scenario().is_valid() && mesh->get_instance().is_valid();
}

void SkySnowTrackReceiverNative::on_snow_coverage_changed(double) {
	update_sdfgi_depth();
}

void SkySnowTrackReceiverNative::update_sdfgi_depth() {
	if (!sdfgi_supported) {
		return;
	}
	const double depth = field.is_valid() ? get_snow_depth_meters() : 0.0;
	if (std::abs(depth - sdfgi_depth) >= sdfgi_depth_epsilon) {
		sdfgi_depth = depth;
		sdfgi_quiet_seconds = 0.0;
	}
	wake_sdfgi();
}

void SkySnowTrackReceiverNative::wake_sdfgi() {
	Node3D *receiver = resolve<Node3D>(owner);
	if (receiver && has_pending_sdfgi_refresh() && has_static_sdfgi_geometry()) {
		receiver->set_physics_process(true);
	}
}

bool SkySnowTrackReceiverNative::has_pending_sdfgi_refresh() const {
	return std::abs(sdfgi_depth - sdfgi_submitted_depth) >= sdfgi_depth_epsilon;
}

bool SkySnowTrackReceiverNative::advance_sdfgi_refresh(double delta) {
	if (!sdfgi_supported) {
		return false;
	}
	sdfgi_cooldown = Math::max(sdfgi_cooldown - delta, 0.0);
	if (!has_pending_sdfgi_refresh() || !has_static_sdfgi_geometry()) {
		return sdfgi_cooldown > 0.0;
	}
	sdfgi_quiet_seconds += delta;
	if (sdfgi_cooldown <= 0.0 && (std::abs(sdfgi_depth - sdfgi_submitted_depth) >= 0.02 || sdfgi_quiet_seconds >= 0.35)) {
		invalidate_sdfgi();
		sdfgi_submitted_depth = sdfgi_depth;
		sdfgi_cooldown = 1.5;
	}
	return true;
}

void SkySnowTrackReceiverNative::invalidate_sdfgi() const {
	if (MeshInstance3D *mesh = resolve<MeshInstance3D>(geometry)) {
		RenderingServer::get_singleton()->call("instance_invalidate_sdfgi", mesh->get_instance());
	}
}

void SkySnowTrackReceiverNative::bind_settings() {
	Node3D *receiver = resolve<Node3D>(owner);
	MeshInstance3D *mesh = resolve<MeshInstance3D>(geometry);
	if (!receiver || !mesh || mesh->get_mesh().is_null() || material.is_null()) {
		return;
	}
	const Rect2 next_rect = track_rect(mesh, receiver->get("track_region"));
	const Basis basis = mesh->get_global_basis();
	horizontal_scale = Vector2(basis.get_column(0).length(), basis.get_column(2).length());
	const Vector2 extent = next_rect.size * horizontal_scale;
	if (settings.is_null() || extent.x <= 0.001 || extent.y <= 0.001) {
		field.unref();
		texture.unref();
		material->set_shader_parameter("snow_tracks_enabled", false);
		material->set_shader_parameter("snow_track_field", Variant());
		mesh->set_extra_cull_margin(original_cull_margin);
		receiver->set_physics_process(false);
		update_sdfgi_depth();
		return;
	}
	const double spacing = settings->get("texel_size_meters");
	const Vector2i size = SkySnowTrackFieldNative::sample_count(extent, spacing);
	if (field.is_null() || local_rect != next_rect || !field->get_extent().is_equal_approx(extent) || field->get_size() != size) {
		local_rect = next_rect;
		field.instantiate();
		field->initialize(extent, spacing);
		texture = ImageTexture::create_from_image(field->get_image());
		material->set_shader_parameter("snow_track_field", texture);
		material->set_shader_parameter("snow_track_rect", Vector4(local_rect.position.x, local_rect.position.y, local_rect.size.x, local_rect.size.y));
		material->set_shader_parameter("snow_track_resolution", Vector2(size));
		restore_elapsed = 0.0;
		dirty = false;
	}
	material->set_shader_parameter("snow_tracks_enabled", true);
	material->set_shader_parameter("snow_track_depth", settings->get("snow_depth_meters"));
	material->set_shader_parameter("snow_track_compression", settings->get("compression"));
	material->set_shader_parameter("snow_track_rim", settings->get("rim_height_meters"));
	material->set_shader_parameter("snow_track_normal_strength", settings->get("normal_strength"));
	material->set_shader_parameter("snow_track_retain_grazing_relief", settings->get("retain_grazing_relief"));
	const double depth = settings->get("snow_depth_meters");
	const double rim = settings->get("rim_height_meters");
	mesh->set_extra_cull_margin(Math::max(original_cull_margin, depth + rim));
	update_sdfgi_depth();
}

#define BIND_SNOW_TRACK_PROPERTY(m_class, m_type, m_name, m_hint, m_hint_text) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_text), "set_" #m_name, "get_" #m_name)

void DynamicSkySnowTrackSettings::_bind_methods() {
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackSettings, FLOAT, snow_depth_meters, PROPERTY_HINT_RANGE, "0.02,0.50,0.005,suffix:m");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackSettings, FLOAT, compression, PROPERTY_HINT_RANGE, "0,0.95,0.01");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackSettings, FLOAT, rim_height_meters, PROPERTY_HINT_RANGE, "0,0.08,0.001,suffix:m");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackSettings, FLOAT, normal_strength, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackSettings, BOOL, retain_grazing_relief, PROPERTY_HINT_NONE, "");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackSettings, FLOAT, texel_size_meters, PROPERTY_HINT_RANGE, "0.015,0.10,0.005,suffix:m");
}

void DynamicSkySnowTrackReceiver::_bind_methods() {
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, OBJECT, geometry, PROPERTY_HINT_NODE_TYPE, "MeshInstance3D");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, RECT2, track_region, PROPERTY_HINT_NONE, "");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, OBJECT, accumulation, PROPERTY_HINT_NODE_TYPE, "DynamicSkySurface");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, OBJECT, substrate, PROPERTY_HINT_NODE_TYPE, "CollisionObject3D");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, OBJECT, settings, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkySnowTrackSettings");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, OBJECT, sky_override, PROPERTY_HINT_NODE_TYPE, "DynamicSky");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, INT, roof_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_SNOW_TRACK_PROPERTY(DynamicSkySnowTrackReceiver, FLOAT, roof_probe_height, PROPERTY_HINT_RANGE, "0,40,0.1,suffix:m");
	ClassDB::bind_method(D_METHOD("get_snow_depth_meters"), &DynamicSkySnowTrackReceiver::get_snow_depth_meters);
	ClassDB::bind_method(D_METHOD("clear_tracks"), &DynamicSkySnowTrackReceiver::clear_tracks);
	ClassDB::bind_method(D_METHOD("resolve_contact", "point", "diameter", "excluded_body"), &DynamicSkySnowTrackReceiver::resolve_contact, DEFVAL(RID()));
	ClassDB::bind_method(D_METHOD("write_contact", "from", "to", "diameter", "pressure"), &DynamicSkySnowTrackReceiver::write_contact);
}

#undef BIND_SNOW_TRACK_PROPERTY

DynamicSkySnowTrackReceiver::DynamicSkySnowTrackReceiver() {
	native_receiver.instantiate();
}

void DynamicSkySnowTrackReceiver::_ready() {
	native_receiver->bind(this);
}

void DynamicSkySnowTrackReceiver::_exit_tree() {
	native_receiver->unbind();
}

PackedStringArray DynamicSkySnowTrackReceiver::_get_configuration_warnings() const {
	return native_receiver->get_warnings(this);
}

void DynamicSkySnowTrackReceiver::_physics_process(double p_delta) {
	native_receiver->advance(p_delta);
}

void DynamicSkySnowTrackReceiver::set_geometry(MeshInstance3D *p_geometry) {
	geometry = id_of(p_geometry);
}

MeshInstance3D *DynamicSkySnowTrackReceiver::get_geometry() const {
	return resolve<MeshInstance3D>(geometry);
}

void DynamicSkySnowTrackReceiver::set_track_region(Rect2 p_region) {
	track_region = p_region;
	native_receiver->update_region();
	update_configuration_warnings();
}

void DynamicSkySnowTrackReceiver::set_accumulation(DynamicSkySurface *p_surface) {
	accumulation = id_of(p_surface);
	native_receiver->set_accumulation(p_surface);
}

DynamicSkySurface *DynamicSkySnowTrackReceiver::get_accumulation() const {
	return resolve<DynamicSkySurface>(accumulation);
}

void DynamicSkySnowTrackReceiver::set_substrate(CollisionObject3D *p_body) {
	substrate = id_of(p_body);
}

CollisionObject3D *DynamicSkySnowTrackReceiver::get_substrate() const {
	return resolve<CollisionObject3D>(substrate);
}

void DynamicSkySnowTrackReceiver::set_settings(const Ref<DynamicSkySnowTrackSettings> &p_settings) {
	settings = p_settings;
	native_receiver->set_settings(p_settings);
}

void DynamicSkySnowTrackReceiver::set_sky_override(Node3D *p_sky) {
	sky_override = id_of(p_sky);
}

Node3D *DynamicSkySnowTrackReceiver::get_sky_override() const {
	return resolve<Node3D>(sky_override);
}

double DynamicSkySnowTrackReceiver::get_snow_depth_meters() const {
	return native_receiver->get_snow_depth_meters();
}

void DynamicSkySnowTrackReceiver::clear_tracks() {
	native_receiver->clear_tracks();
}

Dictionary DynamicSkySnowTrackReceiver::resolve_contact(Vector3 p_point, double p_diameter, RID p_excluded_body) {
	return native_receiver->resolve_contact(p_point, p_diameter, p_excluded_body);
}

void DynamicSkySnowTrackReceiver::write_contact(Vector2 p_from, Vector2 p_to, double p_diameter, double p_pressure) {
	native_receiver->write_contact(p_from, p_to, p_diameter, p_pressure);
}

} // namespace dynamic_sky
