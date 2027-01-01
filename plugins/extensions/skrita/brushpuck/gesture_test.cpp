// SPDX-License-Identifier: GPL-2.0-or-later
#include "Gesture.h"
#include <cassert>
int main() {
    using namespace SkritaBrush;
    assert(axis(7.99,-7.99)==Axis::None);
    assert(axis(8,8)==Axis::Size);
    assert(axis(7,-8)==Axis::Opacity);
    assert(size(8,80,1000)==16); assert(size(8,-80,1000)==4);
    assert(size(1,-800,1000)==0.01); assert(size(900,800,2000)==2000);
    assert(opacity(50,-20)==60); assert(opacity(50,20)==40);
    assert(opacity(90,-100)==100); assert(opacity(10,100)==0);
}
