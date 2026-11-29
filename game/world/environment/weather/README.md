# Weather assets

- `climates/` contains editable `ExteriorClimate` resources. Select one on the scene’s **Weather** node to choose the clock windows, visible sun and moons, and the fallback forecast. A climate can use exact weighted weather records.
- `additional_regional_forecasts.tres` contains the regional forecast choices and weights. A `WeatherRegion` resource places one of those forecasts in a scene and sets its priority.
- `layered_cloud_art.tres` assigns the original Crimson cloud textures to the weather system’s layer families. `clouds/` contains the layer and horizon artwork. Adjust the assigned Cloud Art resource to use an alternate set.
- **Cloud Dome Geometry** and **Aurora Ribbon Geometry** on the **Weather** node expose the curved sky meshes. Rebuild the direction map from the edited meshes after changing their UVs or opacity.
- `cloud_banks/` contains three reusable world cloud scenes and the authored northern layout. Edit a marker under **StreamingWorld → CloudBankAnchors** to move or scale its bank. Each marker offers a model, weather coverage and opacity. Its visibility toggle hides the bank in the scene.

Open the **Weather** editor dock to set a weather family, a region, or an exact record from the **Weather** menu. Use **Blend** to start a timed change and **Transition** to hold it at a chosen point. **Use scene settings** restores the authored forecast.
