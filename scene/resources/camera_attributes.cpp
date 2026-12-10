/**************************************************************************/
/*  camera_attributes.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "camera_attributes.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/resources/curve.h"
#include "scene/resources/image_texture.h"
#include "servers/rendering/rendering_server.h"

void CameraAttributes::set_exposure_multiplier(float p_multiplier) {
	exposure_multiplier = p_multiplier;
	_update_exposure();
	emit_changed();
}

float CameraAttributes::get_exposure_multiplier() const {
	return exposure_multiplier;
}

void CameraAttributes::set_exposure_sensitivity(float p_sensitivity) {
	exposure_sensitivity = p_sensitivity;
	_update_exposure();
	emit_changed();
}

float CameraAttributes::get_exposure_sensitivity() const {
	return exposure_sensitivity;
}

void CameraAttributes::_update_exposure() {
	float exposure_normalization = 1.0;
	// Ignore physical properties if not using physical light units.
	if (GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/use_physical_light_units")) {
		exposure_normalization = calculate_exposure_normalization();
	}

	RS::get_singleton()->camera_attributes_set_exposure(camera_attributes, exposure_multiplier, exposure_normalization);
}

void CameraAttributes::_update_local_exposure() {
	RS::get_singleton()->camera_attributes_set_local_exposure(camera_attributes,
			local_exposure_enabled, local_exposure_highlight_contrast, local_exposure_shadow_contrast, local_exposure_middle_gray_bias);
	emit_changed();
}

void CameraAttributes::set_local_exposure_enabled(bool p_enabled) {
	if (local_exposure_enabled == p_enabled) {
		return;
	}
	local_exposure_enabled = p_enabled;
	_update_local_exposure();
	notify_property_list_changed();
}

bool CameraAttributes::is_local_exposure_enabled() const {
	return local_exposure_enabled;
}

void CameraAttributes::set_local_exposure_highlight_contrast(float p_contrast) {
	ERR_FAIL_COND(!Math::is_finite(p_contrast));
	local_exposure_highlight_contrast = CLAMP(p_contrast, 0.0f, 2.0f);
	_update_local_exposure();
}

float CameraAttributes::get_local_exposure_highlight_contrast() const {
	return local_exposure_highlight_contrast;
}

void CameraAttributes::set_local_exposure_shadow_contrast(float p_contrast) {
	ERR_FAIL_COND(!Math::is_finite(p_contrast));
	local_exposure_shadow_contrast = CLAMP(p_contrast, 0.0f, 2.0f);
	_update_local_exposure();
}

float CameraAttributes::get_local_exposure_shadow_contrast() const {
	return local_exposure_shadow_contrast;
}

void CameraAttributes::set_local_exposure_middle_gray_bias(float p_stops) {
	ERR_FAIL_COND(!Math::is_finite(p_stops));
	local_exposure_middle_gray_bias = CLAMP(p_stops, -8.0f, 8.0f);
	_update_local_exposure();
}

float CameraAttributes::get_local_exposure_middle_gray_bias() const {
	return local_exposure_middle_gray_bias;
}

void CameraAttributes::set_auto_exposure_enabled(bool p_enabled) {
	auto_exposure_enabled = p_enabled;
	_update_auto_exposure();
	notify_property_list_changed();
}

bool CameraAttributes::is_auto_exposure_enabled() const {
	return auto_exposure_enabled;
}

void CameraAttributes::set_auto_exposure_speed(float p_auto_exposure_speed) {
	auto_exposure_speed = p_auto_exposure_speed;
	_update_auto_exposure();
}

float CameraAttributes::get_auto_exposure_speed() const {
	return auto_exposure_speed;
}

void CameraAttributes::set_auto_exposure_scale(float p_auto_exposure_scale) {
	auto_exposure_scale = p_auto_exposure_scale;
	_update_auto_exposure();
}

float CameraAttributes::get_auto_exposure_scale() const {
	return auto_exposure_scale;
}

void CameraAttributes::set_auto_exposure_use_histogram_metering(bool p_enabled) {
	if (auto_exposure_use_histogram_metering == p_enabled) {
		return;
	}
	auto_exposure_use_histogram_metering = p_enabled;
	RS::get_singleton()->camera_attributes_set_auto_exposure_histogram_metering(camera_attributes, p_enabled);
	notify_property_list_changed();
	emit_changed();
}

bool CameraAttributes::is_auto_exposure_using_histogram_metering() const {
	return auto_exposure_use_histogram_metering;
}

void CameraAttributes::_update_auto_exposure_histogram_profile() {
	const RID curve_rid = auto_exposure_compensation_curve.is_valid() && auto_exposure_compensation_lut.is_valid() ? auto_exposure_compensation_lut->get_rid() : RID();
	RS::get_singleton()->camera_attributes_set_auto_exposure_histogram_profile(camera_attributes,
			auto_exposure_min_ev100, auto_exposure_max_ev100, auto_exposure_compensation_ev, curve_rid);
}

void CameraAttributes::_update_auto_exposure_compensation_lut() {
	if (auto_exposure_compensation_curve.is_valid()) {
		constexpr int samples = 256;
		Ref<Image> lut = Image::create_empty(samples, 1, false, Image::FORMAT_RH);
		for (int index = 0; index < samples; index++) {
			float input_ev = Math::lerp(-10.0f, 20.0f, float(index) / float(samples - 1));
			float output_ev = auto_exposure_compensation_curve->sample(input_ev);
			output_ev = Math::is_finite(output_ev) ? CLAMP(output_ev, -24.0f, 15.0f) : 0.0f;
			lut->set_pixel(index, 0, Color(Math::pow(2.0f, output_ev), 0.0f, 0.0f));
		}
		if (auto_exposure_compensation_lut.is_valid()) {
			auto_exposure_compensation_lut->update(lut);
		} else {
			auto_exposure_compensation_lut = ImageTexture::create_from_image(lut);
		}
	}
	_update_auto_exposure_histogram_profile();
	emit_changed();
}

void CameraAttributes::set_auto_exposure_min_ev100(float p_ev) {
	ERR_FAIL_COND(!Math::is_finite(p_ev));
	auto_exposure_min_ev100 = CLAMP(p_ev, -30.0f, 30.0f);
	_update_auto_exposure_histogram_profile();
	emit_changed();
}

float CameraAttributes::get_auto_exposure_min_ev100() const {
	return auto_exposure_min_ev100;
}

void CameraAttributes::set_auto_exposure_max_ev100(float p_ev) {
	ERR_FAIL_COND(!Math::is_finite(p_ev));
	auto_exposure_max_ev100 = CLAMP(p_ev, -30.0f, 30.0f);
	_update_auto_exposure_histogram_profile();
	emit_changed();
}

float CameraAttributes::get_auto_exposure_max_ev100() const {
	return auto_exposure_max_ev100;
}

void CameraAttributes::set_auto_exposure_compensation_ev(float p_ev) {
	ERR_FAIL_COND(!Math::is_finite(p_ev));
	auto_exposure_compensation_ev = CLAMP(p_ev, -24.0f, 24.0f);
	_update_auto_exposure_histogram_profile();
	emit_changed();
}

float CameraAttributes::get_auto_exposure_compensation_ev() const {
	return auto_exposure_compensation_ev;
}

void CameraAttributes::set_auto_exposure_compensation_curve(const Ref<Curve> &p_curve) {
	if (auto_exposure_compensation_curve == p_curve) {
		return;
	}
	const Callable update_lut = callable_mp(this, &CameraAttributes::_update_auto_exposure_compensation_lut);
	if (auto_exposure_compensation_curve.is_valid()) {
		auto_exposure_compensation_curve->disconnect_changed(update_lut);
	}
	auto_exposure_compensation_curve = p_curve;
	if (auto_exposure_compensation_curve.is_valid()) {
		auto_exposure_compensation_curve->connect_changed(update_lut);
	}
	_update_auto_exposure_compensation_lut();
	if (auto_exposure_compensation_curve.is_null()) {
		auto_exposure_compensation_lut.unref();
	}
}

Ref<Curve> CameraAttributes::get_auto_exposure_compensation_curve() const {
	return auto_exposure_compensation_curve;
}

void CameraAttributes::_update_auto_exposure_ev_adaptation() {
	RS::get_singleton()->camera_attributes_set_auto_exposure_ev_adaptation(
			camera_attributes, auto_exposure_use_ev_adaptation, auto_exposure_bright_scene_speed, auto_exposure_dark_scene_speed);
}

void CameraAttributes::set_auto_exposure_use_ev_adaptation(bool p_enabled) {
	auto_exposure_use_ev_adaptation = p_enabled;
	_update_auto_exposure_ev_adaptation();
	notify_property_list_changed();
	emit_changed();
}

bool CameraAttributes::is_auto_exposure_using_ev_adaptation() const {
	return auto_exposure_use_ev_adaptation;
}

void CameraAttributes::set_auto_exposure_bright_scene_speed(float p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed) || p_speed < 0.0f);
	auto_exposure_bright_scene_speed = p_speed;
	_update_auto_exposure_ev_adaptation();
	emit_changed();
}

float CameraAttributes::get_auto_exposure_bright_scene_speed() const {
	return auto_exposure_bright_scene_speed;
}

void CameraAttributes::set_auto_exposure_dark_scene_speed(float p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed) || p_speed < 0.0f);
	auto_exposure_dark_scene_speed = p_speed;
	_update_auto_exposure_ev_adaptation();
	emit_changed();
}

float CameraAttributes::get_auto_exposure_dark_scene_speed() const {
	return auto_exposure_dark_scene_speed;
}

RID CameraAttributes::get_rid() const {
	return camera_attributes;
}

void CameraAttributes::_validate_property(PropertyInfo &p_property) const {
	if (!Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	if (!GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/use_physical_light_units") && p_property.name == "exposure_sensitivity") {
		p_property.usage = PROPERTY_USAGE_NO_EDITOR | PROPERTY_USAGE_INTERNAL;
		return;
	}

	if (p_property.name.begins_with("auto_exposure_") && p_property.name != "auto_exposure_enabled" && !auto_exposure_enabled) {
		p_property.usage = PROPERTY_USAGE_NO_EDITOR | PROPERTY_USAGE_INTERNAL;
		return;
	}

	if (!local_exposure_enabled && p_property.name.begins_with("local_exposure_") && p_property.name != "local_exposure_enabled") {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
	const bool histogram_only = p_property.name == "auto_exposure_min_ev100" || p_property.name == "auto_exposure_max_ev100" ||
			p_property.name == "auto_exposure_compensation_ev" || p_property.name == "auto_exposure_compensation_curve";
	const bool legacy_only = p_property.name == "auto_exposure_speed" || p_property.name == "auto_exposure_scale" ||
			p_property.name == "auto_exposure_use_ev_adaptation" || p_property.name == "auto_exposure_min_sensitivity" ||
			p_property.name == "auto_exposure_max_sensitivity" || p_property.name == "auto_exposure_min_exposure_value" ||
			p_property.name == "auto_exposure_max_exposure_value";
	if ((histogram_only && !auto_exposure_use_histogram_metering) || (legacy_only && auto_exposure_use_histogram_metering)) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
	if (!auto_exposure_use_histogram_metering && !auto_exposure_use_ev_adaptation && (p_property.name == "auto_exposure_bright_scene_speed" || p_property.name == "auto_exposure_dark_scene_speed")) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void CameraAttributes::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_exposure_multiplier", "multiplier"), &CameraAttributes::set_exposure_multiplier);
	ClassDB::bind_method(D_METHOD("get_exposure_multiplier"), &CameraAttributes::get_exposure_multiplier);
	ClassDB::bind_method(D_METHOD("set_exposure_sensitivity", "sensitivity"), &CameraAttributes::set_exposure_sensitivity);
	ClassDB::bind_method(D_METHOD("get_exposure_sensitivity"), &CameraAttributes::get_exposure_sensitivity);

	ClassDB::bind_method(D_METHOD("set_local_exposure_enabled", "enabled"), &CameraAttributes::set_local_exposure_enabled);
	ClassDB::bind_method(D_METHOD("is_local_exposure_enabled"), &CameraAttributes::is_local_exposure_enabled);
	ClassDB::bind_method(D_METHOD("set_local_exposure_highlight_contrast", "contrast"), &CameraAttributes::set_local_exposure_highlight_contrast);
	ClassDB::bind_method(D_METHOD("get_local_exposure_highlight_contrast"), &CameraAttributes::get_local_exposure_highlight_contrast);
	ClassDB::bind_method(D_METHOD("set_local_exposure_shadow_contrast", "contrast"), &CameraAttributes::set_local_exposure_shadow_contrast);
	ClassDB::bind_method(D_METHOD("get_local_exposure_shadow_contrast"), &CameraAttributes::get_local_exposure_shadow_contrast);
	ClassDB::bind_method(D_METHOD("set_local_exposure_middle_gray_bias", "stops"), &CameraAttributes::set_local_exposure_middle_gray_bias);
	ClassDB::bind_method(D_METHOD("get_local_exposure_middle_gray_bias"), &CameraAttributes::get_local_exposure_middle_gray_bias);

	ClassDB::bind_method(D_METHOD("set_auto_exposure_enabled", "enabled"), &CameraAttributes::set_auto_exposure_enabled);
	ClassDB::bind_method(D_METHOD("is_auto_exposure_enabled"), &CameraAttributes::is_auto_exposure_enabled);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_speed", "exposure_speed"), &CameraAttributes::set_auto_exposure_speed);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_speed"), &CameraAttributes::get_auto_exposure_speed);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_scale", "exposure_grey"), &CameraAttributes::set_auto_exposure_scale);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_scale"), &CameraAttributes::get_auto_exposure_scale);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_use_histogram_metering", "enabled"), &CameraAttributes::set_auto_exposure_use_histogram_metering);
	ClassDB::bind_method(D_METHOD("is_auto_exposure_using_histogram_metering"), &CameraAttributes::is_auto_exposure_using_histogram_metering);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_min_ev100", "ev"), &CameraAttributes::set_auto_exposure_min_ev100);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_min_ev100"), &CameraAttributes::get_auto_exposure_min_ev100);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_max_ev100", "ev"), &CameraAttributes::set_auto_exposure_max_ev100);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_max_ev100"), &CameraAttributes::get_auto_exposure_max_ev100);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_compensation_ev", "ev"), &CameraAttributes::set_auto_exposure_compensation_ev);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_compensation_ev"), &CameraAttributes::get_auto_exposure_compensation_ev);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_compensation_curve", "curve"), &CameraAttributes::set_auto_exposure_compensation_curve);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_compensation_curve"), &CameraAttributes::get_auto_exposure_compensation_curve);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_use_ev_adaptation", "enabled"), &CameraAttributes::set_auto_exposure_use_ev_adaptation);
	ClassDB::bind_method(D_METHOD("is_auto_exposure_using_ev_adaptation"), &CameraAttributes::is_auto_exposure_using_ev_adaptation);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_bright_scene_speed", "speed"), &CameraAttributes::set_auto_exposure_bright_scene_speed);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_bright_scene_speed"), &CameraAttributes::get_auto_exposure_bright_scene_speed);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_dark_scene_speed", "speed"), &CameraAttributes::set_auto_exposure_dark_scene_speed);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_dark_scene_speed"), &CameraAttributes::get_auto_exposure_dark_scene_speed);

	ADD_GROUP("Exposure", "exposure_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "exposure_sensitivity", PROPERTY_HINT_RANGE, "0.1,32000.0,0.1,suffix:ISO"), "set_exposure_sensitivity", "get_exposure_sensitivity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "exposure_multiplier", PROPERTY_HINT_RANGE, "0.0,8.0,0.001,or_greater"), "set_exposure_multiplier", "get_exposure_multiplier");

	ADD_GROUP("Local Exposure", "local_exposure_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "local_exposure_enabled", PROPERTY_HINT_GROUP_ENABLE), "set_local_exposure_enabled", "is_local_exposure_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "local_exposure_highlight_contrast", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_local_exposure_highlight_contrast", "get_local_exposure_highlight_contrast");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "local_exposure_shadow_contrast", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_local_exposure_shadow_contrast", "get_local_exposure_shadow_contrast");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "local_exposure_middle_gray_bias", PROPERTY_HINT_RANGE, "-8,8,0.01,suffix:EV"), "set_local_exposure_middle_gray_bias", "get_local_exposure_middle_gray_bias");

	ADD_GROUP("Auto Exposure", "auto_exposure_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_exposure_enabled", PROPERTY_HINT_GROUP_ENABLE), "set_auto_exposure_enabled", "is_auto_exposure_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_scale", PROPERTY_HINT_RANGE, "0.01,64,0.01"), "set_auto_exposure_scale", "get_auto_exposure_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_speed", PROPERTY_HINT_RANGE, "0.01,64,0.01"), "set_auto_exposure_speed", "get_auto_exposure_speed");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_exposure_use_histogram_metering"), "set_auto_exposure_use_histogram_metering", "is_auto_exposure_using_histogram_metering");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_min_ev100", PROPERTY_HINT_RANGE, "-30,30,0.01,suffix:EV100"), "set_auto_exposure_min_ev100", "get_auto_exposure_min_ev100");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_max_ev100", PROPERTY_HINT_RANGE, "-30,30,0.01,suffix:EV100"), "set_auto_exposure_max_ev100", "get_auto_exposure_max_ev100");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_compensation_ev", PROPERTY_HINT_RANGE, "-24,24,0.01,suffix:EV"), "set_auto_exposure_compensation_ev", "get_auto_exposure_compensation_ev");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "auto_exposure_compensation_curve", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_auto_exposure_compensation_curve", "get_auto_exposure_compensation_curve");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_exposure_use_ev_adaptation"), "set_auto_exposure_use_ev_adaptation", "is_auto_exposure_using_ev_adaptation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_bright_scene_speed", PROPERTY_HINT_RANGE, "0,64,0.01,or_greater,suffix:stops/s"), "set_auto_exposure_bright_scene_speed", "get_auto_exposure_bright_scene_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_dark_scene_speed", PROPERTY_HINT_RANGE, "0,64,0.01,or_greater,suffix:stops/s"), "set_auto_exposure_dark_scene_speed", "get_auto_exposure_dark_scene_speed");
}

CameraAttributes::CameraAttributes() {
	camera_attributes = RS::get_singleton()->camera_attributes_create();
}

CameraAttributes::~CameraAttributes() {
	ERR_FAIL_NULL(RenderingServer::get_singleton());
	RS::get_singleton()->free_rid(camera_attributes);
}

//////////////////////////////////////////////////////
/* CameraAttributesPractical */

