// Prayer times and Hijri date (no Arduino dependencies)
#pragma once
#include <math.h>
#include <stdint.h>

struct City { double lat, lon; };
// Same order as the CITY images
static const City CITIES[] = {{32.8872, 13.1913}, {32.1167, 20.0667}, {32.3754, 15.0925},
                              {32.7571, 12.7276}, {27.0377, 14.4283}};
static const int N_CITIES = 5;
static const double TZ_HOURS = 2.0;                 // Libya
static const double TWILIGHT = 18.5;                // Fajr and Isha angle
// Minute corrections, fitted to Al-Maathen (Tripoli, 10 Dec 2026)
static const double BASE_OFFSET[6] = {-0.3, -1.0, 3.0, -0.5, 3.0, -1.5};

// Days since 1970-01-01
static inline long daysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static inline void civilFromDays(long z, int &y, int &m, int &d) {
    z += 719468;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = yoe + era * 400 + (m <= 2);
}

// out[] = Fajr, Sunrise, Dhuhr, Asr, Maghrib, Isha in minutes after midnight
static inline void prayerTimes(long day, int city, const int8_t *adj, int out[6]) {
    const double RAD = M_PI / 180.0;
    const City &c = CITIES[city];
    double n = (day + 2440587.5 + 0.5 - c.lon / 360.0) - 2451545.0;
    double g = fmod(357.529 + 0.98560028 * n, 360.0) * RAD;
    double q = fmod(280.459 + 0.98564736 * n, 360.0);
    double L = (q + 1.915 * sin(g) + 0.020 * sin(2 * g)) * RAD;
    double e = (23.439 - 0.00000036 * n) * RAD;
    double ra = fmod(atan2(cos(e) * sin(L), cos(L)) / RAD / 15.0 + 24.0, 24.0);
    double dec = asin(sin(e) * sin(L));
    double eqt = fmod(q / 15.0 - ra + 36.0, 24.0) - 12.0;
    double noon = 12.0 + TZ_HOURS - c.lon / 15.0 - eqt;
    double lat = c.lat * RAD;
    auto hourAngle = [&](double alt) {
        return acos((sin(alt) - sin(lat) * sin(dec)) / (cos(lat) * cos(dec))) / RAD / 15.0;
    };
    double asr = atan(1.0 / (1.0 + tan(fabs(lat - dec))));
    double t[6] = {noon - hourAngle(-TWILIGHT * RAD), noon - hourAngle(-0.833 * RAD), noon,
                   noon + hourAngle(asr), noon + hourAngle(-0.833 * RAD),
                   noon + hourAngle(-TWILIGHT * RAD)};
    for (int i = 0; i < 6; i++) out[i] = (int)lround(t[i] * 60.0 + BASE_OFFSET[i] + adj[i]);
}

// Tabular Hijri calendar; the user can shift it by a few days
static inline void hijriDate(long day, int &y, int &m, int &d) {
    long jd = day + 2440588;
    long l = jd - 1948440 + 10632;
    long n = (l - 1) / 10631;
    l = l - 10631 * n + 354;
    long j = ((10985 - l) / 5316) * ((50 * l) / 17719) + (l / 5670) * ((43 * l) / 15238);
    l = l - ((30 - j) / 15) * ((17719 * j) / 50) - (j / 16) * ((15238 * j) / 43) + 29;
    m = (24 * l) / 709;
    d = l - (709 * m) / 24;
    y = 30 * n + j - 30;
}
