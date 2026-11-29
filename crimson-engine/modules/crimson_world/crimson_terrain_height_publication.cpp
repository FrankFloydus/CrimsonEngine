#include "crimson_terrain_height_publication.h"

#ifdef TOOLS_ENABLED

#include <cstring>

int CrimsonTerrainHeightPublication::get_components_per_page(int p_quads_per_section, int p_sections_per_component) {
	constexpr int max_texture_side = 512;
	// Stock Landscape uses seven cooked inline mips, with two reserved when
	// determining how many components can share an imported texture.
	constexpr int max_resident_components = 1 << (7 - 2);
	const int slot = (p_quads_per_section + 1) * p_sections_per_component;
	return slot > 0 ? CLAMP(max_texture_side / slot, 1, max_resident_components) : 1;
}

void CrimsonTerrainHeightPublication::configure(Vector2i p_count, int p_quads, int p_per_page, const Rect2i &p_bulk_atlas_cells, const HashSet<Vector2i> &p_independent_cells) {
	clear();
	cell_count = p_count;
	sample_size = p_count * p_quads + Vector2i(1, 1);
	component_quads = p_quads;
	components_per_page = p_per_page;
	bulk_atlas_cells = p_bulk_atlas_cells;
	independent_cells = p_independent_cells;
}

bool CrimsonTerrainHeightPublication::is_configured(Vector2i p_count, int p_quads, int p_per_page, const Rect2i &p_bulk_atlas_cells) const {
	return cell_count == p_count && component_quads == p_quads && components_per_page == p_per_page &&
			bulk_atlas_cells == p_bulk_atlas_cells;
}

void CrimsonTerrainHeightPublication::clear() {
	pages.clear();
	captured_pages.clear();
}

Vector3i CrimsonTerrainHeightPublication::page_for_component(Vector2i p_cell) const {
	if (!bulk_atlas_cells.has_point(p_cell) || independent_cells.has(p_cell)) {
		return Vector3i(p_cell.x, p_cell.y, 1);
	}
	const Vector2i atlas = (p_cell - bulk_atlas_cells.position) / components_per_page;
	return Vector3i(atlas.x, atlas.y, 0);
}

Rect2i CrimsonTerrainHeightPublication::_page_samples(const Vector3i &p_page) const {
	const Vector2i id(p_page.x, p_page.y);
	const Vector2i first = p_page.z == 1 ? id : bulk_atlas_cells.position + id * components_per_page;
	const Vector2i end = p_page.z == 1 ? first + Vector2i(1, 1) :
			(first + Vector2i(components_per_page, components_per_page)).min(bulk_atlas_cells.get_end());
	return Rect2i(first * component_quads, (end - first) * component_quads + Vector2i(1, 1))
			.intersection(Rect2i(Vector2i(), sample_size));
}

Rect2i CrimsonTerrainHeightPublication::_block_samples(const Rect2i &p_page_samples, const Vector2i &p_block) const {
	return p_page_samples.intersection(Rect2i(p_block * BLOCK_SIDE, Vector2i(BLOCK_SIDE, BLOCK_SIDE)));
}

PackedFloat32Array CrimsonTerrainHeightPublication::_copy_block(const PackedFloat32Array &p_heights, const Rect2i &p_bounds) const {
	PackedFloat32Array result;
	ERR_FAIL_COND_V(result.resize(p_bounds.get_area()) != OK, result);
	const float *source = p_heights.ptr() + p_bounds.position.y * sample_size.x + p_bounds.position.x;
	float *destination = result.ptrw();
	const size_t row_bytes = p_bounds.size.x * sizeof(float);
	for (int row = 0; row < p_bounds.size.y; ++row) {
		std::memcpy(destination + row * p_bounds.size.x, source + row * sample_size.x, row_bytes);
	}
	return result;
}

void CrimsonTerrainHeightPublication::_retain_block(Page &r_page, Vector2i p_block, const PackedFloat32Array &p_current) {
	Block &block = r_page.blocks[p_block];
	if (block.pending == 0) {
		block.visible = p_current;
	}
	++block.pending;
}

void CrimsonTerrainHeightPublication::_release_block(Page &r_page, Vector2i p_block) {
	Block *block = r_page.blocks.getptr(p_block);
	DEV_ASSERT(block && block->pending > 0);
	if (--block->pending == 0) {
		r_page.blocks.erase(p_block);
	}
}

void CrimsonTerrainHeightPublication::capture(Vector3i p_page, const Rect2i &p_region, const PackedFloat32Array &p_heights) {
	const Rect2i page_samples = _page_samples(p_page);
	const Rect2i changed = p_region.intersection(page_samples);
	if (!changed.has_area()) {
		return;
	}
	Page &page = pages[p_page];
	const Vector2i first = changed.position / BLOCK_SIDE;
	const Vector2i last = (changed.get_end() - Vector2i(1, 1)) / BLOCK_SIDE;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i block(x, z);
			if (!page.captured.has(block)) {
				const PackedFloat32Array before = _copy_block(p_heights, _block_samples(page_samples, block));
				ERR_FAIL_COND(before.is_empty());
				_retain_block(page, block, before);
				page.captured.insert(block, before);
				captured_pages.insert(p_page);
			}
		}
	}
}

