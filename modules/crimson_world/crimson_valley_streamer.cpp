/**************************************************************************/
/*  crimson_valley_streamer.cpp                                          */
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

#include "crimson_valley_streamer.h"

#include "core/os/memory.h"
#include "scene/3d/node_3d.h"

#include <cstdlib>
#include <utility>

CrimsonValleyStreamer::~CrimsonValleyStreamer() {
	shutdown();
}

void CrimsonValleyStreamer::setup(Node3D *p_terrain_root) {
	ERR_FAIL_NULL(p_terrain_root);
	ERR_FAIL_COND(terrain_root);
	terrain_root = p_terrain_root;
	if (!offsets.is_empty()) {
		return;
	}
	for (int radius = 0; radius <= SCENERY_RADIUS; radius++) {
		for (int z = -radius; z <= radius; z++) {
			for (int x = -radius; x <= radius; x++) {
				if (MAX(std::abs(x), std::abs(z)) == radius) {
					offsets.push_back({ x, z, radius });
				}
			}
		}
	}
}

void CrimsonValleyStreamer::set_destination(int64_t p_cell_x, int64_t p_cell_z) {
	// Finished tasks are still reclaimed, but cannot publish into a new destination.
	destination++;
	center = { p_cell_x, p_cell_z };
	_clear_cells();
}

void CrimsonValleyStreamer::set_origin(int64_t p_cell_x, int64_t p_cell_z) {
	const CellKey next_origin{ p_cell_x, p_cell_z };
	if (origin == next_origin) {
		return;
	}
	origin = next_origin;
	for (KeyValue<CellKey, Cell> &entry : cells) {
		if (entry.value.terrain) {
			Node3D *terrain = entry.value.terrain;
			_position_terrain(terrain, entry.key);
			terrain->force_update_transform();
			// The generated mesh owns its static collision body as a direct child.
			for (int i = 0; i < terrain->get_child_count(); i++) {
				Node3D *child = Object::cast_to<Node3D>(terrain->get_child(i));
				if (child) {
					child->force_update_transform();
				}
			}
			terrain->reset_physics_interpolation();
		}
	}
}

void CrimsonValleyStreamer::update(int64_t p_cell_x, int64_t p_cell_z) {
	ERR_FAIL_NULL(terrain_root);
	center = { p_cell_x, p_cell_z };
	_collect_completed();
	_retire_distant();
	_commit_ready();
	_schedule();
}

void CrimsonValleyStreamer::shutdown() {
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	for (Request *request : requests) {
		if (pool) {
			pool->wait_for_task_completion(request->task);
		}
		memdelete(request);
	}
	requests.clear();
	_clear_cells();
	terrain_root = nullptr;
}

void CrimsonValleyStreamer::_prepare_on_worker(void *p_userdata) {
	Request *request = static_cast<Request *>(p_userdata);
	const int segments = request->detailed ? DETAIL_SEGMENTS : COARSE_SEGMENTS;
	request->data = CrimsonValleyGeometry::generate_terrain(request->key.x, request->key.z, segments);
}

bool CrimsonValleyStreamer::_inside_window(const CellKey &p_key, int p_radius) const {
	return std::abs(p_key.x - center.x) <= p_radius && std::abs(p_key.z - center.z) <= p_radius;
}

void CrimsonValleyStreamer::_request(const CellKey &p_key, bool p_detailed, bool p_high_priority) {
	Cell &cell = cells[p_key];
	bool &pending = p_detailed ? cell.detailed_pending : cell.coarse_pending;
	const auto &prepared = p_detailed ? cell.detailed_data : cell.coarse_data;
	if (pending || !prepared.vertices.is_empty() || (cell.terrain && cell.collision == p_detailed)) {
		return;
	}
	Request *request = memnew(Request);
	request->key = p_key;
	request->destination = destination;
	request->detailed = p_detailed;
	pending = true;
	request->task = WorkerThreadPool::get_singleton()->add_native_task(_prepare_on_worker, request, p_high_priority, "Crimson valley terrain");
	requests.push_back(request);
}

void CrimsonValleyStreamer::_collect_completed() {
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	for (uint32_t i = 0; i < requests.size();) {
		Request *request = requests[i];
		if (!pool->is_task_completed(request->task)) {
			i++;
			continue;
		}
		const Error error = pool->wait_for_task_completion(request->task);
		if (request->destination == destination) {
			Cell *cell = cells.getptr(request->key);
			if (cell) {
				const int radius = request->detailed ? PREFETCH_RADIUS : SCENERY_RADIUS;
				if (error == OK && _inside_window(request->key, radius)) {
					auto &prepared = request->detailed ? cell->detailed_data : cell->coarse_data;
					prepared = std::move(request->data);
				}
				(request->detailed ? cell->detailed_pending : cell->coarse_pending) = false;
			}
		}
		requests.remove_at_unordered(i);
		memdelete(request);
	}
}

void CrimsonValleyStreamer::_schedule() {
	// Reserve one job slot for the scenery once near requests have been issued.
	for (const Offset &offset : offsets) {
		if (offset.radius > PREFETCH_RADIUS || requests.size() >= MAX_PENDING_TASKS) {
			break;
		}
		if (offset.radius == PREFETCH_RADIUS && requests.size() >= MAX_PENDING_TASKS - 1) {
			break;
		}
		_request({ center.x + offset.x, center.z + offset.z }, true, offset.radius <= NEAR_RADIUS);
	}
	for (const Offset &offset : offsets) {
		if (requests.size() >= MAX_PENDING_TASKS) {
			break;
		}
		if (offset.radius > NEAR_RADIUS) {
			_request({ center.x + offset.x, center.z + offset.z }, false, false);
		}
	}
}