void CameraAttributesPractical::set_dof_blur_far_enabled(bool p_enabled) {
	dof_blur_far_enabled = p_enabled;
	_update_dof_blur();
	notify_property_list_changed();
}

bool CameraAttributesPractical::is_dof_blur_far_enabled() const {
	return dof_blur_far_enabled;
}

void CameraAttributesPractical::set_dof_blur_far_distance(float p_distance) {
	dof_blur_far_distance = p_distance;
	_update_dof_blur();
}

float CameraAttributesPractical::get_dof_blur_far_distance() const {
	return dof_blur_far_distance;
}

void CameraAttributesPractical::set_dof_blur_far_transition(float p_distance) {
	dof_blur_far_transition = p_distance;
	_update_dof_blur();
}

float CameraAttributesPractical::get_dof_blur_far_transition() const {
	return dof_blur_far_transition;
}

void CameraAttributesPractical::set_dof_blur_near_enabled(bool p_enabled) {
	dof_blur_near_enabled = p_enabled;
	_update_dof_blur();
	notify_property_list_changed();
}

bool CameraAttributesPractical::is_dof_blur_near_enabled() const {
	return dof_blur_near_enabled;
}

void CameraAttributesPractical::set_dof_blur_near_distance(float p_distance) {
	dof_blur_near_distance = p_distance;
	_update_dof_blur();
}

