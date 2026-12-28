#ifndef MILES_WORLD_GROUND_FIELD_HPP
#define MILES_WORLD_GROUND_FIELD_HPP

#include "sight_plane.hpp"
#include <array>
#include <vector>

namespace miles {
namespace world {

/// A place and direction on the road, counted from where the map began. u ahead, v right, h clockwise.
struct Place {
    double u = 0, v = 0, h = 0;
    /// From the vehicle at this place to the map, and back.
    void out(double x, double y, double& mu, double& mv) const;
    void in(double mu, double mv, double& x, double& y) const;
};

/// What stands on the ground, as far as the field keeps it. BEHIND: a house whose foot is hidden by
/// something in front of it, so that its distance is a guess.
enum class Solid : uint8_t { HOUSE, WALL, BUSH, BEHIND, COUNT };

/**
 * The ground around the car as cells that collect evidence.
 *
 * Every look adds to a cell what it shows there, near looks much more than far ones: an error of
 * the camera angle of a third of a degree moves a point by 0.5 m at 10 m and by 8 m at 40 m. The sum
 * is limited, so what was seen from far is soon replaced when we come closer.
 * The field lies along our direction when it is laid. When we turn it is laid anew.
 */
class GroundField {
public:
    static constexpr float kCell = 0.4f;
    static constexpr int   kRows = 250, kColumns = 150;           ///< 100 m x 60 m
    static constexpr int   kBehind = 50;                          ///< Rows behind the lens
    static constexpr float kFarthest = 60;                        ///< Beyond this a look says nothing about the ground [m]
    static constexpr int   kGround = 6;                           ///< Surfaces that lie flat: ROAD to GREEN

    GroundField() { reset(); }
    void reset();
    /// Brings the field below a car at `car`, which has driven on by `way` metres.
    void follow(const Place& car, float way, float seconds);
    /// Adds one label field.
    void enter(const Place& car, const SightPlane& sight, const SceneLook& look);
    /// Something stands with its foot at that distance along a ray, `tall` metres high.
    void stand(Solid what, double u, double v, float weight, float tall);
    /// To be called after the changes above and before the questions below.
    void settle();

    /// Share of surface to drive on, 0..1, and how much was seen, at a place of the map.
    struct Sample { float road, seen; };
    Sample sample(double u, double v) const;
    /// Kind of ground there, OTHER if not known.
    Surface kind(double u, double v) const;
    /// Something standing there: weight and height.
    struct Standing { float weight, tall; };
    Standing solid(Solid what, double u, double v) const;
    /// Places where most of it stands, strongest first, at least `apart` metres from each other.
    struct Peak { double u, v; float weight, tall; };
    std::vector<Peak> peaks(Solid what, float least, float apart) const;

    void draw(GroundMap& out) const;                              ///< Contents
    void place(const Place& car, GroundMap& out) const;           ///< Where it lies seen from the car
    uint32_t version() const { return version_; }

private:
    struct Cell {
        std::array<float, kGround> ground;
        std::array<float, static_cast<size_t>(Solid::COUNT)> solid, tall;    ///< tall: sum of weight * height
    };
    struct Point { float r, c; };                                 ///< In cells, middle of the first cell = 0
    Point toCells(double u, double v) const;
    void shift(int rows, int columns);
    void turn(const Place& car);
    bool inside(int r, int c) const { return r >= 0 && c >= 0 && r < kRows && c < kColumns; }
    static size_t index(int r, int c) { return static_cast<size_t>(r * kColumns + c); }

    Place    corner_;                                             ///< Of cell (0, 0) with the direction of the rows
    double   cos_ = 1, sin_ = 0;
    std::vector<Cell>  cells_, spare_;
    std::vector<float> road_, seen_;                              ///< Sums of the cells for quick questions
    bool     laid_ = false;
    uint32_t version_ = 0;
};

} // namespace world
} // namespace miles

#endif
