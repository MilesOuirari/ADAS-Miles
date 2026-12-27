#include "trip_file.hpp"
#include "miles/log.hpp"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace miles {

bool ChunkFile::create(const std::string& path, bool replace) {
    if (isOpen()) return false;
    fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | (replace ? O_TRUNC : O_EXCL), 0600);
    size_ = 0;
    failed_ = false;
    if (fd_ < 0) logError("trip file: %s", std::strerror(errno));
    return isOpen();
}

bool ChunkFile::append(const Bytes& data) {
    if (!isOpen()) return false;
    size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = ::write(fd_, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += static_cast<size_t>(n);
    }
    // Without fsync an empty battery could lose half a minute.
    if (done < data.size() || ::fsync(fd_) != 0) {
        if (!failed_) logError("trip file: %s", std::strerror(errno));      // once, not for every chunk
        failed_ = true;
        // Anything written behind a broken chunk could never be read.
        if (::ftruncate(fd_, size_) != 0) close();
        return false;
    }
    size_ += static_cast<int64_t>(data.size());
    return true;
}

void ChunkFile::close() {
    if (isOpen()) ::close(fd_);
    fd_ = -1;
}

} // namespace miles