void CrimsonValleyStreamer::_position_terrain(Node3D *p_terrain, const CellKey &p_key) const {
	const double x = (p_key.x - origin.x) * CrimsonValleyGeometry::CELL_SIZE;
	const double z = (p_key.z - origin.z) * CrimsonValleyGeometry::CELL_SIZE;
	p_terrain->set_position(Vector3(real_t(x), 0, real_t(z)));
}

void CrimsonValleyStreamer::_remove_terrain(Cell &r_cell) {
	if (!r_cell.terrain) {
		return;
	}
	if (r_cell.collision) {
		live_count--;
		unload_count++;
	}
	r_cell.terrain->queue_free();
	terrain_root->remove_child(r_cell.terrain);
	r_cell.terrain = nullptr;
	r_cell.collision = false;
}

void CrimsonValleyStreamer::_replace_terrain(Cell &r_cell, const CellKey &p_key, bool p_collision) {
	auto &prepared = p_collision ? r_cell.detailed_data : r_cell.coarse_data;
	Node3D *replacement = CrimsonValleyGeometry::instantiate_terrain(prepared, p_collision);
	ERR_FAIL_NULL(replacement);
	_position_terrain(replacement, p_key);

	// Each cell has just one visible terrain representation after a commit.
	_remove_terrain(r_cell);
	terrain_root->add_child(replacement);
	r_cell.terrain = replacement;
	r_cell.collision = p_collision;
	prepared = {};
	if (p_collision) {
		live_count++;
		load_count++;
	}
}

void CrimsonValleyStreamer::_commit_ready() {
	int remaining = COMMITS_PER_TICK;
	for (const Offset &offset : offsets) {
		if (offset.radius > NEAR_RADIUS || remaining == 0) {
			break;
		}
		const CellKey key{ center.x + offset.x, center.z + offset.z };
		Cell *cell = cells.getptr(key);
		if (cell && !cell->collision && !cell->detailed_data.vertices.is_empty()) {
			_replace_terrain(*cell, key, true);
			remaining--;
		}
	}
	for (const Offset &offset : offsets) {
		if (remaining == 0) {
			break;
		}
		if (offset.radius <= NEAR_RADIUS) {
			continue;
		}
		const CellKey key{ center.x + offset.x, center.z + offset.z };
		Cell *cell = cells.getptr(key);
		if (cell && (!cell->terrain || cell->collision) && !cell->coarse_data.vertices.is_empty()) {
			_replace_terrain(*cell, key, false);
			remaining--;
		}
	}
}

void CrimsonValleyStreamer::_retire_distant() {
	int remaining = RETIREMENTS_PER_TICK;
	LocalVector<CellKey> empty;
	for (KeyValue<CellKey, Cell> &entry : cells) {
		Cell &cell = entry.value;
		if (!_inside_window(entry.key, PREFETCH_RADIUS)) {
			cell.detailed_data = {};
		}
		if (_inside_window(entry.key, SCENERY_RADIUS)) {
			continue;
		}
		cell.coarse_data = {};
		if (cell.terrain && remaining > 0) {
			_remove_terrain(cell);
			remaining--;
		}
		if (!cell.terrain && !cell.detailed_pending && !cell.coarse_pending) {
			empty.push_back(entry.key);
		}
	}
	for (const CellKey &key : empty) {
		cells.erase(key);
	}
}

void CrimsonValleyStreamer::_clear_cells() {
	for (KeyValue<CellKey, Cell> &entry : cells) {
		_remove_terrain(entry.value);
	}
	cells.clear();
}

bool CrimsonValleyStreamer::has_collision(int64_t p_cell_x, int64_t p_cell_z) const {
	const Cell *cell = cells.getptr({ p_cell_x, p_cell_z });
	return cell && cell->collision;
}

int CrimsonValleyStreamer::get_cell_state(int64_t p_cell_x, int64_t p_cell_z) const {
	const Cell *cell = cells.getptr({ p_cell_x, p_cell_z });
	if (!cell) {
		return 0;
	}
	if (cell->collision) {
		return 3;
	}
	if (!cell->detailed_data.vertices.is_empty()) {
		return 2;
	}
	if (cell->terrain) {
		return 5;
	}
	if (!cell->coarse_data.vertices.is_empty()) {
		return 2;
	}
	return (cell->detailed_pending || cell->coarse_pending) ? 1 : 0;
}

int CrimsonValleyStreamer::get_ready_count() const {
	int ready = 0;
	for (const KeyValue<CellKey, Cell> &entry : cells) {
		if (!entry.value.detailed_data.vertices.is_empty()) {
			ready++;
		}
	}
	return ready;
}

int CrimsonValleyStreamer::get_coarse_count() const {
	int coarse = 0;
	for (const KeyValue<CellKey, Cell> &entry : cells) {
		if (entry.value.terrain && !entry.value.collision) {
			coarse++;
		}
	}
	return coarse;
}
