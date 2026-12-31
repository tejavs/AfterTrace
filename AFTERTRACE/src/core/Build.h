#pragma once
namespace at {
// The browser version (tools/build_web.py): bots only, one-click start, training, levels and unlocks.
#ifdef __EMSCRIPTEN__
inline constexpr bool kWebVersion = true;
#else
inline constexpr bool kWebVersion = false;
#endif
} // namespace at
