#pragma once

#include <vector>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/marker3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/rect2.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkySurface;

class SkySnowTrackFieldNative : public godot::RefCounted {
	GDCLASS(SkySnowTrackFieldNative, godot::RefCounted)

	godot::Vector2i size;
	godot::Vector2 extent;
	godot::Vector2 spacing;
	godot::PackedByteArray pixels;
	std::vector<int> occupied;
	std::vector<float> strengths;

protected:
	static void _bind_methods();

public:
	void initialize(godot::Vector2 extent_meters, double target_spacing);
	static godot::Vector2i sample_count(godot::Vector2 extent_meters, double target_spacing);
	bool contains(godot::Vector2 point) const;
	bool stamp(godot::Vector2 from, godot::Vector2 to, double diameter, double pressure);
	void restore_step();
	void clear();
	bool has_marks() const { return !occupied.empty(); }
	godot::Vector2i get_size() const { return size; }
	godot::Vector2 get_extent() const { return extent; }
	godot::PackedByteArray get_pixels() const { return pixels; }
	godot::Ref<godot::Image> get_image() const;
};

class SkySnowTrackReceiverNative : public godot::RefCounted {
	GDCLASS(SkySnowTrackReceiverNative, godot::RefCounted)

	godot::ObjectID owner;
	godot::ObjectID geometry;
	godot::ObjectID accumulation;
	godot::ObjectID sky;
	godot::Ref<godot::Resource> settings;
	godot::Ref<godot::RefCounted> material_slot;
	godot::Ref<godot::ShaderMaterial> material;
	godot::Ref<SkySnowTrackFieldNative> field;
	godot::Ref<godot::ImageTexture> texture;
	godot::Rect2 local_rect;
	godot::Vector2 horizontal_scale;
	double original_cull_margin = 0.0;
	double restore_elapsed = 0.0;
	double sdfgi_depth = 0.0;
	double sdfgi_submitted_depth = 0.0;
	double sdfgi_quiet_seconds = 0.0;
	double sdfgi_cooldown = 0.0;
	bool dirty = false;
	bool sdfgi_supported = false;

	godot::Node3D *resolve_sky();
	void bind_settings();
	void connect_accumulation();
	void disconnect_accumulation();
	void on_snow_coverage_changed(double coverage);
	void update_sdfgi_depth();
	void wake_sdfgi();
	bool has_static_sdfgi_geometry() const;
	bool has_pending_sdfgi_refresh() const;
	bool advance_sdfgi_refresh(double delta);
	void invalidate_sdfgi() const;

protected:
	static void _bind_methods();

public:
	void bind(godot::Node3D *receiver);
	void unbind();
	void set_accumulation(godot::Node *new_accumulation);
	void set_settings(const godot::Ref<godot::Resource> &new_settings);
	void update_region();
	godot::PackedStringArray get_warnings(const godot::Node3D *receiver) const;
	double get_snow_depth_meters() const;
	void clear_tracks();
	godot::Dictionary resolve_contact(godot::Vector3 point, double diameter, godot::RID excluded_body);
	void write_contact(godot::Vector2 from, godot::Vector2 to, double diameter, double pressure);
	void advance(double delta);
};

class SkySnowTrackStampNative : public godot::RefCounted {
	GDCLASS(SkySnowTrackStampNative, godot::RefCounted)

	godot::Vector3 queued_position;
	godot::Vector2 previous;
	double elapsed = 0.0;
	bool queued = false;
	bool had_previous = false;

	void sample(godot::Node3D *stamp, godot::Vector3 point, bool swept);

protected:
	static void _bind_methods();

public:
	void refresh(godot::Node3D *stamp);
	void request(godot::Node3D *stamp);
	void advance(godot::Node3D *stamp, double delta);
};

