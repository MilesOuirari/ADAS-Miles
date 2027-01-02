#ifndef MILES_TESTS_OFFROAD_DRIVES_HPP
#define MILES_TESTS_OFFROAD_DRIVES_HPP

/// Recorded off-road drives for measuring. They never come into the repository: MILES_OFFROAD names their folder, without it these
/// tests say "skipped".

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace drives {

using Row = std::vector<double>;
using Table = std::vector<Row>;

inline Table table(const std::string& path) {
    Table rows;
    std::ifstream f(path);
    std::string line;
    std::getline(f, line);
    while (std::getline(f, line)) {
        Row r;
        const char* p = line.c_str();
        char* end = nullptr;
        while (*p) {
            const double v = std::strtod(p, &end);
            if (end == p) { r.push_back(0); while (*p && *p != ',') ++p; } else { r.push_back(v); p = end; }
            if (*p == ',') ++p;
        }
        if (!r.empty()) rows.push_back(r);
    }
    return rows;
}

/// Value of a column at `t`, straight between two rows.
inline double at(const Table& t, double when, size_t column) {
    if (t.empty()) return 0;
    size_t a = 0, b = t.size() - 1;
    if (when <= t[a][0]) return t[a][column];
    if (when >= t[b][0]) return t[b][column];
    while (b - a > 1) { const size_t m = (a + b) / 2; (t[m][0] <= when ? a : b) = m; }
    const double part = (when - t[a][0]) / (t[b][0] - t[a][0]);
    return t[a][column] + part * (t[b][column] - t[a][column]);
}

/// Null if there is none.
inline const char* folder() {
    const char* f = std::getenv("MILES_OFFROAD");
    if (!f || !*f) { std::printf("skipped: MILES_OFFROAD is not set\n"); return nullptr; }
    return f;
}

} // namespace drives

#endif
