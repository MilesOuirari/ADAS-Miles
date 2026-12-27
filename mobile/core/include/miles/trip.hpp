#ifndef MILES_TRIP_HPP
#define MILES_TRIP_HPP

#include "miles/motion.hpp"
#include "miles/source.hpp"
#include <memory>

namespace miles {

/**
 * Writes a trip to a compact file. The file consists of small checked chunks
 * that are appended, so a crash or an empty battery loses at most two seconds.
 * It never contains pictures, faces or number plates.
 */
class TripWriter {
public:
    TripWriter();
    ~TripWriter();

    /// `info_json` is stored as it is (start time, app version, car). Refuses to overwrite.
    bool open(const std::string& path, const std::string& info_json);
    void state(const LiveState& s);          ///< Any rate; stored about 10 times per second
    void gps(const GpsFix& fix);
    void imu(Time t, const Vec3& accel, const Vec3& gyro);   ///< Stored averaged at 20 per second
    void pressure(Time t, float hpa);
    bool close();                            ///< False if anything could not be written
    bool failed() const;                     ///< For example storage full

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Reads a trip for the 3D replay. Damaged or cut files play up to the last good
/// chunk; anything else in the file is treated as untrusted input.
class TripReader : public StateSource {
public:
    TripReader();
    ~TripReader() override;

    bool        open(const std::string& path);
    float       duration() const;            ///< [s]
    std::string info() const;
    bool        stateAt(Time t, LiveState& out) override;   ///< t = seconds since start, interpolated

    struct Moment { float t = 0; AlertKind kind = AlertKind::NONE; };
    std::vector<Moment> moments() const;     ///< Start of every alert, for the time line

    /// Copy for sharing. With `keep_places` false all positions, headings and the
    /// absolute time are removed.
    static bool exportCopy(const std::string& from, const std::string& to, bool keep_places,
                           float t_begin, float t_end);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