class DynamicSkySnowTrackSettings : public Resource {
	GDCLASS(DynamicSkySnowTrackSettings, Resource)

#define SNOW_TRACK_SETTING(m_type, m_name, m_default, m_value) \
	m_type m_name = m_default; \
	void set_##m_name(m_type p_value) { m_name = m_value; emit_changed(); } \
	m_type get_##m_name() const { return m_name; }
	SNOW_TRACK_SETTING(double, snow_depth_meters, 0.14, CLAMP(p_value, 0.02, 0.50))
	SNOW_TRACK_SETTING(double, compression, 0.80, CLAMP(p_value, 0.0, 0.95))
	SNOW_TRACK_SETTING(double, rim_height_meters, 0.022, CLAMP(p_value, 0.0, 0.08))
	SNOW_TRACK_SETTING(double, normal_strength, 1.0, CLAMP(p_value, 0.0, 1.0))
	SNOW_TRACK_SETTING(bool, retain_grazing_relief, false, p_value)
	SNOW_TRACK_SETTING(double, texel_size_meters, 0.025, CLAMP(p_value, 0.015, 0.10))
#undef SNOW_TRACK_SETTING

protected:
	static void _bind_methods();
};

class DynamicSkySnowTrackReceiver : public Node3D {
	GDCLASS(DynamicSkySnowTrackReceiver, Node3D)

	Ref<SkySnowTrackReceiverNative> native_receiver;
	ObjectID geometry;
	ObjectID accumulation;
	ObjectID substrate;
	ObjectID sky_override;
	Rect2 track_region;
	Ref<DynamicSkySnowTrackSettings> settings;
	uint32_t roof_mask = 1;
	double roof_probe_height = 12.0;

	void set_geometry(MeshInstance3D *p_geometry);
	MeshInstance3D *get_geometry() const;
	void set_track_region(Rect2 p_region);
	Rect2 get_track_region() const { return track_region; }
	void set_accumulation(DynamicSkySurface *p_surface);
	DynamicSkySurface *get_accumulation() const;
	void set_substrate(CollisionObject3D *p_body);
	CollisionObject3D *get_substrate() const;
	void set_settings(const Ref<DynamicSkySnowTrackSettings> &p_settings);
	Ref<DynamicSkySnowTrackSettings> get_settings() const { return settings; }
	void set_sky_override(Node3D *p_sky);
	Node3D *get_sky_override() const;
	void set_roof_mask(uint32_t p_mask) { roof_mask = p_mask; }
	uint32_t get_roof_mask() const { return roof_mask; }
	void set_roof_probe_height(double p_height) { roof_probe_height = p_height; }
	double get_roof_probe_height() const { return roof_probe_height; }

protected:
	static void _bind_methods();

public:
	DynamicSkySnowTrackReceiver();
	void _ready() override;
	void _exit_tree() override;
	PackedStringArray _get_configuration_warnings() const override;
	void _physics_process(double p_delta) override;
	double get_snow_depth_meters() const;
	void clear_tracks();
	Dictionary resolve_contact(Vector3 p_point, double p_diameter, RID p_excluded_body = RID());
	void write_contact(Vector2 p_from, Vector2 p_to, double p_diameter, double p_pressure);
};

class DynamicSkySnowTrackStamp : public Marker3D {
	GDCLASS(DynamicSkySnowTrackStamp, Marker3D)

	Ref<SkySnowTrackStampNative> native_stamp;
	ObjectID receiver;
	ObjectID actor_body;
	double diameter_meters = 0.40;
	double pressure = 1.0;
	bool continuous_contact = false;

	void set_receiver(DynamicSkySnowTrackReceiver *p_receiver);
	DynamicSkySnowTrackReceiver *get_receiver() const;
	void set_actor_body(CollisionObject3D *p_body);
	CollisionObject3D *get_actor_body() const;
	void set_diameter_meters(double p_diameter) { diameter_meters = p_diameter; }
	double get_diameter_meters() const { return diameter_meters; }
	void set_pressure(double p_pressure) { pressure = p_pressure; }
	double get_pressure() const { return pressure; }
	void set_continuous_contact(bool p_active);
	bool get_continuous_contact() const { return continuous_contact; }

protected:
	static void _bind_methods();

public:
	DynamicSkySnowTrackStamp();
	void _ready() override;
	void _physics_process(double p_delta) override;
	void stamp_contact();
};

void register_snow_tracks_types();

} // namespace dynamic_sky
