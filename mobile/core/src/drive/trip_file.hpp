#ifndef MILES_DRIVE_TRIP_FILE_HPP
#define MILES_DRIVE_TRIP_FILE_HPP

#include "trip_format.hpp"

namespace miles {

/// Output file that only ever grows by complete chunks.
class ChunkFile {
public:
    ChunkFile() = default;
    ~ChunkFile() { close(); }
    ChunkFile(const ChunkFile&) = delete;
    ChunkFile& operator=(const ChunkFile&) = delete;

    bool create(const std::string& path, bool replace);
    bool isOpen() const { return fd_ >= 0; }
    /// Writes all of `data` through to the storage. After an error the file is
    /// cut back to its last good end.
    bool append(const Bytes& data);
    void close();

private:
    int     fd_ = -1;
    int64_t size_ = 0;
    bool    failed_ = false;
};

} // namespace miles

#endif
