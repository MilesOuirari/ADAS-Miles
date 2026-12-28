#ifndef MILES_VIEW_NEUTRAL_HPP
#define MILES_VIEW_NEUTRAL_HPP

/**
 * @file neutral.hpp
 * @brief Bodies of road users of which nobody knows which end is the front.
 *
 * Seen from ahead and from behind they are the same: no lamps, no windscreen, no wheels that steer. The driver sees
 * that something stands or comes there, how large it is and how it lies on the road, and nothing that was not measured.
 */

#include "models.hpp"

namespace miles::view {

enum class NeutralId : uint8_t { CAR, LARGE, NARROW, COUNT };      ///< Cars; trucks and buses; two-wheelers
constexpr int kNeutralCount = static_cast<int>(NeutralId::COUNT);

/// The one that stands for a model. People look alike from all sides: they keep their figure.
NeutralId neutralFor(ModelId id);

/// Every one is the same after a half turn. One bone, no moving parts.
Model neutralModel(NeutralId id);

} // namespace miles::view

#endif // MILES_VIEW_NEUTRAL_HPP
