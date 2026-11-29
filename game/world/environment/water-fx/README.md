# Water authoring

Open the **Water Tools** dock in the 3D editor. The dock places scene instances and records each create or extend action in the level's Undo history.

## Draw a river

1. Select **Draw River**. Click the upstream start, then keep clicking downstream. The river surface follows the spline and uses the current direction along it. Press **Escape** or select **Finish Placement** to stop placing points.
2. Select the river in the scene tree. Use Godot's regular **Path3D** viewport tools to move, add, or delete points and adjust their tangent handles. Use **Extend Selected River** to add more points downstream with the placement tool.
3. Set **Width**, **Control Point Widths**, and **Flow Speed** in the river Inspector. Per-point widths follow the upstream-to-downstream point order. The **Water Profile** controls the surface material. Use **Make Unique** if you want a profile for this river alone.

**Snap to scene surface** uses Crimson terrain and scene colliders. **Surface offset** sets the height of the water above the hit. Turn snapping off and set **Plane Y** for a flat water level or a scene without collision. Use the terrain tools to shape the riverbed.

## Place a waterfall

1. Select **Place Waterfall**. Click the crest and then the toe where the water lands. The toe must be lower than the crest. For plane placement, set **Plane Y** separately for each click.
2. Set **Width**, **Drop**, **Run**, **Entry Flow Speed**, and **Flow Acceleration** in the Inspector. Enable **Editable Children** to move the **Crest** and **Toe** markers or adjust the approach, falling water, foam, mist, and splash individually.
3. Align the upstream river's last spline point with the crest and the downstream river's first point with the toe. Match their water heights and widths. If the adjoining river supplies either surface, hide **UpperWater** or **LowerWater** on the waterfall.

[Waterfall controls](waterfall/README.md)

## Add foam at a rock

1. Select the river and choose **Place Rock Foam**, then click the rock. The effect uses the local water height and downstream direction. You can also place one independently and rotate its local **+Z** downstream.
2. Set **Rock Size**, **Wake Length**, **Flow Speed**, foam opacity, and airborne splash settings in the Rock Contact Inspector. Adjust each instance to its rock and current.

[Rock contact controls](river/README.md)

## Standalone scenes

| Scene | Use |
| --- | --- |
| [Spline River](river/spline-river.tscn) | A live water surface driven by an ordinary editable Godot Path3D. |
| [Waterfall Starter](waterfall/waterfall-starter.tscn) | A waterfall with independent approach, face, and impact components. |
| [Rock Contact](river/rock-contact.tscn) | Waterline foam, downstream wake, and airborne spray. |

All three scenes can also be dragged from the FileSystem dock into a level.
