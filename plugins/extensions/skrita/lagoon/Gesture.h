// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cmath>
#include <algorithm>
namespace SkritaLagoon {
// Closed lagoon has no outer command ring or invisible hit targets.
inline bool hub(double x, double y) { return std::hypot(x, y) <= 26; }
inline int sector(double x, double y) {
    const double r = std::hypot(x, y);
    if (r < 40 || r > 196 || x < 0 || y > 0) return -1;
    const double angle = std::atan2(-y, x) * 180 / std::acos(-1.0);
    return std::min(5, int((angle + 1e-10) / 15));
}
inline bool pin(double maxDistance) { return maxDistance < 8; }
inline double zoom(double start, double dy) { return start * std::exp2(-dy / 120); }
inline double rotation(double start, double dx) { return start + dx / 2; }
}
