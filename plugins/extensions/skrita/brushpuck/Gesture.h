// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
namespace SkritaBrush {
enum class Axis { None, Size, Opacity };
inline Axis axis(double x, double y) {
    if (std::max(std::abs(x), std::abs(y)) < 8) return Axis::None;
    return std::abs(x) >= std::abs(y) ? Axis::Size : Axis::Opacity;
}
inline double size(double start, double dx, double maximum) { return std::max(0.01, std::min(maximum, start * std::exp2(dx / 80.0))); }
inline double opacity(double start, double dy) { return std::max(0.0, std::min(100.0, start - dy / 2.0)); }
}
