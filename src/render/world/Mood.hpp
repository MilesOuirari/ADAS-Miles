#ifndef ADAS_RENDER_WORLD_MOOD_HPP
#define ADAS_RENDER_WORLD_MOOD_HPP

/**
 * @file Mood.hpp
 * @brief Light, weather and scenery of each scenario.
 */

#include "Mesh.hpp"
#include "data/DataModels.hpp"

namespace adas::render::world {

enum class Setting : uint8 {
    MOTORWAY,      ///< Verge, guard rails, fields and woods
    COUNTRY,       ///< Tree-lined road, farms
    EXPRESSWAY,    ///< Noise barriers with office blocks behind them
    CITY,          ///< Kerbs, pavements, shops and apartment blocks
    VILLAGE        ///< Kerbs, pavements, detached houses with gardens
};

inline boolean hasPavement(Setting s) { return s == Setting::CITY || s == Setting::VILLAGE; }
constexpr float32 kKerbHeight = 0.13f;    ///< [m] pavement above the road

struct Mood {
    Setting   setting;
    float32   sun_azimuth;       ///< Degrees clockwise from the initial driving direction
    float32   sun_elevation;     ///< Degrees
    glm::vec3 sun;               ///< Colour times strength, linear
    glm::vec3 ambient_sky;
    glm::vec3 ambient_ground;
    glm::vec3 zenith, horizon;   ///< Sky gradient
    glm::vec3 glow;              ///< Added to the sky towards the sun
    glm::vec3 cloud;
    float32   cloud_cover;       ///< 0..1
    glm::vec3 hills;             ///< Silhouettes on the horizon
    glm::vec3 grass_a, grass_b;
    float32   fog_density;       ///< 1 / distance at which fog reaches 63 %
    float32   exposure;
    float32   view_distance = 600.0f;   ///< Scenery has sunk into the haze here [m]
    float32   night;             ///< 0 day .. 1 dark: windows, lamps, vehicle lights
    float32   street_lamps;      ///< Strength of the light pools on the road
    float32   autumn;            ///< Share of yellow and rust coloured trees
};

/// sRGB hex → linear, scaled.
inline glm::vec3 lin(uint32 hex, float32 k = 1.0f) {
    const Rgb c = rgb(hex);
    const auto f = [](uint8 v) { return std::pow(static_cast<float32>(v) / 255.0f, 2.2f); };
    return k * glm::vec3(f(c[0]), f(c[1]), f(c[2]));
}

inline Mood moodFor(ScenarioType type) {
    Mood m{};
    switch (type) {
    case ScenarioType::HIGHWAY_CRUISE:        // clear afternoon
        m.setting = Setting::MOTORWAY;
        m.sun_azimuth = 138.0f;  m.sun_elevation = 40.0f;
        m.sun = lin(0xFFF1DC, 2.0f);
        m.ambient_sky = lin(0xBFD6F2, 0.80f);  m.ambient_ground = lin(0xA8AC92, 0.42f);
        m.zenith = lin(0x2F73C4, 1.05f);  m.horizon = lin(0xC4DDF0, 1.08f);
        m.glow = lin(0xFFF0D0, 0.35f);  m.cloud = lin(0xFFFFFF, 1.25f);  m.cloud_cover = 0.33f;
        m.hills = lin(0x5E7F92);
        m.grass_a = lin(0x6E8F45);  m.grass_b = lin(0x8DA653);
        m.fog_density = 1.0f / 760.0f;  m.exposure = 0.78f;
        m.autumn = 0.05f;
        break;
    case ScenarioType::CITY_DRIVING:          // bright overcast
        m.setting = Setting::CITY;
        m.sun_azimuth = -128.0f;  m.sun_elevation = 52.0f;
        m.sun = lin(0xFFF8EE, 1.05f);
        m.ambient_sky = lin(0xE2E9F0, 1.05f);  m.ambient_ground = lin(0xB4B0A6, 0.52f);
        m.zenith = lin(0x8FA9BF, 1.05f);  m.horizon = lin(0xDDE4E8, 1.10f);
        m.glow = lin(0xFFFFFF, 0.20f);  m.cloud = lin(0xF4F6F8, 1.15f);  m.cloud_cover = 0.80f;
        m.hills = lin(0x7F92A0);
        m.grass_a = lin(0x6D8A4C);  m.grass_b = lin(0x86A05A);
        m.fog_density = 1.0f / 520.0f;  m.exposure = 0.80f;
        m.autumn = 0.10f;
        break;
    case ScenarioType::EMERGENCY_BRAKE:       // low sun, late afternoon
        m.setting = Setting::COUNTRY;
        m.sun_azimuth = 118.0f;  m.sun_elevation = 19.0f;
        m.sun = lin(0xFFD9A6, 2.3f);
        m.ambient_sky = lin(0xB4C4DE, 0.72f);  m.ambient_ground = lin(0xB29A78, 0.40f);
        m.zenith = lin(0x4C7FB8, 0.95f);  m.horizon = lin(0xF0DCC0, 1.05f);
        m.glow = lin(0xFFD090, 0.70f);  m.cloud = lin(0xFFF0DC, 1.15f);  m.cloud_cover = 0.38f;
        m.hills = lin(0x7C8390);
        m.grass_a = lin(0x7C8A3E);  m.grass_b = lin(0xA09A52);
        m.fog_density = 1.0f / 560.0f;  m.exposure = 0.80f;
        m.autumn = 0.35f;
        break;
    case ScenarioType::LANE_CHANGE:           // golden hour, driving towards the sun
        m.setting = Setting::MOTORWAY;
        m.sun_azimuth = -34.0f;  m.sun_elevation = 11.0f;
        m.sun = lin(0xFFC180, 2.5f);
        m.ambient_sky = lin(0xC3BEDA, 0.78f);  m.ambient_ground = lin(0xB8937A, 0.46f);
        m.zenith = lin(0x5E86BC, 0.90f);  m.horizon = lin(0xFFD9A8, 1.05f);
        m.glow = lin(0xFFB45E, 1.30f);  m.cloud = lin(0xFFE3C8, 1.10f);  m.cloud_cover = 0.50f;
        m.hills = lin(0x8A7C8E);
        m.grass_a = lin(0x6F8440);  m.grass_b = lin(0x9F9C4E);
        m.fog_density = 1.0f / 540.0f;  m.exposure = 0.80f;
        m.night = 0.10f;
        m.autumn = 0.30f;
        break;
    case ScenarioType::TRAFFIC_JAM:           // hazy grey noon
        m.setting = Setting::EXPRESSWAY;
        m.sun_azimuth = -150.0f;  m.sun_elevation = 60.0f;
        m.sun = lin(0xFFF6EA, 0.85f);
        m.ambient_sky = lin(0xDDE1E4, 0.98f);  m.ambient_ground = lin(0xB4B2AC, 0.52f);
        m.zenith = lin(0xA3B0BA, 1.0f);  m.horizon = lin(0xCFD4D6, 1.0f);
        m.glow = lin(0xFFFFFF, 0.12f);  m.cloud = lin(0xD9DEE2, 1.0f);  m.cloud_cover = 0.90f;
        m.hills = lin(0x9AA5AC);
        m.grass_a = lin(0x76834F);  m.grass_b = lin(0x8E9663);
        m.fog_density = 1.0f / 230.0f;  m.exposure = 0.82f;
        m.autumn = 0.08f;
        break;
    case ScenarioType::PEDESTRIAN_CROSSING:   // fresh morning
        m.setting = Setting::VILLAGE;
        m.sun_azimuth = 72.0f;  m.sun_elevation = 27.0f;
        m.sun = lin(0xFFEBC8, 2.1f);
        m.ambient_sky = lin(0xBCD6EE, 0.82f);  m.ambient_ground = lin(0xA7AE96, 0.44f);
        m.zenith = lin(0x5CA0DA, 1.05f);  m.horizon = lin(0xE0EEF0, 1.10f);
        m.glow = lin(0xFFEFC4, 0.60f);  m.cloud = lin(0xFFFFFF, 1.20f);  m.cloud_cover = 0.40f;
        m.hills = lin(0x7596A2);
        m.grass_a = lin(0x6B9A48);  m.grass_b = lin(0x90B45C);
        m.fog_density = 1.0f / 480.0f;  m.exposure = 0.79f;
        m.autumn = 0.0f;
        break;
    case ScenarioType::INTERSECTION:          // dusk
        m.setting = Setting::CITY;
        m.sun_azimuth = -24.0f;  m.sun_elevation = 9.0f;
        m.sun = lin(0xFF9E78, 0.42f);
        m.ambient_sky = lin(0x8D90C4, 0.62f);  m.ambient_ground = lin(0x8A6E80, 0.30f);
        m.zenith = lin(0x24428C, 0.90f);  m.horizon = lin(0xC7A0AE, 0.78f);
        m.glow = lin(0xFFA562, 1.70f);  m.cloud = lin(0x9C7C9E, 0.68f);  m.cloud_cover = 0.40f;
        m.hills = lin(0x4A4468);
        m.grass_a = lin(0x5F7348);  m.grass_b = lin(0x78865A);
        m.fog_density = 1.0f / 430.0f;  m.exposure = 1.05f;
        m.night = 0.85f;  m.street_lamps = 0.55f;
        m.autumn = 0.10f;
        break;
    case ScenarioType::HIGHWAY_MERGE:         // blue hour
    case ScenarioType::COUNT:
        m.setting = Setting::MOTORWAY;
        m.sun_azimuth = 28.0f;  m.sun_elevation = 12.0f;
        m.sun = lin(0xA8B4F0, 0.34f);
        m.ambient_sky = lin(0x7A98DC, 0.66f);  m.ambient_ground = lin(0x5C6A90, 0.28f);
        m.zenith = lin(0x17336E, 0.80f);  m.horizon = lin(0x7F9CCB, 0.72f);
        m.glow = lin(0xFFB07A, 1.35f);  m.cloud = lin(0x5F70A6, 0.62f);  m.cloud_cover = 0.36f;
        m.hills = lin(0x24365E);
        m.grass_a = lin(0x5A7A5C);  m.grass_b = lin(0x718C66);
        m.fog_density = 1.0f / 480.0f;  m.exposure = 1.25f;
        m.view_distance = 480.0f;   // ramps are published late, new clearings must not be seen
        m.night = 1.0f;  m.street_lamps = 0.0f;
        m.autumn = 0.05f;
        break;
    }
    return m;
}

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_MOOD_HPP
