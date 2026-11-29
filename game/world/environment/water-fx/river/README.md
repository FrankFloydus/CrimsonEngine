# River effects

| Asset | Use |
| --- | --- |
| [Spline River](spline-river.tscn) | A river shaped with the standard Path3D viewport tools. |
| [Point-array river](river-starter.tscn) | The earlier CrimsonRiver prefab for levels that edit its point array directly. |
| [Rock contact](rock-contact.tscn) | Surface foam, downstream wake, two airborne spray emitters, and a waterline collider. |
| [Splash drops](../rock-splash.tscn) | The two airborne emitters and their collider, available separately. |
| [Inland River water profile](../../inland_river_water.tres) | Native CrimsonWaterProfile controlling surface colors, refraction, and reflections. |

## Place a river

1. Use **Draw River** in the **Water Tools** dock or instance **Spline River** in your level. Shape its Path3D upstream to downstream and set **Width**, **Control Point Widths**, and **Flow Speed** on its root. Use **Make Unique** on **Water Profile** for per-river material changes.
2. Select a spline river and use **Place Rock Foam** to place the contact at the river's waterline and align it with the current. For a manually placed **Rock Contact**, put its origin at the rock's waterline and rotate its local **+Z** downstream. Set **Rock Size** to the rock's width across the flow and length along it, in metres.
3. Set **Wake Length**, **Flow Speed**, **Contact Opacity**, and **Wake Opacity** on the root. **Surface Offset** moves the foam slightly above the visible water. Under **Airborne Splash**, set the spray's size, opacity, and offset from the upstream edge, or disable it. Use **Editable Children** to access the two emitters' standard particle controls for finer adjustments.

The starter and contact can also be instanced independently. Keep the contact at unit scale when sizing it in metres, and put its local XZ plane along the visible water surface. On a slope, rotate the contact to follow the local grade.
