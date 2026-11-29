@tool
extends Resource
## Additional named forecasts for the regional chooser.

const RegionalWeatherForecast := preload("res://world/environment/weather/regional_weather_forecast.gd")

@export var forecasts: Dictionary[StringName, RegionalWeatherForecast] = {}
