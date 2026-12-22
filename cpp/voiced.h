#pragma once
// Is someone talking? A voice repeats itself 75 to 400 times a second; knocks, rustling, typing and hiss do not.
#include <algorithm>
#include <cmath>
#include "settings.h"
#include "dsp.h"
class Voiced {
 public:
  float need = 0.7f;     // how exactly it must repeat, 0 to 1
  float over = 6;        // 8 dB
  float like = 0;        // latest value
  int holdMs = 250;      // s, f, t and short gaps have no pitch but belong to the word
  bool on = false;
  Voiced() { for (auto &q : lp) q = Biquad::pass(1200, false); for (auto &q : hp) q = Biquad::pass(200, true); }  // below 200 Hz rumble looks like a pitch
  bool step(const float *x) {
    for (int i = 0; i < BLOCK; i++) {
      float y = lp[1].run(lp[0].run(hp[1].run(hp[0].run(x[i]))));
      if (++n % 8 == 0) { std::copy(b + 1, b + LEN, b); b[LEN - 1] = y; }  // 6 kHz is plenty for pitch
    }
    if (++ms % 8 == 0) {
      float best = 0, e0 = 1e-12f;
      for (int i = LEN - W; i < LEN; i++) e0 += b[i] * b[i];
      for (int L = 15; L <= 80; L++) {
        float c = 0, e = 1e-12f;
        for (int i = LEN - W; i < LEN; i++) { c += b[i] * b[i - L]; e += b[i - L] * b[i - L]; }
        best = std::max(best, c / sqrtf(e0 * e));
      }
      like = best;
      // It must also stand out from the quietest moments of the last 2 to 4 s.
      low = std::min(low, e0); if (++turn >= 250) { low2 = low; low = e0; turn = 0; }
      hits = best > need && e0 > over * std::min(low, low2) ? std::min(hits + 1, 4) : std::max(hits - 1, 0);
      if (hits >= 3) left = holdMs;
    }
    if (left > 0) left--;
    return on = left > 0;
  }
 private:
  static constexpr int W = 170, LEN = W + 80;
  Biquad lp[2], hp[2]; float b[LEN] = {}; int n = 0, ms = 0, hits = 0, left = 0, turn = 0; float low = 1e9f, low2 = 1e9f;
};
