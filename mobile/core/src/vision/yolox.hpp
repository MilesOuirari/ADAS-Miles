#ifndef MILES_VISION_YOLOX_HPP
#define MILES_VISION_YOLOX_HPP

#include "miles/types.hpp"
#include "letterbox.hpp"

/// From the raw numbers of a YOLOX network to a clean list of road users.
namespace miles::yolox {

constexpr int kValues = 85;                ///< Per cell: x, y, width, height, any object, 80 COCO classes

/// Number of cells for an input size; the network looks in steps of 8, 16 and 32 pixels.
int cells(int width, int height);

/**
 * The part of the picture for the first look: all of it, or, if the picture is
 * higher than the shape of the input (phone held upright), a band of full width
 * around the horizon. Sky and dashboard would only cost resolution.
 */
Part wholeView(int picture_width, int picture_height, int width, int height, float horizon);

/// `wanted` grown to the shape of the input, so that nothing is spent on padding.
Part enlargedView(const Box& wanted, int picture_width, int picture_height, int width, int height);

/// One pass of the network over a part of the picture.
struct Look {
    Part  part;
    float step = 1;                        ///< Picture pixels per network pixel
    bool  crop = false;                    ///< The enlarged view of the road ahead
};

/// Adds everything that scores high enough, as boxes in picture pixels.
void decode(const float* output, int width, int height, const Look& look, std::vector<Detection>& found);

/// Keeps one box per road user. A car also reported as truck or bus is one road
/// user. Neighbouring cells see the same edges with independent errors, so close
/// boxes are averaged, which makes sizes steadier from picture to picture.
void suppress(std::vector<Detection>& found);

/**
 * Joins the clean results of the whole picture and of the enlarged view. Small
 * objects are measured better in the enlarged view; those cut by its edge count
 * only as seen in the whole picture. The result replaces `whole`.
 */
void merge(std::vector<Detection>& whole, const std::vector<Detection>& crop, const Part& part, float step,
           int picture_width, int picture_height);

/// Last step: only one vehicle stays on every spot of the road, riders and their
/// two-wheeler become one, the own car goes, boxes end at the picture border and
/// are marked if they touch it or the edge of `part`.
void finish(std::vector<Detection>& found, const Part& part, int picture_width, int picture_height);

/// Shared area as a part of the joint area.
float overlap(const Box& a, const Box& b);

} // namespace miles::yolox

#endif
