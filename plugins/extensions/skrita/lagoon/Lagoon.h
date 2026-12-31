// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <functional>
class QWidget;
class SkritaWorkspace;
class KisViewManager;
struct SkritaLagoonHooks {
    // Empty callbacks disable their sectors. Callbacks must be window-local.
    std::function<void()> favourites, layers, colour, brushControls;
};
// Call once after workspace initialization. Owned by workspace->overlayParent().
QWidget *registerSkritaLagoon(SkritaWorkspace *, KisViewManager *, SkritaLagoonHooks = {});
