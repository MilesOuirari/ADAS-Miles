#include "offroad/way_file.hpp"
#include <chrono>
#include <cstring>
#include <filesystem>

namespace miles::offroad {
namespace {

constexpr char     kMagic[8] = {'M', 'I', 'L', 'E', 'S', 'W', 'A', 'Y'};
constexpr uint16_t kVersion = 1;
constexpr size_t   kRecord = 40;
constexpr uint8_t  kPoint = 1, kMap = 2, kNow = 3;
constexpr uint8_t  kEstimated = 1, kGap = 2, kAlone = 4, kTorn = 8;
constexpr uint8_t  kBack = 1;
constexpr int      kPatience = 20;                  ///< After a failure [records]
constexpr uintmax_t kMost = 200u << 20;             ///< A file above this is not one of ours [bytes]

/// As they lie in the file. Every phone and desktop this runs on puts the low byte first.
struct Head { char magic[8]; uint16_t version, size; uint8_t began[8], spare[18]; uint16_t check; };        // began: read in WayFile.kt
struct Point { uint8_t kind, flags; uint16_t check; float x, y, down, sigma, side, nose, driven, fix; int32_t before; };
struct Place { uint8_t kind, flags; uint16_t check; float altitude; double lat, lon, turn; float x, y; };
struct Now   { uint8_t kind, flags; uint16_t check; float climbed; int32_t end, at; uint8_t spare[24]; };
static_assert(sizeof(Head) == kRecord && sizeof(Point) == kRecord && sizeof(Place) == kRecord && sizeof(Now) == kRecord, "the file has records of 40 bytes");

/// CRC-16 (CCITT). Begins with the number of the record, so that one in a wrong place is noticed too.
uint16_t sum(const unsigned char* p, size_t n, uint32_t number) {
    uint32_t c = 0xffff ^ (number & 0xffff) ^ (number >> 16);
    for (size_t i = 0; i < n; ++i) {
        c ^= static_cast<uint32_t>(p[i]) << 8;
        for (int k = 0; k < 8; ++k) c = c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1;
        c &= 0xffff;
    }
    return static_cast<uint16_t>(c);
}
template <class T> std::array<unsigned char, kRecord> bytes(const T& v) {
    std::array<unsigned char, kRecord> r;
    std::memcpy(r.data(), &v, kRecord);
    return r;
}
template <class T> T from(const unsigned char* p) { T v; std::memcpy(&v, p, kRecord); return v; }

bool whole(const unsigned char* p, uint32_t number) {
    unsigned char r[kRecord];
    std::memcpy(r, p, kRecord);
    uint16_t check;
    std::memcpy(&check, r + 2, 2);
    r[2] = r[3] = 0;
    return sum(r, kRecord, number) == check;
}

} // namespace

bool WayFile::open(const std::string& path, std::vector<Mark>& marks, WayOnMap& place, WayNow& now) {
    close(true);
    marks.clear();
    place = {};
    now = {};
    const std::lock_guard<std::mutex> disk(disk_), notes(notes_);
    patience_ = 0;
    path_ = path;
    if (path.empty()) return false;

    std::vector<unsigned char> all;
    std::error_code error;
    const uintmax_t size = std::filesystem::file_size(path, error);
    if (!error && size >= kRecord && size < kMost) {
        if (FILE* f = std::fopen(path.c_str(), "rb")) {
            all.resize(static_cast<size_t>(size));
            all.resize(std::fread(all.data(), 1, all.size(), f));
            std::fclose(f);
        }
    }
    bool ours = false;
    if (all.size() >= kRecord) {
        const Head h = from<Head>(all.data());
        ours = !std::memcmp(h.magic, kMagic, 8) && h.version == kVersion && h.size == kRecord && sum(all.data(), kRecord - 2, 0) == h.check;
    }
    if (ours) {
        written_ = all.size() / kRecord;
        std::vector<int32_t> point(written_, -1);               // point of each record; of a broken one: the last one before it
        bool hole = false;
        for (size_t i = 1; i < written_; ++i) {
            const unsigned char* p = all.data() + i * kRecord;
            point[i] = static_cast<int32_t>(marks.size()) - 1;
            if (!whole(p, static_cast<uint32_t>(i))) { hole = true; continue; }
            if (p[0] == kPoint) {
                const Point r = from<Point>(p);
                if (!std::isfinite(r.x) || !std::isfinite(r.y)) { hole = true; continue; }
                Mark m;
                m.p.x = r.x; m.p.y = r.y; m.p.down = r.down; m.p.sigma = r.sigma; m.p.side = r.side; m.p.nose = r.nose;
                m.p.estimated = (r.flags & kEstimated) != 0;
                m.p.gap = (r.flags & kGap) != 0 || hole;
                m.alone = (r.flags & kAlone) != 0;
                m.torn = (r.flags & kTorn) != 0 || hole;
                m.driven = r.driven;
                m.fix = r.fix;
                m.before = r.before > 0 && r.before < static_cast<int32_t>(i) ? point[static_cast<size_t>(r.before)] : marks.empty() ? -1 : static_cast<int32_t>(marks.size()) - 1;
                hole = false;
                now.newest = false;
                point[i] = static_cast<int32_t>(marks.size());
                number_.push_back(static_cast<uint32_t>(i));
                marks.push_back(m);
            } else if (p[0] == kMap) {
                const Place r = from<Place>(p);
                if (!std::isfinite(r.lat) || !std::isfinite(r.lon) || !std::isfinite(r.turn) || std::fabs(r.lat) > 90) continue;
                place.known = true;
                place.map.begin(r.lat, r.lon);
                place.way = {r.turn, static_cast<double>(r.x), static_cast<double>(r.y)};
                place.altitude = r.altitude;
            } else if (p[0] == kNow) {
                const Now r = from<Now>(p);
                const auto mark = [&](int32_t n) { return n > 0 && n <= static_cast<int32_t>(i) ? point[static_cast<size_t>(n)] : -1; };
                now.back = (r.flags & kBack) != 0;
                now.climbed = r.climbed;
                now.end = mark(r.end);
                now.at = mark(r.at);
                now.newest = true;
            }
        }
        // What was cut off goes away, so that the next record begins where one has to begin.
        if (all.size() % kRecord) std::filesystem::resize_file(path, written_ * kRecord, error);
        file_ = error && all.size() % kRecord ? nullptr : std::fopen(path.c_str(), "r+b");
        if (file_ && std::fseek(file_, 0, SEEK_END) != 0) { std::fclose(file_); file_ = nullptr; }
        next_ = static_cast<uint32_t>(written_);
        open_ = file_ != nullptr;
        if (file_) std::setvbuf(file_, nullptr, _IONBF, 0);
        return open_;
    }
    next_ = 1;
    return open_ = create();
}

/// An empty way, from now on.
bool WayFile::create() {
    if (file_) std::fclose(file_);
    written_ = 0;
    file_ = std::fopen(path_.c_str(), "wb");
    if (!file_) return false;
    std::setvbuf(file_, nullptr, _IONBF, 0);
    Head h{};
    std::memcpy(h.magic, kMagic, 8);
    h.version = kVersion;
    h.size = kRecord;
    const int64_t began = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::memcpy(h.began, &began, 8);
    const auto r = bytes(h);
    h.check = sum(r.data(), kRecord - 2, 0);
    written_ = std::fwrite(&h, kRecord, 1, file_);
    if (written_ == 1) return true;
    std::fclose(file_);                             // not even that fits: the way lives in memory
    file_ = nullptr;
    return false;
}

void WayFile::beginAgain() {
    const std::lock_guard<std::mutex> notes(notes_);
    if (!open_) return;
    again_ = true;
    waiting_.clear();
    number_.clear();
    next_ = 1;
    patience_ = 0;
}

bool WayFile::save() { return write(true); }

bool WayFile::write(bool patient) {
    const std::lock_guard<std::mutex> disk(disk_);
    std::vector<Record> take;
    bool again;
    {
        const std::lock_guard<std::mutex> notes(notes_);
        if (!open_ || (patient && patience_ > 0) || (waiting_.empty() && !again_)) return open_;
        take.swap(waiting_);
        again = again_;
        again_ = false;
    }
    size_t done = 0;
    bool fine = true;
    if (again) fine = create();
    // Always from the end of the last whole record: a part of one may be there from an attempt that failed.
    if (file_ && !take.empty() && std::fseek(file_, static_cast<long>(written_ * kRecord), SEEK_SET) == 0) {
        done = std::fwrite(take.data(), kRecord, take.size(), file_);
        fine = std::fflush(file_) == 0;
        std::clearerr(file_);
        written_ += done;
    }
    if (done == take.size() && fine) return true;
    const std::lock_guard<std::mutex> notes(notes_);
    patience_ = kPatience;
    if (again_) return false;                       // a new way meanwhile: what is left belongs to the old one
    again_ = again && !file_;
    waiting_.insert(waiting_.begin(), take.begin() + static_cast<std::ptrdiff_t>(done), take.end());
    return false;
}

void WayFile::put(Record r) {
    const uint32_t number = next_++;
    r[2] = r[3] = 0;
    const uint16_t check = sum(r.data(), kRecord, number);
    std::memcpy(r.data() + 2, &check, 2);
    waiting_.push_back(r);
    if (patience_ > 0) --patience_;
}

void WayFile::add(const Mark& m) {
    const std::lock_guard<std::mutex> notes(notes_);
    if (!open_) return;
    Point r{};
    r.kind = kPoint;
    r.flags = static_cast<uint8_t>((m.p.estimated ? kEstimated : 0) | (m.p.gap ? kGap : 0) | (m.alone ? kAlone : 0) | (m.torn ? kTorn : 0));
    r.x = m.p.x; r.y = m.p.y; r.down = m.p.down; r.sigma = m.p.sigma; r.side = m.p.side; r.nose = m.p.nose;
    r.driven = m.driven;
    r.fix = m.fix;
    r.before = static_cast<int32_t>(numberOf(m.before));
    number_.push_back(next_);
    put(bytes(r));
}

void WayFile::add(const WayNow& now) {
    const std::lock_guard<std::mutex> notes(notes_);
    if (!open_) return;
    Now r{};
    r.kind = kNow;
    r.flags = now.back ? kBack : 0;
    r.climbed = now.climbed;
    r.end = static_cast<int32_t>(numberOf(now.end));
    r.at = static_cast<int32_t>(numberOf(now.at));
    put(bytes(r));
}

void WayFile::add(const WayOnMap& place) {
    const std::lock_guard<std::mutex> notes(notes_);
    if (!open_ || !place.known) return;
    Place r{};
    r.kind = kMap;
    r.altitude = place.altitude;
    r.lat = place.map.lat; r.lon = place.map.lon; r.turn = place.way.turn;
    r.x = static_cast<float>(place.way.x); r.y = static_cast<float>(place.way.y);
    put(bytes(r));
}

void WayFile::close(bool keep) {
    if (keep) write(false);
    const std::lock_guard<std::mutex> disk(disk_), notes(notes_);
    if (file_) std::fclose(file_);
    file_ = nullptr;
    std::error_code error;
    if (!keep && !path_.empty()) std::filesystem::remove(path_, error);
    path_.clear();
    waiting_.clear();
    number_.clear();
    written_ = 0;
    next_ = 0;
    open_ = again_ = false;
}

} // namespace miles::offroad