float CameraAttributesPractical::get_dof_blur_near_distance() const {
	return dof_blur_near_distance;
}

void CameraAttributesPractical::set_dof_blur_near_transition(float p_distance) {
	dof_blur_near_transition = p_distance;
	_update_dof_blur();
}

float CameraAttributesPractical::get_dof_blur_near_transition() const {
	return dof_blur_near_transition;
}

void CameraAttributesPractical::set_dof_blur_amount(float p_amount) {
	dof_blur_amount = p_amount;
	_update_dof_blur();
}

float CameraAttributesPractical::get_dof_blur_amount() const {
	return dof_blur_amount;
}

void CameraAttributesPractical::_update_dof_blur() {
	RS::get_singleton()->camera_attributes_set_dof_blur(
			get_rid(),
			dof_blur_far_enabled,
			dof_blur_far_distance,
			dof_blur_far_transition,
			dof_blur_near_enabled,
			dof_blur_near_distance,
			dof_blur_near_transition,
			dof_blur_amount);
}

float CameraAttributesPractical::calculate_exposure_normalization() const {
	return exposure_sensitivity / 3072007.0; // Matches exposure normalization for default CameraAttributesPhysical at ISO 100.
}

void CameraAttributesPractical::set_auto_exposure_min_sensitivity(float p_min) {
	auto_exposure_min = p_min;
	_update_auto_exposure();
}

