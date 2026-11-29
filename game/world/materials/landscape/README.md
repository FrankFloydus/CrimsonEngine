# Landscape materials

Crimson’s library includes 69 original tileable materials based on the palette and surface scale of the stock Skyrim Special Edition landscape texture families.

Choose a `.tres` from this folder in **Terrain → Paint → Add/Replace Terrain Material**, or assign it in the Inspector as an automatic rock, mud, or ground-cover material. The same resource can be applied to a mesh with the appropriate UV scale.

Each preset uses `LegacySpecularMaterial3D`. Its folder contains the albedo, OpenGL tangent-space normal, specular intensity, and shininess textures. Use **Normal Scale** to adjust relief, **Specular Strength** to adjust highlight intensity, and the shininess range to adjust highlight width. The texture scale is the inverse of the repeat distance in metres for terrain. Forward+ reads the specular and shininess maps per pixel. Compatibility uses scalar highlight settings.

The albedos are original ImageGen outputs guided by the listed visual references. Normal, specular, and shininess maps are derived from those albedos using Crimson’s Generate Surface Maps algorithm and remain adjustable. The ice preset in the terrain palette is an opaque surface.

## Caves

| Material | Repeat | Surface reference |
|---|---:|---|
| [Cave Silt And Stone](caves/cave-silt-and-stone/cave-silt-and-stone.tres) | 3.2 m | `textures/landscape/cavebaseground01.dds` |
| [Gritty Mine Earth](caves/gritty-mine-earth/gritty-mine-earth.tres) | 3.2 m | `textures/dungeons/mines/minefloordirt01.dds` |

## Cliffs

| Material | Repeat | Surface reference |
|---|---:|---|
| [Eroded Earth Bank](cliffs/eroded-earth-bank/eroded-earth-bank.tres) | 9 m | `textures/landscape/dirtcliffs/dirtcliffs01.dds` |
| [Jointed Mountain Slab](cliffs/jointed-mountain-slab/jointed-mountain-slab.tres) | 9 m | `textures/landscape/mountains/mountainslab02.dds` |
| [Metamorphic Cliff](cliffs/metamorphic-cliff/metamorphic-cliff.tres) | 9 m | `textures/landscape/mountains/mountainslab01.dds` |

## Fields And Tundra

| Material | Repeat | Surface reference |
|---|---:|---|
| [Compacted Dirt Trail](fields-and-tundra/compacted-dirt-trail/compacted-dirt-trail.tres) | 4.7 m | `textures/landscape/dirtpath01.dds` |
| [Dark Gritty Soil](fields-and-tundra/dark-gritty-soil/dark-gritty-soil.tres) | 4.7 m | `textures/landscape/dirt01.dds` |
| [Dry Meadow Thatch](fields-and-tundra/dry-meadow-thatch/dry-meadow-thatch.tres) | 4.7 m | `textures/landscape/fieldgrass01.dds` |
| [Golden Tundra Shrub](fields-and-tundra/golden-tundra-shrub/golden-tundra-shrub.tres) | 4.7 m | `textures/landscape/tundra02.dds` |
| [Heath Tundra](fields-and-tundra/heath-tundra/heath-tundra.tres) | 4.7 m | `textures/landscape/tundra01.dds` |
| [Meadow Sod](fields-and-tundra/meadow-sod/meadow-sod.tres) | 4.7 m | `textures/landscape/fieldgrass02.dds` |
| [Packed Brown Earth](fields-and-tundra/packed-brown-earth/packed-brown-earth.tres) | 4.7 m | `textures/landscape/dirt02.dds` |
| [Tundra Stony Ground](fields-and-tundra/tundra-stony-ground/tundra-stony-ground.tres) | 4.7 m | `textures/landscape/tundrarocks01.dds` |
| [Worn Field Grass](fields-and-tundra/worn-field-grass/worn-field-grass.tres) | 4.7 m | `textures/landscape/fielddirtgrass01.dds` |

## Forest Floor

