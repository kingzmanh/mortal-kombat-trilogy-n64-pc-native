// Host / Join dialogs for online versus (mpdialogs.cpp).
#pragma once

#include <filesystem>

namespace mkt::mp {
    // Shows the Host (join = false) or Join dialog, then waits for / connects to the partner.
    // True once online play is set up; false if the player cancelled or it failed (already told).
    // `settings` remembers the port, input delay and last host address.
    bool connect(bool join, const std::filesystem::path& settings);
    // --mp-selftest: dialogs created hidden, LAN discovery checked; 0 = passed.
    int selftest();
}
