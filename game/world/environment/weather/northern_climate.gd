@tool
extends RefCounted

const KINDS: Array[StringName] = [
	&"clear", &"cloudy", &"fog", &"rain", &"thunderstorm", &"snow", &"blizzard",
]

## The seven representative weather records share a transition byte of 125.
const TRANSITION_HOURS := 0.01 + 0.24 * 125.0 / 255.0

## Fog distances use metres (about 70 game units per metre). Wind speeds
## scale the reference wind strengths to a 24 m/s upper bound for this world.
## Cloud coverage and sun transmission are tuned for the procedural sky shader.
const PROFILES := {
	&"lighting_only": {
		"transition_hours": 0.01,
		"low_cover": 0.0, "high_cover": 0.0, "storminess": 0.0, "snowiness": 0.0,
		"mist": 0.0, "wind_speed": 0.0, "rain": 0.0, "snow": 0.0, "thunder": 0.0,
		"sun_strength": 1.0, "aurora": 0.0, "fog_day": 0.0, "fog_night": 0.0,
		"power_day": 1.0, "power_night": 1.0, "cap_day": 1.0, "cap_night": 1.0,
	},
	&"clear": {
		"transition_hours": TRANSITION_HOURS,
		"low_cover": 0.09, "high_cover": 0.36, "storminess": 0.0, "snowiness": 0.0,
		"mist": 0.03, "wind_speed": 2.35, "rain": 0.0, "snow": 0.0, "thunder": 0.0,
		"sun_strength": 1.0, "aurora": 0.0, "fog_day": 1143.0, "fog_night": 571.0,
		"power_day": 0.40, "power_night": 0.40, "cap_day": 0.85, "cap_night": 0.85,
	},
	&"cloudy": {
		"transition_hours": TRANSITION_HOURS,
		"low_cover": 0.52, "high_cover": 0.42, "storminess": 0.16, "snowiness": 0.0,
		"mist": 0.11, "wind_speed": 3.58, "rain": 0.0, "snow": 0.0, "thunder": 0.0,
		"sun_strength": 0.73, "aurora": 0.0, "fog_day": 1429.0, "fog_night": 714.0,
		"power_day": 0.40, "power_night": 0.30, "cap_day": 0.88, "cap_night": 0.88,
	},
	&"fog": {
		"transition_hours": TRANSITION_HOURS,
		"low_cover": 0.80, "high_cover": 0.21, "storminess": 0.08, "snowiness": 0.0,
		"mist": 0.94, "wind_speed": 1.22, "rain": 0.0, "snow": 0.0, "thunder": 0.0,
		"sun_strength": 0.31, "aurora": 0.0, "fog_day": 357.0, "fog_night": 214.0,
		"power_day": 0.40, "power_night": 0.38, "cap_day": 0.95, "cap_night": 0.95,
	},
	&"rain": {
		"transition_hours": TRANSITION_HOURS,
		"low_cover": 0.87, "high_cover": 0.56, "storminess": 0.54, "snowiness": 0.0,
		"mist": 0.55, "wind_speed": 2.35, "rain": 0.50, "snow": 0.0, "thunder": 0.0,
		"sun_strength": 0.28, "aurora": 0.0, "fog_day": 214.0, "fog_night": 214.0,
		"power_day": 0.50, "power_night": 0.50, "cap_day": 0.90, "cap_night": 0.93,
	},
	&"thunderstorm": {
		"transition_hours": TRANSITION_HOURS,
		"low_cover": 0.98, "high_cover": 0.75, "storminess": 1.0, "snowiness": 0.0,
		"mist": 0.66, "wind_speed": 4.71, "rain": 1.0, "snow": 0.0, "thunder": 1.0,
		"sun_strength": 0.15, "aurora": 0.0, "fog_day": 357.0, "fog_night": 143.0,
		"power_day": 0.45, "power_night": 0.45, "cap_day": 0.92, "cap_night": 0.92,
	},
	&"snow": {
		"transition_hours": TRANSITION_HOURS,
		"low_cover": 0.83, "high_cover": 0.52, "storminess": 0.34, "snowiness": 0.75,
		"mist": 0.42, "wind_speed": 7.15, "rain": 0.0, "snow": 0.50, "thunder": 0.0,
		"sun_strength": 0.43, "aurora": 0.0, "fog_day": 714.0, "fog_night": 500.0,
		"power_day": 0.30, "power_night": 0.30, "cap_day": 0.90, "cap_night": 0.95,
	},
	&"blizzard": {
		"transition_hours": TRANSITION_HOURS,
		"low_cover": 0.97, "high_cover": 0.72, "storminess": 0.88, "snowiness": 1.0,
		"mist": 0.95, "wind_speed": 16.75, "rain": 0.0, "snow": 1.0, "thunder": 0.0,
		"sun_strength": 0.24, "aurora": 0.0, "fog_day": 286.0, "fog_night": 286.0,
		"power_day": 0.30, "power_night": 0.20, "cap_day": 0.95, "cap_night": 0.95,
	},
}

