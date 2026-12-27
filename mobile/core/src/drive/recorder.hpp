#ifndef MILES_DRIVE_RECORDER_HPP
#define MILES_DRIVE_RECORDER_HPP

#include "miles/trip.hpp"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <variant>
#include <vector>

namespace miles {

/// One accelerometer and gyroscope sample.
struct InertialSample { Time t = 0; Vec3 accel, gyro; };
struct PressureSample { Time t = 0; float hpa = 0; };

/**
 * Writes a trip on its own thread. Callers only copy their data into a queue,
 * so slow storage never holds up sensors, camera or display.
 */
class Recorder {
public:
    ~Recorder() { stop(); }

    bool start(const std::string& path, const std::string& info_json);
    /// Writes the rest. False if nothing was running or anything is missing.
    bool stop();
    bool running() const { return running_; }

    using Item = std::variant<LiveState, GpsFix, InertialSample, PressureSample>;
    void add(Item item);

private:
    void work();

    std::mutex              control_;            ///< start() against stop()
    std::atomic<bool>       running_{false};
    std::thread             thread_;
    TripWriter              writer_;             ///< Belongs to the thread while it runs
    std::mutex              mutex_;              ///< Protects the rest
    std::condition_variable wake_;
    std::vector<Item>       queue_;
    bool                    stopping_ = false, lost_ = false;
};

} // namespace miles

#endif