float CameraAttributesPractical::get_auto_exposure_min_sensitivity() const {
	return auto_exposure_min;
}

void CameraAttributesPractical::set_auto_exposure_max_sensitivity(float p_max) {
	auto_exposure_max = p_max;
	_update_auto_exposure();
}

float CameraAttributesPractical::get_auto_exposure_max_sensitivity() const {
	return auto_exposure_max;
}

void CameraAttributesPractical::_update_auto_exposure() {
	RS::get_singleton()->camera_attributes_set_auto_exposure(
			get_rid(),
			auto_exposure_enabled,
			auto_exposure_min * ((12.5 / 100.0) / exposure_sensitivity), // Convert from Sensitivity to Luminance
			auto_exposure_max * ((12.5 / 100.0) / exposure_sensitivity), // Convert from Sensitivity to Luminance
			auto_exposure_speed,
			auto_exposure_scale);
	emit_changed();
}

void CameraAttributesPractical::_validate_property(PropertyInfo &p_property) const {
	if (!Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	if ((p_property.name != "dof_blur_far_enabled" && !dof_blur_far_enabled && p_property.name.begins_with("dof_blur_far_")) ||
			(p_property.name != "dof_blur_near_enabled" && !dof_blur_near_enabled && p_property.name.begins_with("dof_blur_near_"))) {
		p_property.usage = PROPERTY_USAGE_NO_EDITOR;
	}
}

void CameraAttributesPractical::_bind_methods() {
	// DOF blur

	ClassDB::bind_method(D_METHOD("set_dof_blur_far_enabled", "enabled"), &CameraAttributesPractical::set_dof_blur_far_enabled);
	ClassDB::bind_method(D_METHOD("is_dof_blur_far_enabled"), &CameraAttributesPractical::is_dof_blur_far_enabled);
	ClassDB::bind_method(D_METHOD("set_dof_blur_far_distance", "distance"), &CameraAttributesPractical::set_dof_blur_far_distance);
	ClassDB::bind_method(D_METHOD("get_dof_blur_far_distance"), &CameraAttributesPractical::get_dof_blur_far_distance);
	ClassDB::bind_method(D_METHOD("set_dof_blur_far_transition", "distance"), &CameraAttributesPractical::set_dof_blur_far_transition);
	ClassDB::bind_method(D_METHOD("get_dof_blur_far_transition"), &CameraAttributesPractical::get_dof_blur_far_transition);

	ClassDB::bind_method(D_METHOD("set_dof_blur_near_enabled", "enabled"), &CameraAttributesPractical::set_dof_blur_near_enabled);
	ClassDB::bind_method(D_METHOD("is_dof_blur_near_enabled"), &CameraAttributesPractical::is_dof_blur_near_enabled);
	ClassDB::bind_method(D_METHOD("set_dof_blur_near_distance", "distance"), &CameraAttributesPractical::set_dof_blur_near_distance);
	ClassDB::bind_method(D_METHOD("get_dof_blur_near_distance"), &CameraAttributesPractical::get_dof_blur_near_distance);
	ClassDB::bind_method(D_METHOD("set_dof_blur_near_transition", "distance"), &CameraAttributesPractical::set_dof_blur_near_transition);
	ClassDB::bind_method(D_METHOD("get_dof_blur_near_transition"), &CameraAttributesPractical::get_dof_blur_near_transition);
	ClassDB::bind_method(D_METHOD("set_dof_blur_amount", "amount"), &CameraAttributesPractical::set_dof_blur_amount);
	ClassDB::bind_method(D_METHOD("get_dof_blur_amount"), &CameraAttributesPractical::get_dof_blur_amount);

	ClassDB::bind_method(D_METHOD("set_auto_exposure_max_sensitivity", "max_sensitivity"), &CameraAttributesPractical::set_auto_exposure_max_sensitivity);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_max_sensitivity"), &CameraAttributesPractical::get_auto_exposure_max_sensitivity);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_min_sensitivity", "min_sensitivity"), &CameraAttributesPractical::set_auto_exposure_min_sensitivity);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_min_sensitivity"), &CameraAttributesPractical::get_auto_exposure_min_sensitivity);

	ADD_GROUP("DOF Blur", "dof_blur_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "dof_blur_far_enabled"), "set_dof_blur_far_enabled", "is_dof_blur_far_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_blur_far_distance", PROPERTY_HINT_RANGE, "0.01,8192,0.01,exp,suffix:m"), "set_dof_blur_far_distance", "get_dof_blur_far_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_blur_far_transition", PROPERTY_HINT_RANGE, "-1,8192,0.01"), "set_dof_blur_far_transition", "get_dof_blur_far_transition");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "dof_blur_near_enabled"), "set_dof_blur_near_enabled", "is_dof_blur_near_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_blur_near_distance", PROPERTY_HINT_RANGE, "0.01,8192,0.01,exp,suffix:m"), "set_dof_blur_near_distance", "get_dof_blur_near_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_blur_near_transition", PROPERTY_HINT_RANGE, "-1,8192,0.01"), "set_dof_blur_near_transition", "get_dof_blur_near_transition");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_blur_amount", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_dof_blur_amount", "get_dof_blur_amount");

	ADD_GROUP("Auto Exposure", "auto_exposure_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_min_sensitivity", PROPERTY_HINT_RANGE, "0,1600,0.01,or_greater,suffic:ISO"), "set_auto_exposure_min_sensitivity", "get_auto_exposure_min_sensitivity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_max_sensitivity", PROPERTY_HINT_RANGE, "0,64000,0.1,or_greater,suffic:ISO"), "set_auto_exposure_max_sensitivity", "get_auto_exposure_max_sensitivity");
}