## Lower, upper, and horizon opacity at night, dawn, noon, and dusk. These
## overcast keys use the full lower dome (slot 27), upper cap (slot 11) and
## narrow horizon strips (slots 15-26). Clear uses its fill
## slot for the lower layer. Cloudy uses the procedural veil weight.
const LAYER_OPACITY := {
	&"lighting_only": [Vector3.ZERO, Vector3.ZERO, Vector3.ZERO, Vector3.ZERO],
	&"clear": [
		Vector3(0.25, 0.95, 1.0), Vector3(0.20, 0.825, 0.8667),
		Vector3(0.30, 0.7625, 0.6667), Vector3(0.20, 0.825, 0.6667),
	],
	&"cloudy": [
		Vector3(1.0, 0.42, 1.0), Vector3(1.0, 0.42, 1.0),
		Vector3(1.0, 0.42, 0.9167), Vector3(1.0, 0.42, 1.0),
	],
	&"fog": [
		Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0),
		Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0),
	],
	&"rain": [
		Vector3.ONE, Vector3.ONE, Vector3.ONE, Vector3(1.0, 1.0, 0.8667),
	],
	&"thunderstorm": [Vector3.ONE, Vector3.ONE, Vector3.ONE, Vector3.ONE],
	&"snow": [
		Vector3(1.0, 1.0, 0.7), Vector3(1.0, 1.0, 0.7),
		Vector3(0.7, 1.0, 0.7), Vector3(1.0, 1.0, 0.7),
	],
	&"blizzard": [
		Vector3(0.7, 1.0, 1.0), Vector3.ONE, Vector3.ONE, Vector3(1.0, 1.0, 0.8),
	],
}

## Original display-space swatches. Each row progresses night, dawn, day, dusk.
const PALETTES := {
	&"clear": {
		"zenith": [Color("#071325"), Color("#627fa5"), Color("#4e89ba"), Color("#54627f")],
		"horizon": [Color("#193447"), Color("#e3b18f"), Color("#b2d3e3"), Color("#da9278")],
		"fog_near": [Color("#152d3d"), Color("#3b5962"), Color("#32677c"), Color("#354c4d")],
		"fog_far": [Color("#112735"), Color("#9b9296"), Color("#7aa6be"), Color("#746773")],
		"key": [Color("#869fb9"), Color("#ffcd9a"), Color("#ffefd9"), Color("#ffb17f")],
	},
	&"cloudy": {
		"zenith": [Color("#101c2d"), Color("#697a87"), Color("#65849d"), Color("#626675")],
		"horizon": [Color("#293949"), Color("#cfaa95"), Color("#b2c7d2"), Color("#bd8b7c")],
		"fog_near": [Color("#233643"), Color("#425e60"), Color("#316c7d"), Color("#606665")],
		"fog_far": [Color("#182c36"), Color("#8a9494"), Color("#94afc2"), Color("#7c7880")],
		"key": [Color("#8b9db8"), Color("#f6c7ac"), Color("#efece4"), Color("#ebb099")],
	},
	&"fog": {
		"zenith": [Color("#263640"), Color("#899390"), Color("#98a8af"), Color("#87858c")],
		"horizon": [Color("#354a55"), Color("#b9afa2"), Color("#abbac0"), Color("#ae9997")],
		"fog_near": [Color("#33434b"), Color("#59675d"), Color("#627986"), Color("#859aa3")],
		"fog_far": [Color("#41535b"), Color("#a79586"), Color("#8495a4"), Color("#958f8b")],
		"key": [Color("#8c9daa"), Color("#decbb3"), Color("#dce3e4"), Color("#d1b1a6")],
	},
	&"rain": {
		"zenith": [Color("#142832"), Color("#57696e"), Color("#697f86"), Color("#4c5a68")],
		"horizon": [Color("#243a43"), Color("#898d89"), Color("#84999e"), Color("#887d7c")],
		"fog_near": [Color("#26333c"), Color("#32454a"), Color("#28444d"), Color("#304047")],
		"fog_far": [Color("#263b40"), Color("#4a5553"), Color("#5f787d"), Color("#4e5258")],
		"key": [Color("#8092a6"), Color("#c8b5ab"), Color("#bccbd0"), Color("#b59fa5")],
	},
	&"thunderstorm": {
		"zenith": [Color("#101c29"), Color("#414f5c"), Color("#465967"), Color("#3b424f")],
		"horizon": [Color("#1c2c35"), Color("#687678"), Color("#5e737a"), Color("#706965")],
		"fog_near": [Color("#172630"), Color("#354854"), Color("#2d4757"), Color("#4b4345")],
		"fog_far": [Color("#1c2c34"), Color("#465358"), Color("#485b62"), Color("#454b50")],
		"key": [Color("#74899f"), Color("#afa7a1"), Color("#9dadb8"), Color("#a39294")],
	},
	&"snow": {
		"zenith": [Color("#1d2c3c"), Color("#84909d"), Color("#8897a4"), Color("#7e818e")],
		"horizon": [Color("#344958"), Color("#c3b6b0"), Color("#b2c1c9"), Color("#b1a0a5")],
		"fog_near": [Color("#45545d"), Color("#536e80"), Color("#4b646f"), Color("#606777")],
		"fog_far": [Color("#3c4d57"), Color("#879397"), Color("#829398"), Color("#717786")],
		"key": [Color("#8c9fb7"), Color("#ecd5cb"), Color("#d8e2e7"), Color("#d4bdc6")],
	},
	&"blizzard": {
		"zenith": [Color("#203440"), Color("#657480"), Color("#667a88"), Color("#596472")],
		"horizon": [Color("#304553"), Color("#898e91"), Color("#798994"), Color("#807e83")],
		"fog_near": [Color("#25323b"), Color("#4b6071"), Color("#465c69"), Color("#5a636e")],
		"fog_far": [Color("#2b3e4c"), Color("#76858f"), Color("#738795"), Color("#74808c")],
		"key": [Color("#88a1b5"), Color("#c6c3bf"), Color("#cbd4db"), Color("#bfb4b7")],
	},
}
