#ifndef MILES_VISION_USERS_HPP
#define MILES_VISION_USERS_HPP

#include "miles/surroundings.hpp"
#include "yolox.hpp"

/**
 * From the raw maps of the users network to road users with direction and size, and to traffic lights.
 * The network is a YOLOX with more branches; boxes, kinds and scores mean the same as in yolox.hpp.
 */
namespace miles::users {

/// One output of the network: the numbers of a cell stand together, rows from the top.
struct Map { const float* values = nullptr; int rows = 0, columns = 0; };

constexpr int kFields = 3;                 ///< The network looks in steps of 8, 16 and 32 pixels
constexpr int kBox = 4;                    ///< x, y, log width, log height
constexpr int kScore = 9;                  ///< Any object, person, bicycle, car, motorcycle, bus, train, lorry, traffic light
constexpr int kFace = 19;                  ///< 16 directions, logs of length, width, height
constexpr int kLight = 9;                  ///< Any light, five colours, arrow left, none, right

struct Maps {
    Map box[kFields], score[kFields], face[kFields];
    Map light_box, light_score;            ///< Step 8
};

/// Adds every road user that scores high enough, in picture pixels.
void decode(const Maps& maps, const yolox::Look& look, std::vector<Detection>& found);

/// Direction (not yet summed up, see yolox::direct) and size from the kFace numbers of a cell. Damaged ones set nothing.
void face(const float* values, Detection& d);

/// Adds every traffic light, still several times if several cells see it.
void decodeLights(const Maps& maps, const yolox::Look& look, std::vector<SeenLight>& found);

/// Keeps one entry per traffic light.
void suppressLights(std::vector<SeenLight>& found);

/// Joins the lights of the whole picture and of the enlarged view, which shows them larger. The result replaces `whole`.
void mergeLights(std::vector<SeenLight>& whole, const std::vector<SeenLight>& crop, const Part& part, float step,
                 int picture_width, int picture_height);

/// A colour counts only if the picture shows a lamp of that colour in the housing. The network knows where green sits
/// and says "green" for some dark housings, for example for the backs of lights. When it is `dark` street lamps, signs in
/// our headlights and windows look like lights as well: then only what shines in the colour of a signal keeps its colour.
void checkColours(const Image& image, std::vector<SeenLight>& lights, bool dark);

} // namespace miles::users

#endif
