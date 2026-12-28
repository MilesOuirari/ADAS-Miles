#ifndef MILES_DRIVE_TRIP_FIELDS_HPP
#define MILES_DRIVE_TRIP_FIELDS_HPP

/// @file trip_fields.hpp
/// @brief Records of numbers as differences to the record before. One description for writing and reading.

#include "miles/types.hpp"
#include "range_coder.hpp"
#include "trip_format.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace miles {

/// Stored numbers stay below 2^38, so sums and differences fit the number code.
constexpr int64_t kLargest = int64_t{1} << 38;

/// The last value of a field and how it changed, to predict the next one.
struct Cell { int64_t last = 0, change = 0; bool known = false; };

/**
 * Walks through the fields of a record in a fixed order. Every field has its own
 * learned model; only the difference to the prediction is stored. While reading,
 * the members are filled in instead.
 */
template <class Coder>
class Fields {
public:
    Fields(Coder& coder, std::vector<NumberModel>& models) : c_(coder), models_(models) {}

    /// `cells` holds the record to compare with, and afterwards the new one.
    void begin(std::vector<Cell>& cells) { cells_ = &cells; at_ = 0; }

    void whole(int64_t& v, bool steady_change = false) {
        if (models_.size() <= at_) models_.resize(at_ + 1);
        if (cells_->size() <= at_) cells_->resize(at_ + 1);
        Cell& cell = (*cells_)[at_];
        // First values are large. A common model for them keeps the others tuned to changes.
        NumberModel& m = cell.known ? models_[at_] : first_values_;
        ++at_;
        const int64_t expected = steady_change ? limit(cell.last + cell.change) : cell.last;
        int64_t difference = v - expected;
        codeNumber(c_, m, difference);
        if (Coder::kReading) v = limit(expected + difference);
        cell.change = cell.known ? v - cell.last : 0;
        cell.known = true;
        cell.last = v;
    }
    /// A finite number, rounded to multiples of `step`.
    template <class Real>
    void number(Real& v, double step, bool steady_change = false) {
        int64_t q = Coder::kReading ? 0 : quantised(static_cast<double>(v) / step);
        whole(q, steady_change);
        if (Coder::kReading) v = static_cast<Real>(static_cast<double>(q) * step);
    }
    /// The same for things that stand still: as long as only the noise of the measurement moves it, the old value stays.
    template <class Real>
    void calm(Real& v, double step) {
        const bool known = at_ < cells_->size() && (*cells_)[at_].known;
        const double old = known ? static_cast<double>((*cells_)[at_].last) : 0;
        if (!Coder::kReading && known && std::fabs(static_cast<double>(v) / step - old) < 1) v = static_cast<Real>(old * step);
        number(v, step);
    }
    /// A number that may be infinite = unknown.
    void maybe(float& v, double step) {
        bool known = std::isfinite(v);
        flag(known);
        if (known) number(v, step);
        else { skip(); if (Coder::kReading) v = kInf; }
    }
    /// Stored as 1/v: exact when small, unknown when very large.
    void inverse(float& v, double step) {
        float i = !Coder::kReading && std::isfinite(v) ? 1.0f / std::max(v, 0.01f) : 0.0f;
        number(i, step);
        if (Coder::kReading) v = i > 0 ? 1.0f / i : kInf;
    }
    void flag(bool& v) {
        int64_t q = v;
        whole(q);
        if (Coder::kReading) { if (q < 0 || q > 1) c_.fail(); v = q == 1; }
    }
    template <class Enum>
    void choice(Enum& v, int count) {
        int64_t q = static_cast<int64_t>(v);
        whole(q);
        if (Coder::kReading) { if (q < 0 || q >= count) { c_.fail(); q = 0; } v = static_cast<Enum>(q); }
    }
    void count(uint32_t& v) {
        int64_t q = v;
        whole(q);
        if (Coder::kReading) { if (q < 0 || q > UINT32_MAX) { c_.fail(); q = 0; } v = static_cast<uint32_t>(q); }
    }
    void integer(int& v, int lowest, int highest) {
        int64_t q = std::clamp(v, lowest, highest);
        whole(q);
        if (Coder::kReading) { if (q < lowest || q > highest) { c_.fail(); q = lowest; } v = static_cast<int>(q); }
    }
    /// Seconds in whole milliseconds after `begin`.
    void time(Time& t, int64_t begin = 0, bool steady_change = false) {
        int64_t q = Coder::kReading || !std::isfinite(t) ? 0 : toMs(std::clamp(t, -1e8, 1e8)) - begin;
        whole(q, steady_change);
        if (Coder::kReading) t = static_cast<double>(begin + q) / 1000.0;
    }

    /// Leaves out one field of the record.
    void skip() { ++at_; if (cells_->size() < at_) cells_->resize(at_); }

private:
    static int64_t limit(int64_t v) { return std::clamp(v, -kLargest, kLargest); }
    static int64_t quantised(double v) {
        return std::isfinite(v) ? static_cast<int64_t>(std::llround(std::clamp(v, -1e11, 1e11))) : 0;
    }

    Coder& c_;
    std::vector<NumberModel>& models_;
    NumberModel first_values_;
    std::vector<Cell>* cells_ = nullptr;
    size_t at_ = 0;
};

} // namespace miles

#endif
