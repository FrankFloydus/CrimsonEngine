#include "crimson_terrain_navigation.h"

#if defined(TOOLS_ENABLED) && !defined(NAVIGATION_3D_DISABLED)

#include "crimson_terrain.h"
#include "streaming_world.h"

#include "core/io/file_access.h"
#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/3d/navigation_mesh_source_geometry_data_3d.h"
#include "scene/resources/navigation_mesh.h"
#include "scene/resources/packed_scene.h"
#include "servers/navigation_3d/navigation_server_3d.h"

namespace {
RID terrain_navigation_parser;
NavigationServer3D *navigation_parser_owner = nullptr;

void parse_terrain_navigation(const Ref<NavigationMesh> &p_navigation_mesh, Ref<NavigationMeshSourceGeometryData3D> p_source_geometry, Node *p_node) {
	const Terrain *terrain = Object::cast_to<Terrain>(p_node);
	if (!terrain || !terrain->has_terrain() ||
			p_navigation_mesh->get_parsed_geometry_type() == NavigationMesh::PARSED_GEOMETRY_MESH_INSTANCES) {
		return;
	}

	const real_t cell_size = terrain->get_cell_size();
	const Rect2i terrain_cells(Vector2i(), terrain->get_cell_count());
	Rect2i cells = terrain_cells;
	Transform3D world_from_grid = terrain->get_global_transform();
	Vector3 cell_scale = Vector3(1, 1, 1);
	if (const StreamingWorld *world = Object::cast_to<StreamingWorld>(terrain->get_parent())) {
		world_from_grid = world->get_global_transform();
		cell_scale.y = terrain->get_scale().y;
	}

	AABB bounds = p_navigation_mesh->get_filter_baking_aabb();
	if (bounds.has_volume()) {
		bounds.position += p_navigation_mesh->get_filter_baking_aabb_offset();
		const Transform3D nav_from_grid = p_source_geometry->root_node_transform * world_from_grid;
		const AABB grid_bounds = nav_from_grid.affine_inverse().xform(bounds);
		const Vector3 minimum = grid_bounds.position / cell_size;
		const Vector3 maximum = grid_bounds.get_end() / cell_size;
		const Vector2i start(Math::floor(minimum.x), Math::floor(minimum.z));
		const Vector2i end(Math::ceil(maximum.x), Math::ceil(maximum.z));
		cells = terrain_cells.intersection(Rect2i(start, end - start));
	}

	// Match the runtime collision bake even when the editor only displays a distant preview.
	for (int z = cells.position.y; z < cells.get_end().y; ++z) {
		for (int x = cells.position.x; x < cells.get_end().x; ++x) {
			const String path = terrain->get_cell_scene_path(Vector2i(x, z));
			if (!FileAccess::exists(path)) {
				continue;
			}
			const Ref<PackedScene> scene = ResourceLoader::load(path, "PackedScene");
			if (scene.is_null()) {
				continue;
			}
			Node *cell = scene->instantiate();
			if (!cell) {
				continue;
			}
			const StaticBody3D *body = Object::cast_to<StaticBody3D>(cell->get_node_or_null(NodePath("TerrainBody")));
			if (body && (body->get_collision_layer() & p_navigation_mesh->get_collision_mask())) {
				const CollisionShape3D *collider = Object::cast_to<CollisionShape3D>(body->get_node_or_null(NodePath("TerrainCollision")));
				if (collider && !collider->is_disabled()) {
					const Ref<ConcavePolygonShape3D> shape = collider->get_shape();
					if (shape.is_valid()) {
						const Transform3D grid_from_cell(Basis::from_scale(cell_scale), Vector3(x * cell_size, 0, z * cell_size));
						const Transform3D world_from_shape = world_from_grid * grid_from_cell * body->get_transform() * collider->get_transform();
						p_source_geometry->add_faces(shape->get_faces(), world_from_shape);
					}
				}
			}
			memdelete(cell);
		}
	}
}
} // namespace

void initialize_crimson_terrain_navigation() {
	NavigationServer3D *server = NavigationServer3D::get_singleton();
	ERR_FAIL_NULL(server);
	navigation_parser_owner = server;
	terrain_navigation_parser = server->source_geometry_parser_create();
	server->source_geometry_parser_set_callback(terrain_navigation_parser, callable_mp_static(&parse_terrain_navigation));
}

void uninitialize_crimson_terrain_navigation() {
	NavigationServer3D *server = NavigationServer3D::get_singleton();
	// Native test fixtures replace the singleton with their own temporary server.
	if (server && server == navigation_parser_owner && terrain_navigation_parser.is_valid()) {
		server->free_rid(terrain_navigation_parser);
	}
	navigation_parser_owner = nullptr;
	terrain_navigation_parser = RID();
}

#endif
