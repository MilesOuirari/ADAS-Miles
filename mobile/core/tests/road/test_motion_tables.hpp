#ifndef MILES_TEST_MOTION_TABLES_HPP
#define MILES_TEST_MOTION_TABLES_HPP

/// The .csv files of a recorded drive (tools/drive/prepare_drive.py).

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace recorded {

using Table = std::vector<std::vector<double>>;

/// All rows after the headline; the first column is the time.
inline Table table(const std::string& path) {
    Table rows;
    std::ifstream f(path);
    std::string line, cell;
    std::getline(f, line);
    while (std::getline(f, line)) {
        std::vector<double> r;
        std::stringstream s(line);
        while (std::getline(s, cell, ',')) r.push_back(std::strtod(cell.c_str(), nullptr));
        if (!r.empty()) rows.push_back(r);
    }
    return rows;
}

/// A column at any time, between two rows in proportion.
inline double value(const Table& t, double when, size_t column) {
    auto after = std::lower_bound(t.begin(), t.end(), when, [](const std::vector<double>& r, double x) { return r[0] < x; });
    if (after == t.begin()) return t.front()[column];
    if (after == t.end()) return t.back()[column];
    const auto& b = *after;
    const auto& a = *(after - 1);
    return a[column] + (when - a[0]) / (b[0] - a[0]) * (b[column] - a[column]);
}

} // namespace recorded

#endif