CameraAttributesPractical::CameraAttributesPractical() {
	_update_dof_blur();
	_update_exposure();
	set_auto_exposure_min_sensitivity(0.0);
	set_auto_exposure_max_sensitivity(800.0);
	notify_property_list_changed();
}

CameraAttributesPractical::~CameraAttributesPractical() {
}

//////////////////////////////////////////////////////
/* CameraAttributesPhysical */

void CameraAttributesPhysical::set_aperture(float p_aperture) {
	exposure_aperture = p_aperture;
	_update_exposure();
	_update_frustum();
}

float CameraAttributesPhysical::get_aperture() const {
	return exposure_aperture;
}

void CameraAttributesPhysical::set_shutter_speed(float p_shutter_speed) {
	exposure_shutter_speed = p_shutter_speed;
	_update_exposure();
}

float CameraAttributesPhysical::get_shutter_speed() const {
	return exposure_shutter_speed;
}

void CameraAttributesPhysical::set_focal_length(float p_focal_length) {
	frustum_focal_length = p_focal_length;
	_update_frustum();
	emit_changed();
}

float CameraAttributesPhysical::get_focal_length() const {
	return frustum_focal_length;
}

void CameraAttributesPhysical::set_focus_distance(float p_focus_distance) {
	frustum_focus_distance = p_focus_distance;
	_update_frustum();
}

