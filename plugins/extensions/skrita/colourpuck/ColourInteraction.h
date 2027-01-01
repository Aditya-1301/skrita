// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
namespace SkritaColour {
struct SaturationValue { double saturation, value; };
// A hue must become visible when starting from black, white, or grey.
// Keep the existing saturation/brightness for colours that already have a hue.
inline SaturationValue visibleHue(double saturation, double value) {
    return {saturation > 0 ? saturation : 1.0, value > 0 ? value : 1.0};
}
}
