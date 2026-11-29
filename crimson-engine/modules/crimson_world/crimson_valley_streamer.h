/**************************************************************************/
/*  crimson_valley_streamer.h                                            */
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

#pragma once

#include "crimson_valley_geometry.h"

#include "core/object/worker_thread_pool.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"

class Node3D;

class CrimsonValleyStreamer {
public:
	static constexpr int NEAR_RADIUS = 2;
	static constexpr int PREFETCH_RADIUS = 3;
	static constexpr int SCENERY_RADIUS = 6;

private:
	static constexpr int DETAIL_SEGMENTS = 24;
	static constexpr int COARSE_SEGMENTS = 4;
	static constexpr int MAX_PENDING_TASKS = 6;
	static constexpr int COMMITS_PER_TICK = 3;
	static constexpr int RETIREMENTS_PER_TICK = 3;

	struct CellKey {
		int64_t x = 0;
		int64_t z = 0;

		bool operator==(const CellKey &p_other) const {
			return x == p_other.x && z == p_other.z;
		}
	};

	struct CellKeyHasher {
		static uint32_t hash(const CellKey &p_key) {
			return hash_fmix32(hash_murmur3_one_64(p_key.z, hash_murmur3_one_64(p_key.x)));
		}
	};

	struct Cell {
		Node3D *terrain = nullptr;
		bool collision = false;
		bool detailed_pending = false;
		bool coarse_pending = false;
		CrimsonValleyGeometry::TerrainData detailed_data;
		CrimsonValleyGeometry::TerrainData coarse_data;
	};

	struct Request {
		CellKey key;
		uint64_t destination = 0;
		bool detailed = false;
		WorkerThreadPool::TaskID task = -1;
		CrimsonValleyGeometry::TerrainData data;
	};

	struct Offset {
		int x;
		int z;
		int radius;
	};

	Node3D *terrain_root = nullptr;
	CellKey center;
	CellKey origin;
	uint64_t destination = 0;
	uint64_t load_count = 0;
	uint64_t unload_count = 0;
	int live_count = 0;

	HashMap<CellKey, Cell, CellKeyHasher> cells;
	LocalVector<Request *> requests;
	LocalVector<Offset> offsets;

	static void _prepare_on_worker(void *p_userdata);
	bool _inside_window(const CellKey &p_key, int p_radius) const;
	void _request(const CellKey &p_key, bool p_detailed, bool p_high_priority);
	void _collect_completed();
	void _schedule();
	void _position_terrain(Node3D *p_terrain, const CellKey &p_key) const;
	void _remove_terrain(Cell &r_cell);
	void _replace_terrain(Cell &r_cell, const CellKey &p_key, bool p_collision);
	void _commit_ready();
	void _retire_distant();
	void _clear_cells();

public:
	CrimsonValleyStreamer() = default;
	CrimsonValleyStreamer(const CrimsonValleyStreamer &) = delete;
	CrimsonValleyStreamer &operator=(const CrimsonValleyStreamer &) = delete;
	~CrimsonValleyStreamer();

	void setup(Node3D *p_terrain_root);
	void set_destination(int64_t p_cell_x, int64_t p_cell_z);
	void set_origin(int64_t p_cell_x, int64_t p_cell_z);
	void update(int64_t p_cell_x, int64_t p_cell_z);
	void shutdown();

	bool has_collision(int64_t p_cell_x, int64_t p_cell_z) const;
	int get_cell_state(int64_t p_cell_x, int64_t p_cell_z) const;
	int get_live_count() const { return live_count; }
	int get_ready_count() const;
	int get_pending_count() const { return requests.size(); }
	int get_coarse_count() const;
	uint64_t get_load_count() const { return load_count; }
	uint64_t get_unload_count() const { return unload_count; }
};
