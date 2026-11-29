extends RefCounted
## Exterior weather associations read from WTHR.MNAM, NNAM and SNAM.

const TEST_CLOUDY_RAIN := 0x02E7AB
const WORLD_MAP_WEATHER := 0x0A6858
const RAIN := 0x023C48
const STORM_RAIN := 0x10780F
const MAGIC_STORM_RAIN := 0x0E4CB4
const MAGIC_STORM_WEATHER := 0x0D4886
const BLOWING_GRASS := 0x0D5105
const BLOWING_GRASS_WEATHER := 0x10C32F
const SNOW := 0x023C49
const LIGHT_SNOW := 0x09EE7D
const STORM_SNOW := 0x0D299C
const BLACKREACH_MOTES := 0x048C1B
const BLACKREACH_WEATHER := 0x048C14
const SOLSTHEIM_ASH := 0x04032337
const SOLSTHEIM_ASH_WEATHER := 0x04032336
const SOVNGARDE_STARDUST := 0x10FDC4
const SOVNGARDE_CLEAR := 0x10D9EC
const BLUE_PALACE_DUST := 0x02F777
const BLUE_PALACE_FOG := 0x105945
const CAMERA_SNOW := 0x04D7FB
const SKULDAFN_SNOW := 0x104AB4
const VOLCANIC_RAIN := 0x10A7A6

const PARTICLES := {
	TEST_CLOUDY_RAIN: RAIN,
	0x0C821F: RAIN,
	0x10A231: RAIN,
	0x10A238: RAIN,
	0x10A23D: RAIN,
	0x10A242: RAIN,
	VOLCANIC_RAIN: RAIN,
	0x0C8220: STORM_RAIN,
	0x10A23C: STORM_RAIN,
	0x10A241: STORM_RAIN,
	MAGIC_STORM_WEATHER: MAGIC_STORM_RAIN,
	BLOWING_GRASS_WEATHER: BLOWING_GRASS,
	CAMERA_SNOW: SNOW,
	SKULDAFN_SNOW: LIGHT_SNOW,
	BLACKREACH_WEATHER: BLACKREACH_MOTES,
	SOLSTHEIM_ASH_WEATHER: SOLSTHEIM_ASH,
	SOVNGARDE_CLEAR: SOVNGARDE_STARDUST,
	BLUE_PALACE_FOG: BLUE_PALACE_DUST,
	0x0C8221: STORM_SNOW,
}

# WTHR.DATA's rain flag includes authored rain without a rain-type SPGD.
const RAIN_FLAG_RECORDS := [
	TEST_CLOUDY_RAIN, 0x0C821F, 0x0C8220, MAGIC_STORM_WEATHER, 0x10A231, 0x10A238,
	0x10A23C, 0x10A23D, 0x10A241, 0x10A242, VOLCANIC_RAIN, BLOWING_GRASS_WEATHER, 0x02014551,
]
const THUNDER_DISTANT := 0x0E7522
const THUNDER_EXTRA := 0x10F1F1
const HELGEN_ATTACK := 0x0D9329
const THUNDER := [0x0C8220, 0x10A23C, 0x10A241, MAGIC_STORM_WEATHER, BLOWING_GRASS_WEATHER]


static func has_rain_particles(record: int) -> bool:
	var particle: int = PARTICLES.get(record, 0)
	return particle in [RAIN, STORM_RAIN, MAGIC_STORM_RAIN]


static func has_ambient_particles(record: int) -> bool:
	var particle: int = PARTICLES.get(record, 0)
	return particle in [BLACKREACH_MOTES, SOLSTHEIM_ASH, SOVNGARDE_STARDUST, BLUE_PALACE_DUST, BLOWING_GRASS]


static func has_thunder(record: int) -> bool:
	return record in THUNDER


## The weather controller publishes wetness and snowfall in a range shared
## with terrain and water. Restore the transition envelope before applying
## the particle density or using the precipitation envelope for audio.
static func precipitation_envelope(strength: float, heavy: bool) -> float:
	return clampf(strength * (1.0 if heavy else 2.0), 0.0, 1.0)
