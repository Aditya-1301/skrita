// SPDX-License-Identifier: GPL-2.0-or-later
#include "Gesture.h"
#include <cassert>
int main() {
    using namespace SkritaLagoon;
    assert(hub(0,0) && hub(26,0) && hub(0,-26));
    assert(!hub(27,0) && !hub(-27,0));
    assert(!hub(156,0) && !hub(100,-100));
    assert(sector(0, 0) == -1);
    assert(sector(39, 0) == -1);
    assert(sector(40, 0) == 0);
    assert(sector(196, 0) == 0);
    assert(sector(197, 0) == -1);
    assert(sector(-1, -80) == -1);
    assert(sector(80, 1) == -1);
    for (int i = 0; i < 6; ++i) {
        double a = (i * 15 + 7.5) * std::acos(-1.0) / 180;
        assert(sector(100 * std::cos(a), -100 * std::sin(a)) == i);
        a = i * 15 * std::acos(-1.0) / 180;
        assert(sector(100 * std::cos(a), -100 * std::sin(a)) == i);
    }
    assert(sector(0, -100) == 5);
    assert(pin(7.99) && !pin(8) && !pin(20));
    assert(zoom(1, -120) == 2 && zoom(1, 120) == .5);
    assert(rotation(30, 20) == 40);
}