| Material | Repeat | Surface reference |
|---|---:|---|
| [Aspen Leaf Litter](forest-floor/aspen-leaf-litter/aspen-leaf-litter.tres) | 2.6 m | `textures/landscape/fallforestleaves01.dds` |
| [Autumn Forest Pebbles](forest-floor/autumn-forest-pebbles/autumn-forest-pebbles.tres) | 3.4 m | `textures/landscape/fallforestrocks01.dds` |
| [Autumn Woodland Turf](forest-floor/autumn-woodland-turf/autumn-woodland-turf.tres) | 3.4 m | `textures/landscape/fallforestgrass01.dds` |
| [Cold Woodland Loam](forest-floor/cold-woodland-loam/cold-woodland-loam.tres) | 3.4 m | `textures/dlc01/landscape/winterforestdirt01.dds` |
| [Dense Conifer Moss](forest-floor/dense-conifer-moss/dense-conifer-moss.tres) | 3.4 m | `textures/landscape/pineforest03.dds` |
| [Frosted Woodland Litter](forest-floor/frosted-woodland-litter/frosted-woodland-litter.tres) | 3.4 m | `textures/dlc01/landscape/winterforestleaves01.dds` |
| [Leaf Strewn Woodland Soil](forest-floor/leaf-strewn-woodland-soil/leaf-strewn-woodland-soil.tres) | 3.4 m | `textures/landscape/fallforestdirt01.dds` |
| [Luminous Grove Earth](forest-floor/luminous-grove-earth/luminous-grove-earth.tres) | 3.4 m | `textures/dlc01/landscape/glowingforestdirt01.dds` |
| [Mossy Conifer Floor](forest-floor/mossy-conifer-floor/mossy-conifer-floor.tres) | 3.4 m | `textures/landscape/pineforest02.dds` |
| [Pine Needle Duff](forest-floor/pine-needle-duff/pine-needle-duff.tres) | 3.4 m | `textures/landscape/pineforest01.dds` |
| [Winter Woodland Litter](forest-floor/winter-woodland-litter/winter-woodland-litter.tres) | 3.4 m | `textures/dlc01/landscape/winterforestleaves02.dds` |

## Otherworld Ground

| Material | Repeat | Surface reference |
|---|---:|---|
| [Ashen Waste Scree](otherworld-ground/ashen-waste-scree/ashen-waste-scree.tres) | 4.6 m | `textures/dlc01/landscape/soulcairnrock01.dds` |
| [Barren Pale Grit](otherworld-ground/barren-pale-grit/barren-pale-grit.tres) | 4.6 m | `textures/dlc01/landscape/soulcairndirt05.dds` |
| [Bleached Waste Earth](otherworld-ground/bleached-waste-earth/bleached-waste-earth.tres) | 4.6 m | `textures/dlc01/landscape/soulcairndirt01.dds` |
| [Dusty Waste Earth](otherworld-ground/dusty-waste-earth/dusty-waste-earth.tres) | 4.6 m | `textures/dlc01/landscape/soulcairndirt03.dds` |
| [Fissured Waste Earth](otherworld-ground/fissured-waste-earth/fissured-waste-earth.tres) | 4.6 m | `textures/dlc01/landscape/soulcairndirt02.dds` |
| [Gray Waste Crust](otherworld-ground/gray-waste-crust/gray-waste-crust.tres) | 4.6 m | `textures/dlc01/landscape/soulcairndirt06.dds` |
| [Weathered Bone Debris](otherworld-ground/weathered-bone-debris/weathered-bone-debris.tres) | 4.6 m | `textures/dlc01/landscape/soulcairnbones01.dds` |

## River And Coast

| Material | Repeat | Surface reference |
|---|---:|---|
| [Coastal Grass And Sand](river-and-coast/coastal-grass-and-sand/coastal-grass-and-sand.tres) | 3.8 m | `textures/landscape/coastbeachgrass01.dds` |
| [Coastal Silt](river-and-coast/coastal-silt/coastal-silt.tres) | 3.8 m | `textures/landscape/coastoceanfloor01.dds` |
| [Dark Shore Sand](river-and-coast/dark-shore-sand/dark-shore-sand.tres) | 3.8 m | `textures/landscape/coastbeach01.dds` |
| [Mossy Riverbed](river-and-coast/mossy-riverbed/mossy-riverbed.tres) | 3.8 m | `textures/landscape/riverbottom.dds` |
| [Rippled Tidal Sand](river-and-coast/rippled-tidal-sand/rippled-tidal-sand.tres) | 3.8 m | `textures/landscape/coastbeach02.dds` |
| [River Rounded Gravel](river-and-coast/river-rounded-gravel/river-rounded-gravel.tres) | 3.8 m | `textures/landscape/riverbededge.dds` |
| [Riverbank Mud](river-and-coast/riverbank-mud/riverbank-mud.tres) | 3.8 m | `textures/landscape/rivermud.dds` |

## Snow And Frozen Marsh

