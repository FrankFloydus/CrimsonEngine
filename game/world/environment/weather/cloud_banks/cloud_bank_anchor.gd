@tool
extends Marker3D
## Places a reusable world cloud bank at an editable position.

signal model_changed

## Scene containing the editable curved surfaces.
@export var bank_model: PackedScene:
	set(value):
		if bank_model != value:
			bank_model = value
			model_changed.emit()

## Controls when this bank fades in as the forecast changes.
@export_enum("Outdoor Weather", "Overcast and Storms", "Storms") var weather_coverage := 0

## Scale of this bank's opacity after the weather has been blended.
@export_range(0.0, 1.0, 0.01) var opacity := 1.0
