#ifndef MILES_DRIVE_SCENE_WORKER_HPP
#define MILES_DRIVE_SCENE_WORKER_HPP

#include "miles/surroundings.hpp"
#include "vision/second_look.hpp"
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace miles {

/**
 * Looks at the street with the scene network and keeps the map of the surroundings, on a thread of its own:
 * nobody who measures distances or warns ever waits for it. The vision thread only leaves what is known about
 * every picture, now and then together with the picture itself.
 */
class SceneWorker {
public:
    /// What is known about one picture, everything as the lens sees it.
    struct Moment {
        Time       t = 0;
        Intrinsics cam;
        CameraPose pose;
        EgoMotion  ego;
        LaneState  lanes;
        std::vector<Track> tracks;
        std::vector<SeenLight> lights;
        float      lens_offset = 0;       ///< Lens right of the middle of the car, to which the result belongs [m]
    };

    SceneWorker() = default;
    ~SceneWorker();
    SceneWorker(const SceneWorker&) = delete;
    SceneWorker& operator=(const SceneWorker&) = delete;

    /// Opens the network in the background. Empty path: only traffic lights come into the map.
    void open(const std::string& model_path, int threads);

    /// True if add() should bring a picture along: the network is ready, has nothing to do and rested long enough.
    bool wantsPicture(Time t, double interval) const;
    /// Moments must come in the order of time. The content of `picture` is taken away, another one comes back.
    void add(Moment moment, Image* picture = nullptr);

    /// Width of the pictures the network gets [px], closeups are cut out for it. 0 if ask() would refuse one of the time `t`:
    /// then nobody loses a turn by asking in vain.
    int width(Time t) const;
    /// A vehicle that may become dangerous matters more than the street: it is looked at before all that waits. False if the
    /// network is not ready, has not got to the last one yet, or did not rest long enough after it.
    bool ask(Closeup closeup);
    /// What it saw since the last call. The pictures in the closeups are gone.
    struct Answer { Closeup of; SceneLook look; };
    std::vector<Answer> answers();

    /// Latest map, null if nothing is known. Its time is honest: the caller moves it on.
    std::shared_ptr<const Surroundings> current() const;

    /// Forgets the map and everything that waits, also the result of a look that is not finished.
    void clear();
    /// Waits until everything is done. For recorded drives.
    void settle();

private:
    struct Job { Moment moment; bool picture = false; unsigned life = 0; };

    void work();
    void load(std::unique_lock<std::mutex>& lock);
    void look(const Job& job, std::unique_lock<std::mutex>& lock);
    void lookClose(std::unique_lock<std::mutex>& lock);
    void took(double seconds);
    double rest() const;
    bool takesCloseup(Time t) const;

    mutable std::mutex      mutex_;               ///< Protects everything except reader_, map_ and a picture in work
    std::condition_variable wake_, idle_;
    std::thread             thread_;
    std::deque<Job>         jobs_;
    Closeup                 closeup_;             ///< Waits if it has a track
    bool                    closeup_out_ = false; ///< Waits or is being looked at
    std::vector<Answer>     answers_;
    std::string             path_;
    int                     threads_ = 1, width_ = 0;
    bool                    load_ = false, ready_ = false, working_ = false, stop_ = false;
    bool                    picture_out_ = false; ///< Waits in jobs_ or is being looked at
    unsigned                life_ = 0;            ///< Counts clear()
    Time                    last_look_ = -1e18, last_close_ = -1e18;
    double                  pass_ = 0;            ///< Typical time of one look [s]
    bool                    settled_ = false;     ///< Somebody waits for every result: computing time does not matter
    std::shared_ptr<const Surroundings> result_;
    Image                   picture_;

    SceneReader     reader_;                      ///< Both belong to the thread
    SurroundingsMap map_;
    unsigned        map_life_ = 0;
};

} // namespace miles

#endif
