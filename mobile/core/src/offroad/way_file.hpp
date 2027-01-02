#ifndef MILES_OFFROAD_WAY_FILE_HPP
#define MILES_OFFROAD_WAY_FILE_HPP

/**
 * @file way_file.hpp
 * @brief The recorded way on the disk: 40 bytes per point, each with a check sum, always appended and never changed.
 *
 * A record that was cut off by a crash or a full disk does not fit its check sum and is left out; everything before it counts.
 *
 *   head    "MILESWAY", version, size of a record, begin of the way [ms since 1970], check sum
 *   point   kind 1, flags, check sum, x, y, down, sigma, side, nose, driven, fix, number of the record that leads back from here
 *   map     kind 2, 0, check sum, height of the start, latitude, longitude, turn, x, y: where the axes of the way lie on the map
 *   now     kind 3, flags, check sum, height climbed, number of the point where the way back began, of the point next to the car
 */

#include "offroad/way_points.hpp"
#include <cstdio>
#include <mutex>
#include <string>

namespace miles::offroad {

/// Where the axes of the way lie on the map: metres north and east of a place -> way axes.
struct WayOnMap {
    bool   known = false;
    MapMetres map;
    Flat   way;
    float  altitude = NAN;                          ///< Of the start [m], not a number = not known
};

/// What a drive was doing when it ended; the last one in the file counts.
struct WayNow {
    bool    back = false;                           ///< On the way back
    float   climbed = NAN;                          ///< Height against the start [m]
    int32_t end = -1, at = -1;                      ///< Points: where the way back began, or the one the next follows; next to the car
    bool    newest = false;                         ///< No point was recorded after this
};

/**
 * add() only notes down and never waits, save() writes: a slow flash may hold it for seconds, and nobody who wants to draw the way or
 * press a button may wait for that. save() from one thread, the rest from any one thread at a time.
 */
class WayFile {
public:
    WayFile() = default;
    ~WayFile() { close(true); }
    WayFile(const WayFile&) = delete;
    WayFile& operator=(const WayFile&) = delete;

    /// Reads what is there and goes on behind it. False: cannot be written; what could be read is there all the same.
    bool open(const std::string& path, std::vector<Mark>& marks, WayOnMap& place, WayNow& now);
    bool open(const std::string& path, std::vector<Mark>& marks, WayOnMap& place) { WayNow now; return open(path, marks, place, now); }
    void close(bool keep);
    void beginAgain();                              ///< Empties the file with the next save()
    void add(const Mark& mark);
    void add(const WayOnMap& place);
    void add(const WayNow& now);
    /// Writes what was noted down. What does not fit on the disk now is tried again later.
    bool save();

private:
    using Record = std::array<unsigned char, 40>;
    void put(Record r);
    bool write(bool patient);
    bool create();
    uint32_t numberOf(int32_t mark) const { return mark >= 0 && static_cast<size_t>(mark) < number_.size() ? number_[static_cast<size_t>(mark)] : 0; }

    std::mutex disk_;                               ///< For what belongs to the disk; held while it works
    std::string path_;
    FILE* file_ = nullptr;
    size_t written_ = 0;                            ///< Whole records in the file

    std::mutex notes_;                              ///< For the rest; never held while the disk works
    bool   open_ = false, again_ = false;
    std::vector<Record> waiting_;                   ///< Not on the disk yet
    uint32_t next_ = 0;                             ///< Number of the next record
    std::vector<uint32_t> number_;                  ///< Record of each point
    int    patience_ = 0;                           ///< After a failure: so many records until the next attempt
};

} // namespace miles::offroad

#endif
