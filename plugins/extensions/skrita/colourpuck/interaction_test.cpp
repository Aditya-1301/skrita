// SPDX-License-Identifier: GPL-2.0-or-later
#include "ColourInteraction.h"
#include <cassert>
int main() {
    using SkritaColour::visibleHue;
    const auto black=visibleHue(0,0);
    assert(black.saturation==1 && black.value==1);
    const auto white=visibleHue(0,1);
    assert(white.saturation==1 && white.value==1);
    const auto grey=visibleHue(0,.5);
    assert(grey.saturation==1 && grey.value==.5);
    const auto colour=visibleHue(.4,.6);
    assert(colour.saturation==.4 && colour.value==.6);
    const auto dark=visibleHue(.7,0);
    assert(dark.saturation==.7 && dark.value==1);
}
