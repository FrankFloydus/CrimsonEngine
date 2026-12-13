#include "crimson_foliage_attachment.h"

#include "scene/3d/mesh_instance_3d.h"

FoliageAttachment::FoliageAttachment() {
	set_disable_scale(true);
	set_notify_transform(true);
}

void FoliageAttachment::sync(MeshInstance3D &p_receiver, const Dictionary &p_chunks, real_t p_chunk_size, const TypedArray<FoliageType> &p_types, const Dictionary &p_transforms, bool p_force_update) {
	ERR_FAIL_COND(get_parent() && get_parent() != &p_receiver);
	ERR_FAIL_COND(p_chunk_size <= 0 || !Math::is_finite(p_chunk_size));
	chunks = p_chunks;
	authored_transforms = p_transforms;
	chunk_size = p_chunk_size;
	types = p_types;
	_synchronize(true, p_force_update);
}

void FoliageAttachment::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_WORLD:
			_synchronize(true);
			break;
		case NOTIFICATION_TRANSFORM_CHANGED:
			_synchronize(false);
			break;
		case NOTIFICATION_EXIT_WORLD:
			_clear_render_state();
			break;
	}
}

void FoliageAttachment::_clear_render_state() {
	renderer.clear();
	chunk_cache.clear();
	has_render_frame = false;
}

void FoliageAttachment::_synchronize(bool p_placements_changed, bool p_force_update) {
	const MeshInstance3D *receiver = Object::cast_to<MeshInstance3D>(get_parent());
	if (!is_inside_world() || !receiver) {
		return;
	}
	if (chunks.is_empty()) {
		_clear_render_state();
		return;
	}

	const Basis receiver_basis = receiver->get_global_transform().basis;
	const real_t determinant = receiver_basis.determinant();
	if (!receiver_basis.is_finite() || !Math::is_finite(determinant) || determinant == 0) {
		_clear_render_state();
		return;
	}
	const Basis inverse_receiver_basis = receiver_basis.inverse();
	if (!inverse_receiver_basis.is_finite()) {
		_clear_render_state();
		return;
	}

	// Use world up and meter-sized instances even on a rotated or stretched
	// receiver. Local anchors and normals still follow the receiver's full pose.
	if (get_basis() != inverse_receiver_basis) {
		set_basis(inverse_receiver_basis);
	}
	const Transform3D attachment_transform = get_global_transform();
	const Basis conversion = attachment_transform.basis.transposed() * receiver_basis;
	if (!attachment_transform.is_finite() || !conversion.is_finite() || conversion.determinant() == 0) {
		_clear_render_state();
		return;
	}
	const bool basis_changed = !has_render_frame || !conversion.is_equal_approx(receiver_to_attachment);
	const bool pose_changed = !has_render_frame || rendered_transform != attachment_transform;
	if (basis_changed) {
		receiver_to_attachment = conversion;
	}
	has_render_frame = true;
	rendered_transform = attachment_transform;
	if (pose_changed) {
		renderer.update_transform(*this);
	}
	if (!p_placements_changed && !p_force_update && !basis_changed) {
		return;
	}

	for (auto it = chunk_cache.begin(); it != chunk_cache.end();) {
		const auto previous = it;
		++it;
		if (!chunks.has(previous->key)) {
			renderer.sync_chunk(*this, previous->key, chunk_size, Dictionary(), types, authored_transforms);
			chunk_cache.remove(previous);
		}
	}
	const bool identity_frame = receiver_to_attachment == Basis();
	const Basis normal_basis = receiver_to_attachment.inverse().transposed();
	for (const KeyValue<Variant, Variant> &entry : chunks) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Vector2i key = entry.key;
		const Dictionary buckets = entry.value;
		ChunkCache &cache = chunk_cache[key];
		if (identity_frame) {
			if (basis_changed && !cache.source.is_empty()) {
				cache = {};
			}
			renderer.sync_chunk(*this, key, chunk_size, buckets, types, authored_transforms, p_force_update);
		} else {
			renderer.sync_chunk(*this, key, chunk_size, _convert_chunk(cache, buckets, normal_basis, basis_changed), types, authored_transforms, p_force_update, receiver_to_attachment);
		}
	}
}

Dictionary FoliageAttachment::_convert_chunk(ChunkCache &r_cache, const Dictionary &p_buckets, const Basis &p_normal_basis, bool p_basis_changed) {
	constexpr int STRIDE = CrimsonFoliageRenderer::PLACEMENT_STRIDE;
	Dictionary converted;
	for (const KeyValue<Variant, Variant> &entry : p_buckets) {
		if (entry.value.get_type() != Variant::PACKED_VECTOR3_ARRAY) {
			continue;
		}
		const PackedVector3Array source = entry.value;
		if (source.is_empty() || source.size() % STRIDE != 0) {
			continue;
		}
		if (!p_basis_changed) {
			const PackedVector3Array previous = r_cache.source.get(entry.key, PackedVector3Array());
			const Variant *previous_converted = r_cache.converted.getptr(entry.key);
			if (previous_converted && source.size() == previous.size() && source.ptr() == previous.ptr()) {
				converted[entry.key] = *previous_converted;
				continue;
			}
		}
		PackedVector3Array output;
		ERR_CONTINUE(output.resize(source.size()) != OK);
		const Vector3 *src = source.ptr();
		Vector3 *dst = output.ptrw();
		for (int i = 0; i < source.size(); i += STRIDE) {
			dst[i] = receiver_to_attachment.xform(src[i]);
			dst[i + 1] = p_normal_basis.xform(src[i + 1]).normalized();
			dst[i + 2] = src[i + 2];
		}
		converted[entry.key] = output;
	}
	// The dictionaries are separate snapshots. The packed vectors inside them are
	// copy-on-write, so unchanged types can retain their converted upload buffers.
	r_cache.source = p_buckets.duplicate();
	r_cache.converted = converted;
	return converted;
}
