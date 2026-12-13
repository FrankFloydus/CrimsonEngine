#include "celestial.hpp"

#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace dynamic_sky {

namespace {

constexpr double JULIAN_UNIX_EPOCH = 2440587.5;
constexpr double JULIAN_J2000 = 2451545.0;
constexpr int64_t SECONDS_PER_DAY = 86400;
constexpr std::array<int, 12> MONTH_LENGTHS{ 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

double wrapped_radians(double p_degrees) {
	return Math::deg_to_rad(Math::fposmod(p_degrees, 360.0));
}

// Paul Schlyter's lunar elements and leading perturbations use JD 2451543.5.
// https://stjarnhimlen.se/comp/ppcomp.html
Vector3 lunar_ecliptic(double p_days, double p_sun_mean_longitude, double p_sun_mean_anomaly) {
	constexpr double ECCENTRICITY = 0.0549;
	constexpr double SEMI_MAJOR_AXIS = 60.2666;
	const double node_longitude = wrapped_radians(125.1228 - 0.0529538083 * p_days);
	const double inclination = Math::deg_to_rad(5.1454);
	const double perigee = wrapped_radians(318.0634 + 0.1643573223 * p_days);
	const double anomaly = wrapped_radians(115.3654 + 13.0649929509 * p_days);
	const double eccentric_anomaly = anomaly + ECCENTRICITY * std::sin(anomaly) * (1.0 + ECCENTRICITY * std::cos(anomaly));
	const double orbital_x = std::cos(eccentric_anomaly) - ECCENTRICITY;
	const double orbital_y = std::sqrt(1.0 - ECCENTRICITY * ECCENTRICITY) * std::sin(eccentric_anomaly);
	const double argument = std::atan2(orbital_y, orbital_x) + perigee;
	const Vector3 orbital_plane(std::cos(argument), std::sin(argument), 0.0);
	const Vector3 ecliptic = orbital_plane.rotated(Vector3(1, 0, 0), inclination).rotated(Vector3(0, 0, 1), node_longitude);
	double ecliptic_longitude = std::atan2(ecliptic.y, ecliptic.x);
	double ecliptic_latitude = std::asin(ecliptic.z);
	double distance = SEMI_MAJOR_AXIS * std::sqrt(orbital_x * orbital_x + orbital_y * orbital_y);

	const double elongation = node_longitude + perigee + anomaly - p_sun_mean_longitude;
	const double latitude_argument = perigee + anomaly;
	const double double_elongation = 2.0 * elongation;
	// Evection, variation, annual equation, and smaller longitude corrections.
	ecliptic_longitude += Math::deg_to_rad(
			-1.274 * std::sin(anomaly - double_elongation) +
			0.658 * std::sin(double_elongation) -
			0.186 * std::sin(p_sun_mean_anomaly) -
			0.059 * std::sin(2.0 * anomaly - double_elongation) -
			0.057 * std::sin(anomaly - double_elongation + p_sun_mean_anomaly) +
			0.053 * std::sin(anomaly + double_elongation) +
			0.046 * std::sin(double_elongation - p_sun_mean_anomaly) +
			0.041 * std::sin(anomaly - p_sun_mean_anomaly) -
			0.035 * std::sin(elongation) -
			0.031 * std::sin(anomaly + p_sun_mean_anomaly) -
			0.015 * std::sin(2.0 * latitude_argument - double_elongation) +
			0.011 * std::sin(anomaly - 2.0 * double_elongation));
	ecliptic_latitude += Math::deg_to_rad(
			-0.173 * std::sin(latitude_argument - double_elongation) -
			0.055 * std::sin(anomaly - latitude_argument - double_elongation) -
			0.046 * std::sin(anomaly + latitude_argument - double_elongation) +
			0.033 * std::sin(latitude_argument + double_elongation) +
			0.017 * std::sin(2.0 * anomaly + latitude_argument));
	distance -= 0.58 * std::cos(anomaly - double_elongation) + 0.46 * std::cos(double_elongation);
	return Vector3(ecliptic_longitude, ecliptic_latitude, distance);
}

} // namespace

void SkyAstronomyNative::_bind_methods() {
#define BIND_ASTRONOMY_PROPERTY(m_type, m_name, m_hint) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &SkyAstronomyNative::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &SkyAstronomyNative::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, PROPERTY_HINT_RANGE, m_hint), "set_" #m_name, "get_" #m_name)

	BIND_ASTRONOMY_PROPERTY(INT, year, "1900,2100,1");
	BIND_ASTRONOMY_PROPERTY(INT, month, "1,12,1");
	BIND_ASTRONOMY_PROPERTY(INT, day, "1,31,1");
	BIND_ASTRONOMY_PROPERTY(FLOAT, longitude, "-180,180,0.01,degrees");
	BIND_ASTRONOMY_PROPERTY(FLOAT, utc_offset_hours, "-12,14,0.25,suffix:h");

#undef BIND_ASTRONOMY_PROPERTY

	ClassDB::bind_method(D_METHOD("sample", "hour", "latitude", "north_rotation", "day_offset"), &SkyAstronomyNative::sample, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("get_civil_date", "day_offset"), &SkyAstronomyNative::get_civil_date, DEFVAL(0));
}

void SkyAstronomyNative::set_year(int64_t p_year) {
	year = int(std::clamp<int64_t>(p_year, 1900, 2100));
	emit_changed();
}

void SkyAstronomyNative::set_month(int64_t p_month) {
	month = int(std::clamp<int64_t>(p_month, 1, 12));
	emit_changed();
}

void SkyAstronomyNative::set_day(int64_t p_day) {
	day = int(std::clamp<int64_t>(p_day, 1, 31));
	emit_changed();
}

void SkyAstronomyNative::set_longitude(double p_longitude) {
	longitude = std::clamp(p_longitude, -180.0, 180.0);
	emit_changed();
}

void SkyAstronomyNative::set_utc_offset_hours(double p_offset) {
	utc_offset_hours = std::clamp(p_offset, -12.0, 14.0);
	emit_changed();
}

TypedDictionary<StringName, Variant> SkyAstronomyNative::sample(double p_hour, double p_latitude, double p_north_rotation, int64_t p_day_offset) const {
	const double julian_date = JULIAN_UNIX_EPOCH + double(civil_midnight_unix()) / SECONDS_PER_DAY +
			double(p_day_offset) + (p_hour - utc_offset_hours) / 24.0;
	const double days_since_j2000 = julian_date - JULIAN_J2000;
	// Geocentric apparent ecliptic longitude from the USNO solar approximation.
	// https://aa.usno.navy.mil/faq/sun_approx
	const double mean_sun_anomaly = wrapped_radians(357.529 + 0.98560028 * days_since_j2000);
	const double mean_sun_longitude = wrapped_radians(280.459 + 0.98564736 * days_since_j2000);
	const double sun_longitude = mean_sun_longitude + Math::deg_to_rad(1.915 * std::sin(mean_sun_anomaly) + 0.020 * std::sin(2.0 * mean_sun_anomaly));
	const Vector3 moon = lunar_ecliptic(days_since_j2000 + 1.5, mean_sun_longitude, mean_sun_anomaly);
	const double obliquity = Math::deg_to_rad(23.439 - 0.00000036 * days_since_j2000);
	const Basis ecliptic_to_equatorial(Vector3(1, 0, 0), obliquity);
	const Vector3 sun_equatorial = ecliptic_to_equatorial.xform(Vector3(std::cos(sun_longitude), std::sin(sun_longitude), 0.0));
	const Vector3 moon_equatorial = ecliptic_to_equatorial.xform(Vector3(
			std::cos(double(moon.y)) * std::cos(double(moon.x)),
			std::cos(double(moon.y)) * std::sin(double(moon.x)),
			std::sin(double(moon.y))));
	const Basis world_to_equatorial = star_basis(julian_date, std::clamp(p_latitude, -90.0, 90.0), p_north_rotation);
	const Basis equatorial_to_world = world_to_equatorial.transposed();
	// Distance is in Earth radii. Move from the Earth's center to a surface observer.
	const Vector3 moon_from_observer = equatorial_to_world.xform(moon_equatorial * moon.z) - Vector3(0, 1, 0);

	TypedDictionary<StringName, Variant> result;
	result[StringName("sun_direction")] = equatorial_to_world.xform(sun_equatorial).normalized();
	result[StringName("moon_direction")] = moon_from_observer.normalized();
	result[StringName("moon_phase")] = Math::fposmod(double(moon.x) - sun_longitude, Math::TAU) / Math::TAU;
	result[StringName("star_rotation")] = world_to_equatorial;
	return result;
}

Dictionary SkyAstronomyNative::get_civil_date(int64_t p_day_offset) const {
	const Dictionary date = Time::get_singleton()->get_datetime_dict_from_unix_time(civil_midnight_unix() + p_day_offset * SECONDS_PER_DAY);
	Dictionary result;
	result["year"] = date["year"];
	result["month"] = date["month"];
	result["day"] = date["day"];
	return result;
}

int64_t SkyAstronomyNative::civil_midnight_unix() const {
	int last_day = MONTH_LENGTHS[month - 1];
	const bool leap_year = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
	if (month == 2 && leap_year) {
		++last_day;
	}
	Dictionary date;
	date["year"] = year;
	date["month"] = month;
	date["day"] = std::min(day, last_day);
	return Time::get_singleton()->get_unix_time_from_datetime_dict(date);
}

Basis SkyAstronomyNative::star_basis(double p_julian_date, double p_latitude, double p_north_rotation) const {
	// Greenwich mean sidereal time from USNO, treating UTC as UT1.
	// https://aa.usno.navy.mil/faq/GAST
	const double midnight = std::floor(p_julian_date - 0.5) + 0.5;
	const double utc_hours = (p_julian_date - midnight) * 24.0;
	const double centuries = (p_julian_date - JULIAN_J2000) / 36525.0;
	const double gmst_hours = 6.697375 + 0.065709824279 * (midnight - JULIAN_J2000) +
			1.0027379 * utc_hours + 0.0000258 * centuries * centuries;
	const double meridian = wrapped_radians(gmst_hours * 15.0 + longitude);
	const double latitude_rad = Math::deg_to_rad(p_latitude);
	const Vector3 east(-std::sin(meridian), std::cos(meridian), 0.0);
	const Vector3 up(std::cos(latitude_rad) * std::cos(meridian), std::cos(latitude_rad) * std::sin(meridian), std::sin(latitude_rad));
	const Vector3 south = east.cross(up);
	return Basis(east, up, south) * Basis(Vector3(0, 1, 0), Math::deg_to_rad(-p_north_rotation));
}

void register_celestial_types() {
	ClassDB::register_abstract_class<SkyAstronomyNative>();
	ClassDB::register_class<DynamicSkyAstronomy>();
	ClassDB::register_class<DynamicSkyClockSettings>();
	ClassDB::register_class<SkyClockNative>();
	ClassDB::register_class<SkyPlanetLightingNative>();
	ClassDB::register_class<SkyCloudDaylightTransportNative>();
}

} // namespace dynamic_sky
