// SPDX-License-Identifier: GPL-3.0-only
// World lyrics: draws the current lyric line as 3D blocks inside the game world.
// Minecraft 1.26.70.3 (ARM64) only. See src/WorldLyrics.cpp for credits.
#pragma once

#include "LeviAbi.hpp"
#include "Platform.hpp"

namespace worldlyrics {

enum State {
    Idle = 0,         // never requested
    Preparing = 1,    // looking for the game code
    Ready = 2,        // hooks installed
    Unsupported = 3,  // other Minecraft build (or libminecraftpe.so not found)
    Mismatch = 4,     // right build id but the code bytes differ
    HookFailed = 5,
};

// Must be called once before anything else. Nothing touches the game here.
void configure(leviabi::Api* api, const char* modRoot);

// True once if the previous run was cut short while World lyrics was starting.
// The marker file is removed by this call.
bool consumeCrashMarker();

// Turn the module on (installs the game hooks on first use) or off (the hooks
// stay installed but draw nothing until the mod unloads).
void request(bool on);

// The line to show; "" or playing == false fades it out. Thread-safe.
void publish(const char* line, bool playing);

// Colour of the blocks: mode 0 = mint (default), 1 = rainbow, 2 = custom 0xRRGGBB.
void setColor(int mode, unsigned rgb);
void setGlow(bool on);

State state();
bool inWorld();              // the game ticked a local player in the last second
bool drawing();              // drew a frame in the last half second
// Short text saying what World lyrics is doing right now (for troubleshooting).
const char* status();
bool takeUnavailable();      // true once when the module cannot work here

void shutdown();             // removes the hooks

}  // namespace worldlyrics
