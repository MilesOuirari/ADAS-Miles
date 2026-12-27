#ifndef MILES_DRIVE_RANGE_CODER_HPP
#define MILES_DRIVE_RANGE_CODER_HPP

/**
 * @file range_coder.hpp
 * @brief Adaptive binary range coder: values that hardly change cost almost no space.
 *
 * RangeWriter and RangeReader have the same members, so one template describes
 * a data layout for both directions. The reader accepts any bytes: it never
 * reads outside its buffer, and ok() tells whether the data made sense.
 */

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace miles {

/// Learned probability of a bit being 0. Learns fast at first, steadily later.
class BitModel {
public:
    uint32_t zero() const { return kOne - kFloor < p_ ? kOne - kFloor : p_ < kFloor ? kFloor : p_; }
    void learn(bool bit) {
        const int rate = 2 + seen_ / 4;
        if (seen_ < 12) ++seen_;
        if (bit) p_ -= p_ >> rate; else p_ += (kOne - p_) >> rate;
    }
    static constexpr int      kBits = 15;
    static constexpr uint32_t kOne  = 1u << kBits;

private:
    static constexpr uint32_t kFloor = 64;
    uint32_t p_ = kOne / 2;
    uint8_t  seen_ = 0;
};

class RangeWriter {
public:
    static constexpr bool kReading = false;

    void bit(BitModel& m, bool& b) {
        const uint32_t bound = (range_ >> BitModel::kBits) * m.zero();
        if (b) { low_ += bound; range_ -= bound; } else { range_ = bound; }
        m.learn(b);
        while (range_ < kLimit) { range_ <<= 8; shift(); }
    }
    /// The lowest `n` bits of `v`, all equally likely.
    void bits(uint64_t& v, int n) {
        while (n-- > 0) {
            range_ >>= 1;
            if ((v >> n) & 1) low_ += range_;
            while (range_ < kLimit) { range_ <<= 8; shift(); }
        }
    }
    bool ok() const { return true; }
    void fail() {}

    /// Ends the stream and returns its bytes.
    std::vector<uint8_t> finish() {
        for (int i = 0; i < 5; ++i) shift();
        return std::move(out_);
    }

private:
    static constexpr uint32_t kLimit = 1u << 24;

    void shift() {
        if (low_ < 0xFF000000u || low_ > 0xFFFFFFFFu) {      // no carry can follow any more
            const uint8_t carry = static_cast<uint8_t>(low_ >> 32);
            for (; pending_; --pending_, held_ = 0xFF) out_.push_back(static_cast<uint8_t>(held_ + carry));
            held_ = static_cast<uint8_t>(low_ >> 24);
        }
        ++pending_;
        low_ = (low_ & 0x00FFFFFFu) << 8;
    }

    std::vector<uint8_t> out_;
    uint64_t low_ = 0;
    uint32_t range_ = 0xFFFFFFFFu;
    uint64_t pending_ = 1;
    uint8_t  held_ = 0;
};

class RangeReader {
public:
    static constexpr bool kReading = true;

    RangeReader(const uint8_t* data, size_t size) : data_(data), size_(size) {
        for (int i = 0; i < 5; ++i) code_ = (code_ << 8) | next();
    }

    void bit(BitModel& m, bool& b) {
        const uint32_t bound = (range_ >> BitModel::kBits) * m.zero();
        b = code_ >= bound;
        if (b) { code_ -= bound; range_ -= bound; } else { range_ = bound; }
        m.learn(b);
        while (range_ < kLimit) { range_ <<= 8; code_ = (code_ << 8) | next(); }
    }
    void bits(uint64_t& v, int n) {
        v = 0;
        while (n-- > 0) {
            range_ >>= 1;
            const bool b = code_ >= range_;
            if (b) code_ -= range_;
            v = (v << 1) | (b ? 1u : 0u);
            while (range_ < kLimit) { range_ <<= 8; code_ = (code_ << 8) | next(); }
        }
    }
    bool ok() const { return !bad_; }
    void fail() { bad_ = true; }
    /// A complete stream uses exactly the bytes that were written.
    bool complete() const { return !bad_ && at_ == size_; }

private:
    static constexpr uint32_t kLimit = 1u << 24;

    uint32_t next() {
        if (at_ < size_) return data_[at_++];
        bad_ = true;
        return 0;
    }

    const uint8_t* data_;
    size_t   size_, at_ = 0;
    uint32_t code_ = 0, range_ = 0xFFFFFFFFu;
    bool     bad_ = false;
};

/// What was learned about one signed number that is usually zero or small.
struct NumberModel {
    static constexpr int kLengths = 40;      ///< Longest number: 2^40
    BitModel zero[2], sign, longer[kLengths], first[kLengths];
    bool     was_zero = false;
};

/// Codes `v` as sign, length and digits. Numbers must be below 2^40.
template <class Coder>
void codeNumber(Coder& c, NumberModel& m, int64_t& v) {
    bool zero = v == 0;
    c.bit(m.zero[m.was_zero], zero);
    m.was_zero = zero;
    if (zero) { v = 0; return; }

    bool negative = v < 0;
    c.bit(m.sign, negative);
    uint64_t size = static_cast<uint64_t>(negative ? -v : v);
    int digits = 0;                          // behind the leading 1
    if (!Coder::kReading) while (size >> (digits + 1)) ++digits;
    for (int i = 0;; ++i) {
        bool more = i < digits;
        c.bit(m.longer[i], more);
        if (!more) { digits = i; break; }
        if (i + 1 == NumberModel::kLengths) { c.fail(); v = 0; return; }
    }
    uint64_t rest = size;
    if (digits > 0) {
        bool high = (size >> (digits - 1)) & 1;
        c.bit(m.first[digits], high);
        c.bits(rest, digits - 1);
        if (Coder::kReading) size = (uint64_t{1} << digits) | (uint64_t{high} << (digits - 1)) | rest;
    } else if (Coder::kReading) {
        size = 1;
    }
    v = negative ? -static_cast<int64_t>(size) : static_cast<int64_t>(size);
}

} // namespace miles

#endif
