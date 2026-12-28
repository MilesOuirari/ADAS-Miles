#ifndef MILES_WORLD_POSTS_HPP
#define MILES_WORLD_POSTS_HPP

#include "road_shape.hpp"
#include "sighted_place.hpp"
#include <vector>

namespace miles {
namespace world {

/// Something narrow and upright in one label field: a mast with whatever it carries.
struct Upright {
    float column = 0;                      ///< Of the mast, or of the plate where no mast is seen
    float foot = -1, top = 0;              ///< Rows; foot < 0: hidden
    float low = 0;                         ///< Lowest row in which it is seen
    bool  beside = false;                  ///< Stands on a pavement or on grass, which is higher than the road
    bool  cut = false;                     ///< Goes on above the picture
    bool  mast = false, plate = false, lamp = false;
    float plate_top = 0, plate_bottom = 0, plate_width = 0;       ///< Rows and columns
};
std::vector<Upright> findUprights(const SceneLook& look);

/// Shows the colour of a light without delay and without flicker. In the dark, when many other things shine, a colour needs
/// more looks and every look that does not confirm it speaks against it; yellow must follow a colour that was sure.
class ColourKeeper {
public:
    void see(Time t, LightColour colour, float score, bool dark = false);
    LightColour at(Time t) const;
private:
    LightColour shown_ = LightColour::UNKNOWN, next_ = LightColour::UNKNOWN;
    LightColour sure_ = LightColour::UNKNOWN;                     ///< The last one that was shown
    int  looks_ = 0;                       ///< In a row with `next_`
    Time first_ = 0;                       ///< The first of them
    Time since_ = 0;                       ///< `shown_` is shown since then
    Time last_ = -1e18;                    ///< Last look that showed `shown_`
    double life_ = 0;                      ///< How long it is shown without another look [s]
};

/// Lights, lamps, masts and signs that are followed while driving past.
class Posts {
public:
    void reset() { *this = Posts(); }
    void look(Time t, const Place& car, const SightPlane& sight, const SceneLook& look, const std::vector<Track>& tracks, uint32_t& next_id);
    /// Which light is meant for us, from the way ahead.
    void judge(Time t, const std::vector<Section>& road);
    /// Drops what is passed, doubtful, entered twice, or stands where we drove.
    void forget(const Place& car);
    /// `road`: ours. Nothing stands on it, nor in the middle of the road surface.
    void publish(Time t, const Place& car, const std::vector<Section>& road, const GroundField& field, std::vector<Thing>& out) const;

private:
    struct Post {
        uint32_t id;
        SightedPlace place;
        double face = 0;                   ///< Direction its front looks to: back at us when we saw it first
        float belief = 0;                  ///< That it exists
        int   looks = 0;
        Time  seen = 0;
        Place from = {};                   ///< Where we were when its distance was last measured
        float weight = 0, top = 0;         ///< Upper end [m]
        float plate_weight = 0, plate_bottom = 0, plate_width = 0;
        float is_sign = 0, is_lamp = 0, is_mast = 0;
        std::vector<Place> looks_from = {};                       ///< Where we were in its looks, h = direction in which it was seen
    };
    static bool settled(const Post& p);
    struct Light {
        uint32_t id;
        SightedPlace place;
        double face = 0;
        float belief = 0;
        int   looks = 0;
        Time  seen = 0;
        Place from = {};
        float left = 0, right = 0, straight = 0;                  ///< Votes for its arrow
        ColourKeeper colour;
        bool  coloured = false;                                   ///< It has shown us its face
        bool  dark = false;                                       ///< At its last look
        Place last = {};                                          ///< Where we were then
        Thing::Sight sight = {};                                  ///< In its last look
        Time  born = 0;
        LightColour hint = LightColour::UNKNOWN;                  ///< Red or green if it looked like that last, however unsure
    };
    void lights(Time t, const Place& car, const SightPlane& sight, const SceneLook& look, const std::vector<Upright>& all,
                const std::vector<Track>& tracks, uint32_t& next_id);
    void masts(Time t, const Place& car, const SightPlane& sight, const SceneLook& look, const std::vector<Upright>& all, uint32_t& next_id);

    std::vector<Post>  posts_;
    std::vector<Light> lights_;
    uint32_t ours_ = 0, wanted_ = 0;                              ///< Light for us, and the one that seems to be it
    Time     wanted_since_ = 0;
    float    lens_ = 1.25f;                                       ///< Its height [m]
};

} // namespace world
} // namespace miles

#endif
