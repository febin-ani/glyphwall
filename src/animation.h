#pragma once
// Frame timing for looping animations (animated GIFs). Portable C++ so it can be unit-tested.
#include <vector>

namespace glyphwall {

// GIF frame delays are in hundredths of a second. Like browsers, treat 0 and 1 (often written by tools that
// mean "as fast as possible") as 10, i.e. 100 ms.
double GifDelaySeconds(int hundredths);

// Index of the frame shown `seconds` into a looping animation whose frames last `delays` seconds each.
// Returns 0 for an empty list or a non-positive total length.
int FrameAtTime(const std::vector<double>& delays, double seconds);

}  // namespace glyphwall
