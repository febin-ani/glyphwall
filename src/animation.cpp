#include "animation.h"

#include <cmath>

namespace glyphwall {

double GifDelaySeconds(int hundredths) { return (hundredths <= 1 ? 10 : hundredths) / 100.0; }

int FrameAtTime(const std::vector<double>& delays, double seconds) {
  double total = 0.0;
  for (double d : delays) total += d > 0.0 ? d : 0.0;
  if (delays.empty() || total <= 0.0) return 0;
  double t = std::fmod(seconds, total);
  if (t < 0.0) t += total;
  for (size_t i = 0; i < delays.size(); ++i) {
    double d = delays[i] > 0.0 ? delays[i] : 0.0;
    if (t < d) return static_cast<int>(i);
    t -= d;
  }
  return static_cast<int>(delays.size()) - 1;  // rounding at the very end of the loop
}

}  // namespace glyphwall
