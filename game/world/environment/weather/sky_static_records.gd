@tool
extends RefCounted
## Installed weather membership for world-placed sky statics.
## Source WTHR TNAM membership spans 108 records. The second STAT value is
## the nominal vertex-alpha class of the corresponding native NIF variant.

const _WEATHER_PROFILE := {
	0x0000015E: 0,
	0x0000081A: 1,
	0x00012F89: 3,
	0x0002E7AB: 0,
	0x00048C14: 0,
	0x0004D7FB: 4,
	0x0005ED7A: 0,
	0x0006ED5A: 0,
	0x0006ED5B: 0,
	0x0007548F: 0,
	0x00075491: 0,
	0x00075DE5: 0,
	0x000777CF: 0,
	0x0008277A: 0,
	0x0008282A: 0,
	0x000923FD: 4,
	0x000A6858: 0,
	0x000AEE84: 0,
	0x000C821E: 4,
	0x000C821F: 4,
	0x000C8220: 4,
	0x000C8221: 4,
	0x000D299E: 4,
	0x000D4886: 0,
	0x000D9329: 4,
	0x000ECC96: 0,
	0x00101910: 0,
	0x0010199F: 4,
	0x00104AB4: 4,
	0x00105941: 0,
	0x00105942: 4,
	0x00105943: 4,
	0x00105944: 4,
	0x00105945: 4,
	0x00105F40: 4,
	0x00106635: 0,
	0x0010A230: 1,
	0x0010A231: 4,
	0x0010A232: 4,
	0x0010A233: 3,
	0x0010A234: 1,
	0x0010A235: 4,
	0x0010A236: 3,
	0x0010A237: 1,
	0x0010A238: 4,
	0x0010A239: 4,
	0x0010A23A: 3,
	0x0010A23B: 1,
	0x0010A23C: 4,
	0x0010A23D: 4,
	0x0010A23E: 4,
	0x0010A23F: 3,
	0x0010A240: 1,
	0x0010A241: 4,
	0x0010A242: 4,
	0x0010A243: 3,
	0x0010A244: 1,
	0x0010A245: 3,
	0x0010A7A5: 1,
	0x0010A7A6: 4,
	0x0010A7A7: 4,
	0x0010A7A8: 3,
	0x0010C32F: 0,
	0x0010D9EC: 4,
	0x0010DA13: 0,
	0x0010E1E3: 3,
	0x0010E1E4: 1,
	0x0010E1E5: 3,
	0x0010E1E6: 1,
	0x0010E1E7: 3,
	0x0010E1E8: 1,
	0x0010E1E9: 3,
	0x0010E1EA: 1,
	0x0010E1EB: 3,
	0x0010E1EC: 1,
	0x0010E1ED: 3,
	0x0010E1EE: 1,
	0x0010E1EF: 3,
	0x0010E1F0: 1,
	0x0010E1F1: 3,
	0x0010E1F2: 1,
	0x0010E3D4: 4,
	0x0010FE7E: 4,
	0x0010FEF8: 4,
	0x02001407: 2,
	0x02006AEC: 4,
	0x0200959F: 2,
	0x0200F89C: 1,
	0x0200F89D: 3,
	0x02010E0B: 3,
	0x02010E0E: 3,
	0x02010E0F: 1,
	0x02010E10: 1,
	0x02014551: 2,
	0x02018DBB: 2,
	0x02018DBC: 2,
	0x02018DBD: 2,
	0x02019599: 3,
	0x020195A0: 3,
	0x04018471: 4,
	0x0401D760: 4,
	0x0401DFF5: 4,
	0x04031AC0: 4,
	0x04032336: 4,
	0x04034CFB: 4,
	0x040374B8: 4,
	0x040374B9: 4,
	0x040374BA: 4,
}
const _STATIC_FLAGS := {
	0x0001751E: Vector2i(0x1E, 100), # SkyrimCloudDistant06
	0x0001751F: Vector2i(0x1E, 100), # SkyrimCloudDistant05
	0x00017520: Vector2i(0x1E, 100), # SkyrimCloudDistant04
	0x00017521: Vector2i(0x1E, 100), # SkyrimCloudDistant03
	0x0002630D: Vector2i(0x1E, 100), # SkyrimCloudDistant01
	0x0002630E: Vector2i(0x1E, 100), # SkyrimCloudDistant02
	0x00027289: Vector2i(0x18, 50), # SkyrimCloudShape06_O_50
	0x00027299: Vector2i(0x10, 25), # SkyrimCloudShape06_O_25
	0x000272A6: Vector2i(0x1E, 100), # SkyrimCloudShape06_O
	0x000272A8: Vector2i(0x18, 50), # SkyrimCloudShape06_50
	0x000272AD: Vector2i(0x10, 25), # SkyrimCloudShape06_25
	0x000272AE: Vector2i(0x1E, 100), # SkyrimCloudShape06
	0x000272AF: Vector2i(0x18, 50), # SkyrimCloudShape05_O_50
	0x000272B0: Vector2i(0x10, 25), # SkyrimCloudShape05_O_25
	0x000272B1: Vector2i(0x1E, 100), # SkyrimCloudShape05_O
	0x000272B2: Vector2i(0x18, 50), # SkyrimCloudShape05_50
	0x000272B3: Vector2i(0x10, 25), # SkyrimCloudShape05_25
	0x000272C4: Vector2i(0x1E, 100), # SkyrimCloudShape05
	0x000272CC: Vector2i(0x18, 50), # SkyrimCloudShape04_O_50
	0x000272D3: Vector2i(0x10, 25), # SkyrimCloudShape04_O_25
	0x000272DB: Vector2i(0x1E, 100), # SkyrimCloudShape04_O
	0x000272E5: Vector2i(0x18, 50), # SkyrimCloudShape04_50
	0x0002730F: Vector2i(0x10, 25), # SkyrimCloudShape04_25
	0x00027323: Vector2i(0x1E, 100), # SkyrimCloudShape04
	0x00027338: Vector2i(0x18, 50), # SkyrimCloudShape03_O_50
	0x00027349: Vector2i(0x10, 25), # SkyrimCloudShape03_O_25
	0x0002738B: Vector2i(0x1E, 100), # SkyrimCloudShape03_O
	0x000273AB: Vector2i(0x18, 50), # SkyrimCloudShape03_50
	0x000273AC: Vector2i(0x10, 25), # SkyrimCloudShape03_25
	0x000273B0: Vector2i(0x1E, 100), # SkyrimCloudShape03
	0x000273B7: Vector2i(0x18, 50), # SkyrimCloudShape02_O_50
	0x000273B8: Vector2i(0x10, 25), # SkyrimCloudShape02_O_25
	0x000273BF: Vector2i(0x1E, 100), # SkyrimCloudShape02_O
	0x000273C1: Vector2i(0x18, 50), # SkyrimCloudShape02_50
	0x000273D4: Vector2i(0x10, 25), # SkyrimCloudShape02_25
	0x000273D9: Vector2i(0x1E, 100), # SkyrimCloudShape02
	0x000273DC: Vector2i(0x18, 50), # SkyrimCloudShape01_O_50
	0x000273E0: Vector2i(0x10, 25), # SkyrimCloudShape01_O_25
	0x000273E6: Vector2i(0x1E, 100), # SkyrimCloudShape01_O
	0x000273E8: Vector2i(0x18, 50), # SkyrimCloudShape01_50
	0x000273E9: Vector2i(0x10, 25), # SkyrimCloudShape01_25
	0x000273F3: Vector2i(0x1E, 100), # SkyrimCloudShape01
	0x000273F5: Vector2i(0x18, 50), # SkyrimCloudDistant06_O_50
	0x000273FA: Vector2i(0x10, 25), # SkyrimCloudDistant06_O_25
	0x000273FC: Vector2i(0x1E, 100), # SkyrimCloudDistant06_O
	0x00027408: Vector2i(0x18, 50), # SkyrimCloudDistant06_50
	0x0002740C: Vector2i(0x10, 25), # SkyrimCloudDistant06_25
	0x0002740F: Vector2i(0x18, 50), # SkyrimCloudDistant05_O_50
	0x00027425: Vector2i(0x10, 25), # SkyrimCloudDistant05_O_25
	0x00027426: Vector2i(0x1E, 100), # SkyrimCloudDistant05_O
	0x00027430: Vector2i(0x18, 50), # SkyrimCloudDistant05_50
	0x00027432: Vector2i(0x10, 25), # SkyrimCloudDistant05_25
	0x00027437: Vector2i(0x18, 50), # SkyrimCloudDistant04_O_50
	0x0002743A: Vector2i(0x10, 25), # SkyrimCloudDistant04_O_25
	0x0002743B: Vector2i(0x1E, 100), # SkyrimCloudDistant04_O
	0x00027447: Vector2i(0x18, 50), # SkyrimCloudDistant04_50
	0x0002744C: Vector2i(0x10, 25), # SkyrimCloudDistant04_25
	0x0002745A: Vector2i(0x18, 50), # SkyrimCloudDistant03_O_50
	0x0002746E: Vector2i(0x10, 25), # SkyrimCloudDistant03_O_25
	0x00027472: Vector2i(0x1E, 100), # SkyrimCloudDistant03_O
	0x0002747A: Vector2i(0x18, 50), # SkyrimCloudDistant03_50
	0x0002747C: Vector2i(0x10, 25), # SkyrimCloudDistant03_25
	0x0002747D: Vector2i(0x18, 50), # SkyrimCloudDistant02_O_50
	0x0002747E: Vector2i(0x10, 25), # SkyrimCloudDistant02_O_25
	0x00027481: Vector2i(0x1E, 100), # SkyrimCloudDistant02_O
	0x00027483: Vector2i(0x18, 50), # SkyrimCloudDistant02_50
	0x00027499: Vector2i(0x10, 25), # SkyrimCloudDistant02_25
	0x000274A6: Vector2i(0x10, 25), # SkyrimCloudDistant01_O_25
	0x000274B5: Vector2i(0x18, 50), # SkyrimCloudDistant01_O_50
	0x000274B7: Vector2i(0x10, 25), # SkyrimCloudDistant01_25
	0x000274B8: Vector2i(0x18, 50), # SkyrimCloudDistant01_50
	0x0002754F: Vector2i(0x1E, 100), # SkyrimCloudDistant01_O
	0x0010C48B: Vector2i(0x10, 25), # INV_SkyrimCloudShape06_O_25
	0x0010C48C: Vector2i(0x1E, 100), # INV_SkyrimCloudShape06_O
	0x0010C48D: Vector2i(0x18, 50), # INV_SkyrimCloudShape06_50
	0x0010C48E: Vector2i(0x10, 25), # INV_SkyrimCloudShape06_25
	0x0010C48F: Vector2i(0x1E, 100), # INV_SkyrimCloudShape06
	0x0010C490: Vector2i(0x18, 50), # INV_SkyrimCloudShape05_O_50
	0x0010C491: Vector2i(0x10, 25), # INV_SkyrimCloudShape05_O_25
	0x0010C492: Vector2i(0x1E, 100), # INV_SkyrimCloudShape05_O
	0x0010C493: Vector2i(0x18, 50), # INV_SkyrimCloudShape05_50
	0x0010C494: Vector2i(0x10, 25), # INV_SkyrimCloudShape05_25
	0x0010C495: Vector2i(0x1E, 100), # INV_SkyrimCloudShape05
	0x0010C496: Vector2i(0x18, 50), # INV_SkyrimCloudShape04_O_50
	0x0010C497: Vector2i(0x10, 25), # INV_SkyrimCloudShape04_O_25
	0x0010C498: Vector2i(0x1E, 100), # INV_SkyrimCloudShape04_O
	0x0010C499: Vector2i(0x18, 50), # INV_SkyrimCloudShape04_50
	0x0010C49A: Vector2i(0x10, 25), # INV_SkyrimCloudShape04_25
	0x0010C49B: Vector2i(0x1E, 100), # INV_SkyrimCloudShape04
	0x0010C49C: Vector2i(0x18, 50), # INV_SkyrimCloudShape03_O_50
	0x0010C49D: Vector2i(0x10, 25), # INV_SkyrimCloudShape03_O_25
	0x0010C49E: Vector2i(0x1E, 100), # INV_SkyrimCloudShape03_O
	0x0010C49F: Vector2i(0x18, 50), # INV_SkyrimCloudShape03_50
	0x0010C4A0: Vector2i(0x10, 25), # INV_SkyrimCloudShape03_25
	0x0010C4A1: Vector2i(0x1E, 100), # INV_SkyrimCloudShape03
	0x0010C4A2: Vector2i(0x18, 50), # INV_SkyrimCloudShape02_O_50
	0x0010C4A3: Vector2i(0x10, 25), # INV_SkyrimCloudShape02_O_25
	0x0010C4A4: Vector2i(0x1E, 100), # INV_SkyrimCloudShape02_O
	0x0010C4A5: Vector2i(0x18, 50), # INV_SkyrimCloudShape02_50
	0x0010C4A6: Vector2i(0x10, 25), # INV_SkyrimCloudShape02_25
	0x0010C4A7: Vector2i(0x1E, 100), # INV_SkyrimCloudShape02
	0x0010C4A8: Vector2i(0x18, 50), # INV_SkyrimCloudShape01_O_50
	0x0010C4A9: Vector2i(0x10, 25), # INV_SkyrimCloudShape01_O_25
	0x0010C4AA: Vector2i(0x1E, 100), # INV_SkyrimCloudShape01_O
	0x0010C4AB: Vector2i(0x18, 50), # INV_SkyrimCloudShape01_50
	0x0010C4AC: Vector2i(0x10, 25), # INV_SkyrimCloudShape01_25
	0x0010C4AD: Vector2i(0x1E, 100), # INV_SkyrimCloudShape01
	0x0010C4AE: Vector2i(0x18, 50), # INV_SkyrimCloudDistant06_O_50
	0x0010C4AF: Vector2i(0x10, 25), # INV_SkyrimCloudDistant06_O_25
	0x0010C4B0: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant06_O
	0x0010C4B1: Vector2i(0x18, 50), # INV_SkyrimCloudDistant06_50
	0x0010C4B2: Vector2i(0x10, 25), # INV_SkyrimCloudDistant06_25
	0x0010C4B3: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant06
	0x0010C4B4: Vector2i(0x18, 50), # INV_SkyrimCloudDistant05_O_50
	0x0010C4B5: Vector2i(0x10, 25), # INV_SkyrimCloudDistant05_O_25
	0x0010C4B6: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant05_O
	0x0010C4B7: Vector2i(0x18, 50), # INV_SkyrimCloudDistant05_50
	0x0010C4B8: Vector2i(0x10, 25), # INV_SkyrimCloudDistant05_25
	0x0010C4B9: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant05
	0x0010C4BA: Vector2i(0x18, 50), # INV_SkyrimCloudDistant04_O_50
	0x0010C4BB: Vector2i(0x10, 25), # INV_SkyrimCloudDistant04_O_25
	0x0010C4BC: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant04_O
	0x0010C4BD: Vector2i(0x18, 50), # INV_SkyrimCloudDistant04_50
	0x0010C4BE: Vector2i(0x10, 25), # INV_SkyrimCloudDistant04_25
	0x0010C4BF: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant04
	0x0010C4C0: Vector2i(0x18, 50), # INV_SkyrimCloudDistant03_O_50
	0x0010C4C1: Vector2i(0x10, 25), # INV_SkyrimCloudDistant03_O_25
	0x0010C4C2: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant03_O
	0x0010C4C3: Vector2i(0x18, 50), # INV_SkyrimCloudDistant03_50
	0x0010C4C4: Vector2i(0x10, 25), # INV_SkyrimCloudDistant03_25
	0x0010C4C5: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant03
	0x0010C4C6: Vector2i(0x18, 50), # INV_SkyrimCloudDistant02_O_50
	0x0010C4C7: Vector2i(0x10, 25), # INV_SkyrimCloudDistant02_O_25
	0x0010C4C8: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant02_O
	0x0010C4C9: Vector2i(0x18, 50), # INV_SkyrimCloudDistant02_50
	0x0010C4CA: Vector2i(0x10, 25), # INV_SkyrimCloudDistant02_25
	0x0010C4CB: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant02
	0x0010C4CC: Vector2i(0x18, 50), # INV_SkyrimCloudDistant01_O_50
	0x0010C4CD: Vector2i(0x10, 25), # INV_SkyrimCloudDistant01_O_25
	0x0010C4CE: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant01_O
	0x0010C4CF: Vector2i(0x18, 50), # INV_SkyrimCloudDistant01_50
	0x0010C4D0: Vector2i(0x10, 25), # INV_SkyrimCloudDistant01_25
	0x0010C4D1: Vector2i(0x1E, 100), # INV_SkyrimCloudDistant01
	0x0010C4D2: Vector2i(0x18, 50), # INV_SkyrimCloudShape06_O_50
	0x02008409: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudShape02_50
	0x0200840A: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudShape03
	0x0200840B: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudShape03_50
	0x0200840C: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudShape04
	0x0200840D: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudShape04_50
	0x0200840E: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudShape05
	0x0200840F: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudShape05_50
	0x02008410: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudShape06
	0x02008411: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudShape06_50
	0x02008412: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudDistant05
	0x02008413: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudDistant05_50
	0x02008414: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudDistant06
	0x02008415: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudDistant06_50
	0x02008416: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudShape01
	0x02008417: Vector2i(0x4, 50), # DLC01_INV_SCairnCloudShape01_50
	0x02008418: Vector2i(0x4, 100), # DLC01_INV_SCairnCloudShape02
}


static func is_known_weather(record_id: int) -> bool:
	return _WEATHER_PROFILE.has(record_id)


static func sample(static_id: int, weather_mix: Dictionary) -> Vector2:
	var flags: Vector2i = _STATIC_FLAGS.get(static_id, Vector2i.ZERO)
	var weight := 0.0
	for record_id: int in weather_mix:
		var profile: int = _WEATHER_PROFILE.get(record_id, 0)
		if (flags.x & (1 << profile)) != 0:
			weight += float(weather_mix[record_id])
	return Vector2(clampf(weight, 0.0, 1.0), flags.y / 100.0)


