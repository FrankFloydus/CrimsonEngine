extends Node3D
## Compatibility for older catalogue scene wrappers. The imported foliage
## materials now carry the wind settings.

@export_storage var plant_height: float = 1.0
@export_storage var wind_strength: float = 0.35
@export_storage var wind_gusts: float = 0.45
@export_storage var wind_direction: float = 0.0
@export_storage var wind_speed: float = 1.0
@export_storage var wind_flutter: float = 0.30
