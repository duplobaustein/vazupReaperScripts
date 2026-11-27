#pragma once
#include <vector>
#include <memory>
#include "airwin_consolidated_base.h"

namespace vd::fx
{
constexpr int kNumCategories = 8;
constexpr int kMaxParams = 9;                 // most parameters of any selected Airwindows effect
struct FxDef { const char* id; const char* label; int category; AudioEffect* (*create) (audioMasterCallback); };
const std::vector<FxDef>& registry();         // sorted by category, then in the order of the menu
const char* categoryName (int c);             // Dynamics, EQ, Saturation, Modulation, Lo-Fi, Stereo, Delay, Reverb
}