float CameraAttributesPhysical::get_focus_distance() const {
	return frustum_focus_distance;
}

void CameraAttributesPhysical::set_near(real_t p_near) {
	frustum_near = p_near;
	_update_frustum();
	emit_changed();
}

real_t CameraAttributesPhysical::get_near() const {
	return frustum_near;
}

void CameraAttributesPhysical::set_far(real_t p_far) {
	frustum_far = p_far;
	_update_frustum();
	emit_changed();
}

real_t CameraAttributesPhysical::get_far() const {
	return frustum_far;
}

real_t CameraAttributesPhysical::get_fov() const {
	return frustum_fov;
}

void CameraAttributesPhysical::_update_frustum() {
	//https://en.wikipedia.org/wiki/Circle_of_confusion#Circle_of_confusion_diameter_limit_based_on_d/1500
	Vector2i sensor_size = Vector2i(36, 24); // Matches high-end DSLR, could be made variable if there is demand.
	float CoC = sensor_size.length() / 1500.0;

	frustum_fov = Math::rad_to_deg(2 * std::atan(sensor_size.height / (2 * frustum_focal_length)));

	// Based on https://en.wikipedia.org/wiki/Depth_of_field.
	float u = MAX(frustum_focus_distance * 1000.0, frustum_focal_length + 1.0); // Focus distance expressed in mm and clamped to at least 1 mm away from lens.
	float hyperfocal_length = frustum_focal_length + ((frustum_focal_length * frustum_focal_length) / (exposure_aperture * CoC));

	// This computes the start and end of the depth of field. Anything between these two points has a Circle of Confusino so small
	// that it is not picked up by the camera sensors.
	// To be properly physically-based, we would run the DoF shader at all depths. To be efficient, we are only running it where the CoC
	// will be visible, this introduces some value shifts in the near field that we have to compensate for below.
	float depth_near = ((hyperfocal_length * u) / (hyperfocal_length + (u - frustum_focal_length))) / 1000.0; // In meters.
	float depth_far = ((hyperfocal_length * u) / (hyperfocal_length - (u - frustum_focal_length))) / 1000.0; // In meters.
	float scale = (frustum_focal_length / (u - frustum_focal_length)) * (frustum_focal_length / exposure_aperture);

	bool use_far = (depth_far < frustum_far) && (depth_far > 0.0);
	bool use_near = depth_near > frustum_near;
#ifdef DEBUG_ENABLED
	if (OS::get_singleton()->get_current_rendering_method() == "gl_compatibility") {
		// Force disable DoF in editor builds to suppress warnings.
		use_far = false;
		use_near = false;
	}
#endif
	RS::get_singleton()->camera_attributes_set_dof_blur(
			get_rid(),
			use_far,
			u / 1000.0, // Focus distance clampd to focal length expressed in meters.
			-1.0, // Negative to tell Bokeh effect to use physically-based scaling.
			use_near,
			u / 1000.0,
			-1.0,
			scale / 5.0); // Arbitrary scaling to get close to how much blur there should be.
}