Vector<Ref<IndependentBufferReadback>> CrimsonTerrainHeightPublication::submit(const PackedFloat32Array &p_heights) {
	Vector<Ref<IndependentBufferReadback>> transfers;
	Vector<Vector3i> submitted_pages;
	for (const Vector3i &id : captured_pages) {
		submitted_pages.push_back(id);
	}
	submitted_pages.sort();
	for (const Vector3i &id : submitted_pages) {
		Page &page = pages[id];
		const Rect2i page_samples = _page_samples(id);
		Revision revision;
		Vector<PackedFloat32Array> changed_blocks;
		for (const KeyValue<Vector2i, PackedFloat32Array> &entry : page.captured) {
			const PackedFloat32Array current = _copy_block(p_heights, _block_samples(page_samples, entry.key));
			if (current.is_empty() || entry.value == current) {
				_release_block(page, entry.key);
				continue;
			}
			changed_blocks.push_back(current);
			revision.blocks.push_back(entry.key);
			revision.byte_count += current.size() * sizeof(float);
		}
		page.captured.clear();
		if (changed_blocks.is_empty()) {
			if (page.revisions.is_empty()) {
				pages.erase(id);
			}
			continue;
		}

		PackedByteArray payload;
		if (payload.resize(revision.byte_count) != OK) {
			// No upload means no revision to wait for. Keep the authoritative
			// surface usable and ignore callbacks from the discarded view.
			clear();
			return {};
		}
		uint8_t *destination = payload.ptrw();
		for (const PackedFloat32Array &block : changed_blocks) {
			const size_t bytes = block.size() * sizeof(float);
			std::memcpy(destination, block.ptr(), bytes);
			destination += bytes;
		}
		revision.readback = Ref<IndependentBufferReadback>(memnew(IndependentBufferReadback(payload)));
		transfers.push_back(revision.readback);
		page.revisions.push_back(std::move(revision));
	}
	captured_pages.clear();
	return transfers;
}

Vector<Vector3i> CrimsonTerrainHeightPublication::pending_pages() const {
	Vector<Vector3i> pending;
	for (const KeyValue<Vector3i, Page> &entry : pages) {
		if (!entry.value.revisions.is_empty()) {
			pending.push_back(entry.key);
		}
	}
	pending.sort();
	return pending;
}

bool CrimsonTerrainHeightPublication::has_pending() const {
	for (const KeyValue<Vector3i, Page> &entry : pages) {
		if (!entry.value.revisions.is_empty()) {
			return true;
		}
	}
	return false;
}

Vector<Ref<IndependentBufferReadback>> CrimsonTerrainHeightPublication::pending_readbacks(Vector3i p_page) const {
	Vector<Ref<IndependentBufferReadback>> readbacks;
	const Page *page = pages.getptr(p_page);
	if (!page) {
		return readbacks;
	}
	readbacks.resize(page->revisions.size());
	Ref<IndependentBufferReadback> *destination = readbacks.ptrw();
	for (const Revision &revision : page->revisions) {
		*destination++ = revision.readback;
	}
	return readbacks;
}

void CrimsonTerrainHeightPublication::publish_staged(Vector3i p_page) {
	Page *page = pages.getptr(p_page);
	if (!page) {
		return;
	}

	// Capture the staged prefix before applying any block. A result staged
	// during the CPU copy belongs to the next editor update.
	PackedByteArray staged;
	int completed = page->revisions.size();
	for (const List<Revision>::Element *entry = page->revisions.back(); entry; entry = entry->prev()) {
		if (entry->get().readback->try_read(staged)) {
			break;
		}
		--completed;
	}
	const Rect2i page_samples = _page_samples(p_page);
	for (int i = 0; i < completed; ++i) {
		const Revision &ready = page->revisions.front()->get();
		ERR_FAIL_COND(!ready.readback->try_read(staged));
		ERR_FAIL_COND(ready.byte_count != staged.size());
		const uint8_t *source = staged.ptr();
		for (const Vector2i &id : ready.blocks) {
			Block *block = page->blocks.getptr(id);
			DEV_ASSERT(block && block->pending > 0);
			const int count = _block_samples(page_samples, id).get_area();
			const size_t bytes = count * sizeof(float);
			if (block->pending > 1) {
				std::memcpy(block->visible.ptrw(), source, bytes);
			}
			source += bytes;
			_release_block(*page, id);
		}
		page->revisions.pop_front();
	}
	if (page->revisions.is_empty() && page->captured.is_empty()) {
		pages.erase(p_page);
	}
}

bool CrimsonTerrainHeightPublication::try_read(Vector3i p_page, Vector2i p_sample, float &r_height) const {
	const Page *page = pages.getptr(p_page);
	if (!page) {
		return false;
	}
	const Vector2i block = p_sample / BLOCK_SIDE;
	const Block *source = page->blocks.getptr(block);
	if (!source) {
		return false;
	}
	const Rect2i bounds = _block_samples(_page_samples(p_page), block);
	const Vector2i relative = p_sample - bounds.position;
	r_height = source->visible[relative.y * bounds.size.x + relative.x];
	return true;
}

#endif // TOOLS_ENABLED
