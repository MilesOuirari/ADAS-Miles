#ifndef MILES_OFFROAD_GROUND_WATCH_HPP
#define MILES_OFFROAD_GROUND_WATCH_HPP

/**
 * @file ground_watch.hpp
 * @brief Runs the ground network on a thread of its own and collects what it sees. A slow network must never hold up the way back.
 */

#include "miles/slam.hpp"
#include "miles/terrain.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace miles::offroad {

class GroundWatch {
public:
    explicit GroundWatch(Slam& slam) : slam_(slam) {}
    ~GroundWatch() { stop(); }
    GroundWatch(const GroundWatch&) = delete;
    GroundWatch& operator=(const GroundWatch&) = delete;

    /// Opening the network takes seconds on a phone, so its own thread does it. `by_caller`: no thread, look() does the work.
    void start(const std::string& model, int threads, bool by_caller);
    void stop();
    void clear();                                   ///< The map, not the network
    void setTier(int tier) { tier_ = tier; }

    bool wants(Time t) const;
    void look(const Image& image, float horizon);
    /// While SLAM knows the place, about ten times a second.
    void drove(const SlamPose& pose, float shaking);
    /// With by_caller: enters looks whose picture SLAM has finished by now.
    void settle();

    std::shared_ptr<const TerrainSheet> sheet() const { return map_.sheet(); }
    bool  ready() const { return ready_; }
    float perSecond(Time t) const;

private:
    void work(const std::string& model, int threads);
    void read(const Image& image, float horizon, GroundLook& out);
    bool enter(const GroundLook& look);             ///< False: SLAM has not finished that picture yet
    double pause() const;                           ///< Between two looks [s]

    Slam& slam_;
    GroundReader reader_;                           ///< Used by the thread alone, or by the caller if there is none
    TerrainMap map_;
    std::mutex map_mutex_;
    mutable std::mutex mutex_;                      ///< For everything below
    std::condition_variable wake_;
    std::thread thread_;
    bool  ending_ = false, full_ = false, busy_ = false, by_caller_ = false;
    Image image_;
    float horizon_ = 0;
    Time  asked_ = -1e18, points_at_ = -1e18;       ///< Last look; last picture whose points were entered without the network
    std::deque<Time> looks_;                        ///< Of the last seconds
    std::deque<GroundLook> waiting_;                ///< Only with by_caller
    std::atomic<bool> ready_{false};
    std::atomic<int>  tier_{1};
    std::atomic<float> ms_{0};
};

} // namespace miles::offroad

#endif