float CameraAttributesPhysical::calculate_exposure_normalization() const {
	const float e = (exposure_aperture * exposure_aperture) * exposure_shutter_speed * (100.0 / exposure_sensitivity);
	return 1.0 / (e * 1.2);
}

void CameraAttributesPhysical::set_auto_exposure_min_exposure_value(float p_min) {
	auto_exposure_min = p_min;
	_update_auto_exposure();
}

float CameraAttributesPhysical::get_auto_exposure_min_exposure_value() const {
	return auto_exposure_min;
}

void CameraAttributesPhysical::set_auto_exposure_max_exposure_value(float p_max) {
	auto_exposure_max = p_max;
	_update_auto_exposure();
}

float CameraAttributesPhysical::get_auto_exposure_max_exposure_value() const {
	return auto_exposure_max;
}

void CameraAttributesPhysical::_update_auto_exposure() {
	RS::get_singleton()->camera_attributes_set_auto_exposure(
			get_rid(),
			auto_exposure_enabled,
			std::pow(2.0, auto_exposure_min) * (12.5 / exposure_sensitivity), // Convert from EV100 to Luminance
			std::pow(2.0, auto_exposure_max) * (12.5 / exposure_sensitivity), // Convert from EV100 to Luminance
			auto_exposure_speed,
			auto_exposure_scale);
	emit_changed();
}

