#include "blue_noise.h"

#include <algorithm>
#include <cmath>

namespace glyphwall {

namespace {

// Energy field: every set pixel adds a toroidal Gaussian around itself. Tight clusters are set pixels with the
// highest energy; large voids are empty pixels with the lowest.
class Field {
 public:
  explicit Field(int size) : size_(size), n_(size * size), kernel_(n_), energy_(n_, 0.0f), set_(n_, 0) {
    const float sigma = 1.9f;
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) {
        int dx = x < size / 2 ? x : size - x;
        int dy = y < size / 2 ? y : size - y;
        kernel_[y * size + x] = std::exp(-static_cast<float>(dx * dx + dy * dy) / (2.0f * sigma * sigma));
      }
    }
  }

  bool IsSet(int i) const { return set_[i] != 0; }

  void Toggle(int i) {
    float sign = set_[i] ? -1.0f : 1.0f;
    set_[i] = !set_[i];
    int px = i % size_, py = i / size_;
    int ky = (size_ - py) % size_;  // kernel row for y = 0, then wraps as y advances
    for (int y = 0; y < size_; ++y, ky = ky + 1 == size_ ? 0 : ky + 1) {
      const float* krow = &kernel_[ky * size_];
      float* erow = &energy_[y * size_];
      int kx = (size_ - px) % size_;
      for (int x = 0; x < size_; ++x, kx = kx + 1 == size_ ? 0 : kx + 1) erow[x] += sign * krow[kx];
    }
  }

  int TightestCluster() const {
    int best = -1;
    for (int i = 0; i < n_; ++i) {
      if (set_[i] && (best < 0 || energy_[i] > energy_[best])) best = i;
    }
    return best;
  }

  int LargestVoid() const {
    int best = -1;
    for (int i = 0; i < n_; ++i) {
      if (!set_[i] && (best < 0 || energy_[i] < energy_[best])) best = i;
    }
    return best;
  }

 private:
  int size_;
  int n_;
  std::vector<float> kernel_;
  std::vector<float> energy_;
  std::vector<uint8_t> set_;
};

}  // namespace

std::vector<uint16_t> MakeBlueNoise(int size, uint32_t seed) {
  const int n = size * size;
  std::vector<uint16_t> rank(n, 0);
  if (size <= 0) return rank;

  // 1. Random initial pattern with about a tenth of the pixels set.
  Field initial(size);
  int ones = 0;
  uint32_t state = seed ? seed : 1u;
  const int target = std::max(1, n / 10);
  while (ones < target) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    int i = static_cast<int>(state % static_cast<uint32_t>(n));
    if (!initial.IsSet(i)) {
      initial.Toggle(i);
      ++ones;
    }
  }

  // 2. Relax it: move the tightest cluster into the largest void until that stops changing anything.
  for (int guard = 0; guard < n * 4; ++guard) {
    int cluster = initial.TightestCluster();
    initial.Toggle(cluster);
    int hole = initial.LargestVoid();
    if (hole == cluster) {
      initial.Toggle(cluster);
      break;
    }
    initial.Toggle(hole);
  }

  // 3. Rank the initial ones: removing the tightest cluster each time gives it the highest remaining rank.
  Field phase1 = initial;
  for (int r = ones - 1; r >= 0; --r) {
    int cluster = phase1.TightestCluster();
    phase1.Toggle(cluster);
    rank[cluster] = static_cast<uint16_t>(r);
  }

  // 4. Rank the rest: filling the largest void each time.
  Field phase2 = initial;
  for (int r = ones; r < n; ++r) {
    int hole = phase2.LargestVoid();
    phase2.Toggle(hole);
    rank[hole] = static_cast<uint16_t>(r);
  }
  return rank;
}

}  // namespace glyphwall
