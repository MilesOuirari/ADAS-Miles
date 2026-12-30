#ifndef MILES_VISION_SECOND_LOOK_HPP
#define MILES_VISION_SECOND_LOOK_HPP

#include "growth.hpp"
#include "miles/surroundings.hpp"
#include <deque>

namespace miles {

/// A part of a picture for the scene network, with one vehicle in the middle.
struct Closeup {
    uint32_t track = 0;
    Time     t = 0;
    Box      box;                          ///< Of the vehicle, pixels of `cut`
    Image    cut;                          ///< Only colours
};

/**
 * Looks again at a vehicle that begins to become dangerous, before the driver is shouted at. Everything known about it comes
 * from the boxes of one network. Two other witnesses are asked whether they contradict:
 *
 *  - Does anything stand there? The scene network tells what every spot of the picture shows. Arrows, crosses and zebra
 *    crossings lie on the road: where the wheels of a vehicle would be, it sees nothing but road.
 *  - Does it come nearer? What comes nearer grows. The picture of a moment ago must be enlarged to fit the present one. A box
 *    that jumps to a neighbour, or suddenly holds two vehicles, grows; what is in it does not.
 *
 * Only a clear contradiction counts. No answer, a late one or an unsure one changes nothing: a warning is never held back
 * because nobody had time to look. Asked only when it matters, long before the warning, so nobody waits for the answer.
 */
class SecondLook {
public:
    void reset() { known_.clear(); }

    /// Remembers how the vehicles look. Once per picture, with tracks that were just measured in it.
    void remember(const Image& image, const std::vector<Track>& tracks);

    /// `alarming` of the tracks begin to become dangerous, the worst first. Measures how they grow, and says at which one the
    /// scene network should look now. `network`: width of the pictures it gets [px], 0 = not ready or at rest, then nobody is looked at.
    Closeup examine(const Image& image, const std::vector<const Track*>& alarming, float lens_to_bumper, int network);

    /// What the scene network saw in a closeup.
    void answer(uint32_t track, Time t, const Box& box, const SceneLook& look);

    /// Sets Track::refuted.
    void judge(Time t, std::vector<Track>& tracks);

    /// The witnesses, one by one. Contradicts, agrees or cannot tell.
    enum class Word : uint8_t { NONE, YES, NO };
    static Word stands(const SceneLook& look, const Box& box);
    static Word nears(const Patch& before, const Patch& now, float claimed);          ///< `claimed`: size now / size before if the closing speed is right

private:
    struct Said { Time t; bool no; };
    struct Known {
        uint32_t track = 0;
        Time     seen = 0, asked = -1e18, measured = -1e18;
        std::deque<Patch> looks;           ///< Of the last moments, oldest first
        std::deque<Said>  ground, growth;
        bool     lies = false, stays = false;                 ///< Contradicted by the ground, by the growth
    };
    Known* find(uint32_t track);
    static void say(std::deque<Said>& all, Time t, Word word, size_t keep);
    static int  balance(const std::deque<Said>& all, Time t, double defends);         ///< Contradictions minus agreements that count
    static bool against(const std::deque<Said>& all, Time t, bool already, double defends);

    std::vector<Known> known_;
};

} // namespace miles

#endif