void CameraAttributesPhysical::_validate_property(PropertyInfo &property) const {
	if (!Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	if (!GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/use_physical_light_units") && (property.name == "exposure_aperture" || property.name == "exposure_shutter_speed")) {
		property.usage = PROPERTY_USAGE_NO_EDITOR | PROPERTY_USAGE_INTERNAL;
	}
}

void CameraAttributesPhysical::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_aperture", "aperture"), &CameraAttributesPhysical::set_aperture);
	ClassDB::bind_method(D_METHOD("get_aperture"), &CameraAttributesPhysical::get_aperture);
	ClassDB::bind_method(D_METHOD("set_shutter_speed", "shutter_speed"), &CameraAttributesPhysical::set_shutter_speed);
	ClassDB::bind_method(D_METHOD("get_shutter_speed"), &CameraAttributesPhysical::get_shutter_speed);

	ClassDB::bind_method(D_METHOD("set_focal_length", "focal_length"), &CameraAttributesPhysical::set_focal_length);
	ClassDB::bind_method(D_METHOD("get_focal_length"), &CameraAttributesPhysical::get_focal_length);
	ClassDB::bind_method(D_METHOD("set_focus_distance", "focus_distance"), &CameraAttributesPhysical::set_focus_distance);
	ClassDB::bind_method(D_METHOD("get_focus_distance"), &CameraAttributesPhysical::get_focus_distance);
	ClassDB::bind_method(D_METHOD("set_near", "near"), &CameraAttributesPhysical::set_near);
	ClassDB::bind_method(D_METHOD("get_near"), &CameraAttributesPhysical::get_near);
	ClassDB::bind_method(D_METHOD("set_far", "far"), &CameraAttributesPhysical::set_far);
	ClassDB::bind_method(D_METHOD("get_far"), &CameraAttributesPhysical::get_far);
	ClassDB::bind_method(D_METHOD("get_fov"), &CameraAttributesPhysical::get_fov);

	ClassDB::bind_method(D_METHOD("set_auto_exposure_max_exposure_value", "exposure_value_max"), &CameraAttributesPhysical::set_auto_exposure_max_exposure_value);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_max_exposure_value"), &CameraAttributesPhysical::get_auto_exposure_max_exposure_value);
	ClassDB::bind_method(D_METHOD("set_auto_exposure_min_exposure_value", "exposure_value_min"), &CameraAttributesPhysical::set_auto_exposure_min_exposure_value);
	ClassDB::bind_method(D_METHOD("get_auto_exposure_min_exposure_value"), &CameraAttributesPhysical::get_auto_exposure_min_exposure_value);

	ADD_GROUP("Frustum", "frustum_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frustum_focus_distance", PROPERTY_HINT_RANGE, "0.01,4000.0,0.01,suffix:m"), "set_focus_distance", "get_focus_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frustum_focal_length", PROPERTY_HINT_RANGE, "1.0,800.0,0.01,exp,suffix:mm"), "set_focal_length", "get_focal_length");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frustum_near", PROPERTY_HINT_RANGE, "0.001,10,0.001,or_greater,exp,suffix:m"), "set_near", "get_near");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frustum_far", PROPERTY_HINT_RANGE, "0.01,4000,0.01,or_greater,exp,suffix:m"), "set_far", "get_far");

	ADD_GROUP("Exposure", "exposure_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "exposure_aperture", PROPERTY_HINT_RANGE, "0.5,64.0,0.01,exp,suffix:f-stop"), "set_aperture", "get_aperture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "exposure_shutter_speed", PROPERTY_HINT_RANGE, "0.1,8000.0,0.001,suffix:1/s"), "set_shutter_speed", "get_shutter_speed");

	ADD_GROUP("Auto Exposure", "auto_exposure_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_min_exposure_value", PROPERTY_HINT_RANGE, "-16.0,16.0,0.01,or_greater,suffix:EV100"), "set_auto_exposure_min_exposure_value", "get_auto_exposure_min_exposure_value");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_exposure_max_exposure_value", PROPERTY_HINT_RANGE, "-16.0,16.0,0.01,or_greater,suffix:EV100"), "set_auto_exposure_max_exposure_value", "get_auto_exposure_max_exposure_value");
}

CameraAttributesPhysical::CameraAttributesPhysical() {
	_update_exposure();
	_update_frustum();
	set_auto_exposure_min_exposure_value(-8);
	set_auto_exposure_max_exposure_value(10); // Use a wide range by default to feel more like a real camera.
	notify_property_list_changed();
}

CameraAttributesPhysical::~CameraAttributesPhysical() {
}
