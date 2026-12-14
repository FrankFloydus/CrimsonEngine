#pragma once

#include "core/object/class_db.h"
#include "scene/resources/weather_material_3d.h"

// Native slot-compatible PBR material. Specialized ShaderMaterials share the
// same authoring metadata, so a change of renderer keeps the response data.
class DreadMaterial3D : public WeatherMaterial3D {
	GDCLASS(DreadMaterial3D, WeatherMaterial3D);

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("get_material_type"), &DreadMaterial3D::get_material_type);
		ClassDB::bind_method(D_METHOD("get_deposit_response"), &DreadMaterial3D::get_deposit_response);
	}

public:
	String get_material_type() const {
		return get_meta(SNAME("dread_material_type"), "Standard");
	}

	static Vector4 response_for(const Material *p_source) {
		return Vector4(p_source->get_meta(SNAME("dread_snow_response"), 1.0),
				p_source->get_meta(SNAME("dread_dust_response"), 1.0),
				p_source->get_meta(SNAME("dread_snow_max_slope"), 55.0),
				p_source->get_meta(SNAME("dread_dust_max_slope"), 35.0));
	}

	Vector4 get_deposit_response() const { return response_for(this); }
};
