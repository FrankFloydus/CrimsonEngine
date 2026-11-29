@tool
extends Resource
## Named forecast table attached to an area in unre-based streaming-world metres.

const Variants := preload("res://world/environment/weather/regional_variants.gd")

## Forecast used inside this area when the Weather node is set to Automatic region.
@export var region := "pine_forest"
## Highest priority wins when areas of the same override tier overlap.
@export var priority := 0
## Override areas take priority over ordinary areas where boundaries overlap.
@export var override_weather := false
## Boundary polygon in unre-based world X/Z metres. Add at least three points around the area.
@export var boundary := PackedVector2Array()
## Minimum and maximum world Y in metres. Leave the default to cover all usual heights.
@export var altitude := Vector2(-10000.0, 10000.0)


func _validate_property(property: Dictionary) -> void:
	if property.name == &"region":
		property.hint = PROPERTY_HINT_ENUM
		property.hint_string = ",".join(PackedStringArray(Variants.region_keys()))


func contains(position_in_world: Vector3) -> bool:
	return boundary.size() >= 3 and position_in_world.y >= altitude.x and position_in_world.y <= altitude.y \
			and Geometry2D.is_point_in_polygon(Vector2(position_in_world.x, position_in_world.z), boundary)
