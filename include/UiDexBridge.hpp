#pragma once
#include "Platform.hpp"

// Experimental "Dex UI": the panel drawn as Android views from an embedded dex.
// Native code keeps all the logic; the dex only shows what it is given.
namespace uidex {

bool init();          // loads the embedded dex once; false when unavailable
bool isReady();
void show();
void hide();
void update(const char* jsonState);   // small state, a few times a second
void setRows(const char* jsonRows);   // song list, only when it changed
void toast(const char* message);
// Returns true and fills action/arg if the Java UI queued a tap.
bool pollAction(char* action, usize actionCap, char* arg, usize argCap);

} // namespace uidex
