# Waterfall Starter

Drag [Waterfall Starter](waterfall-starter.tscn) into a level. Its root sits at the crest and its local +Z points downstream. In the root Inspector, set **Width**, **Drop**, **Run**, **Entry Flow Speed**, and **Flow Acceleration**. Drop measures height and Run measures horizontal distance. The upper water meets the curved sheet, and the impact follows the toe when you resize the asset.

Enable **Editable Children** to select the **Crest** or **Toe** markers. **Crest** moves the whole waterfall locally. **Toe** adds an offset to the Inspector dimensions, so you can steer the fall toward the receiving pool. The markers remain visible in the editor and do not draw during gameplay.

| Scene node | What you can edit |
| --- | --- |
| **Approach** | Upper water and fast crest foam |
| **Face** | Water sheet, light-blocking core, immersed tail, and a separate whitewater overlay |
| **Impact → Pool → ReceivingPoolEffect** | Move the foam footprint along the surface. Adjust **Footprint**, **Strength**, **Animation Speed**, **Edge Softness**, and **Contact Band Strength**. |
| **Impact → ShortSplash** | Visible airborne spray. Edit **Amount**, **Lifetime**, and material properties on the particle node. |
| **Impact → Pool → Mist** | Low airborne vapor. Move or hide this node to expose more of the impact. |

Hide **UpperWater** or **LowerWater** when your river supplies that surface. The corresponding crest or impact effects have their own visibility. The starter includes the water and its effects. Place terrain and rock colliders in the level where the waterfall meets the ledge and the receiving pool.