| Material | Repeat | Surface reference |
|---|---:|---|
| [Frost On Stone](snow-and-frozen-marsh/frost-on-stone/frost-on-stone.tres) | 5.4 m | `textures/landscape/snowstone01.dds` |
| [Frozen Marsh Lichen](snow-and-frozen-marsh/frozen-marsh-lichen/frozen-marsh-lichen.tres) | 5.4 m | `textures/landscape/frozenmarshlichen01.dds` |
| [Frozen Marsh Turf](snow-and-frozen-marsh/frozen-marsh-turf/frozen-marsh-turf.tres) | 5.4 m | `textures/landscape/frozenmarshgrass01.dds` |
| [Frozen Peat Bank](snow-and-frozen-marsh/frozen-peat-bank/frozen-peat-bank.tres) | 5.4 m | `textures/landscape/frozenmarshdirtslopes01.dds` |
| [Marsh Surface Ice](snow-and-frozen-marsh/marsh-surface-ice/marsh-surface-ice.tres) | 5.4 m | `textures/landscape/frozenmarshice01.dds` |
| [Patchy Snow Over Grass](snow-and-frozen-marsh/patchy-snow-over-grass/patchy-snow-over-grass.tres) | 5.4 m | `textures/landscape/grasssnow01.dds` |
| [Powder Snow](snow-and-frozen-marsh/powder-snow/powder-snow.tres) | 5.4 m | `textures/landscape/snow01landscape.dds` |
| [Snow Covered Scree](snow-and-frozen-marsh/snow-covered-scree/snow-covered-scree.tres) | 5.4 m | `textures/landscape/snowrocks01.dds` |
| [Thawed Snow Path](snow-and-frozen-marsh/thawed-snow-path/thawed-snow-path.tres) | 5.4 m | `textures/landscape/dirtsnowpath01.dds` |
| [Wind Packed Snow](snow-and-frozen-marsh/wind-packed-snow/wind-packed-snow.tres) | 5.4 m | `textures/landscape/snow02landscape.dds` |

## Stone And Scree

| Material | Repeat | Surface reference |
|---|---:|---|
| [Angular Gray Scree](stone-and-scree/angular-gray-scree/angular-gray-scree.tres) | 6.4 m | `textures/landscape/rocks01.dds` |
| [Dark Highland Moss](stone-and-scree/dark-highland-moss/dark-highland-moss.tres) | 6.4 m | `textures/landscape/reachmoss01.dds` |
| [Gravelly Highland Turf](stone-and-scree/gravelly-highland-turf/gravelly-highland-turf.tres) | 6.4 m | `textures/landscape/reachgrass01.dds` |
| [Highland Soil](stone-and-scree/highland-soil/highland-soil.tres) | 6.4 m | `textures/landscape/reachdirt01.dds` |
| [Moss Covered Stone](stone-and-scree/moss-covered-stone/moss-covered-stone.tres) | 6.4 m | `textures/landscape/reachmossyrocks01.dds` |

## Volcanic And Mineral

| Material | Repeat | Surface reference |
|---|---:|---|
| [Ashland Dry Soil](volcanic-and-mineral/ashland-dry-soil/ashland-dry-soil.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_tundra_03.dds` |
| [Ashland Sparse Turf](volcanic-and-mineral/ashland-sparse-turf/ashland-sparse-turf.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_tundra_02.dds` |
| [Ashland Stony Turf](volcanic-and-mineral/ashland-stony-turf/ashland-stony-turf.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_tundra_04.dds` |
| [Ashland Thatch](volcanic-and-mineral/ashland-thatch/ashland-thatch.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_tundra_01.dds` |
| [Basalt And Ash](volcanic-and-mineral/basalt-and-ash/basalt-and-ash.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_rocks_01_d.dds` |
| [Compacted Volcanic Ash](volcanic-and-mineral/compacted-volcanic-ash/compacted-volcanic-ash.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_05.dds` |
| [Fine Volcanic Ash](volcanic-and-mineral/fine-volcanic-ash/fine-volcanic-ash.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_01.dds` |
| [Patchy Gray Ash](volcanic-and-mineral/patchy-gray-ash/patchy-gray-ash.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_03.dds` |
| [Pitted Volcanic Ground](volcanic-and-mineral/pitted-volcanic-ground/pitted-volcanic-ground.tres) | 5.2 m | `textures/landscape/volcanictundradirt01.dds` |
| [Stony Volcanic Ash](volcanic-and-mineral/stony-volcanic-ash/stony-volcanic-ash.tres) | 5.2 m | `textures/dlc02/landscape/volcanic_ash_04.dds` |
| [Sulfur Mineral Crust](volcanic-and-mineral/sulfur-mineral-crust/sulfur-mineral-crust.tres) | 5.2 m | `textures/landscape/volcanictundraminerals01.dds` |
| [Travertine Mineral Crust](volcanic-and-mineral/travertine-mineral-crust/travertine-mineral-crust.tres) | 5.2 m | `textures/landscape/mineralpoolterrace.dds` |
| [Volcanic Gravel And Lichen](volcanic-and-mineral/volcanic-gravel-and-lichen/volcanic-gravel-and-lichen.tres) | 5.2 m | `textures/landscape/volcanictundragravel01.dds` |
| [Volcanic Talus](volcanic-and-mineral/volcanic-talus/volcanic-talus.tres) | 5.2 m | `textures/landscape/volcanictundrarocks01.dds` |
| [Weathered Volcanic Soil](volcanic-and-mineral/weathered-volcanic-soil/weathered-volcanic-soil.tres) | 5.2 m | `textures/landscape/volcanictundradirt02.dds` |

