#pragma once
// Tone, compression and the hard volume limit. No Android code, so test/ can run it on a computer.
#include <algorithm>
#include <cmath>
#include "settings.h"

struct Biquad {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  inline float run(float x) {
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
  void set(float B0, float B1, float B2, float A0, float A1, float A2) {
    b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
  }
  // RBJ audio EQ cookbook
  static Biquad pass(float f, bool high) {
    float w = 2 * float(M_PI) * f / FS, c = cosf(w), al = sinf(w) / 1.41421f;
    Biquad q; float k = high ? 1 + c : 1 - c;
    q.set(k / 2, high ? -k : k, k / 2, 1 + al, -2 * c, 1 - al);
    return q;
  }
  static Biquad peak(float f, float db, float Q) {
    float A = powf(10, db / 40), w = 2 * float(M_PI) * f / FS, c = cosf(w), al = sinf(w) / (2 * Q);
    Biquad q; q.set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    return q;
  }
  static Biquad shelf(float f, float db, bool high) {
    float A = powf(10, db / 40), w = 2 * float(M_PI) * f / FS, c = cosf(w), s = high ? -1.f : 1.f;
    float r = 2 * sqrtf(A) * sinf(w) / 1.41421f;
    Biquad q;
    q.set(A * ((A + 1) - s * (A - 1) * c + r), s * 2 * A * ((A - 1) - s * (A + 1) * c),
          A * ((A + 1) - s * (A - 1) * c - r), (A + 1) + s * (A - 1) * c + r,
          -s * 2 * ((A - 1) + s * (A + 1) * c), (A + 1) + s * (A - 1) * c - r);
    return q;
  }
};

class HearingDsp {
 public:
  Settings s;
  float spl = 0, limiterDb = 0;  // live status, for the log
  bool howl = false;
  float heldSpl = -1;            // set by Chain: use this loudness instead of measuring it here

  explicit HearingDsp(const Settings &cfg = Settings()) : s(cfg), hp(Biquad::pass(120, true)) {
    for (int e = 0; e < 2; e++) {
      const float *g = e ? s.eqRight : s.eqLeft;
      eq[e][0] = Biquad::shelf(500, g[0], false);
      eq[e][1] = Biquad::peak(1000, g[1], 1.0f);
      eq[e][2] = Biquad::peak(2000, g[2], 1.0f);
      eq[e][3] = Biquad::shelf(3500, g[3], true);
    }
  }

  // BLOCK samples in, BLOCK samples per ear out, +-1.0 = full scale
  void process(const float *in, float *left, float *right) {
    float mono[BLOCK], sumSq = 0;
    for (int i = 0; i < BLOCK; i++) { mono[i] = hp.run(in[i]); sumSq += mono[i] * mono[i]; }
    float power = sumSq / BLOCK;
    level += (power - level) * (power > level ? 0.2f : 0.002f);
    spl = heldSpl >= 0 ? heldSpl : 10 * log10f(level + 1e-12f) + MIC_FS_SPL + 3;  // +3: rms to sine dBFS

    float target = gainTarget();
    float g = gain, step = (target - g) / BLOCK, minRed = 1;
    for (int i = 0; i < BLOCK; i++) {
      g += step;
      for (int e = 0; e < 2; e++) {
        float x = mono[i];
        for (auto &q : eq[e]) x = q.run(x);
        x *= g;
        // Peak limiter with instant attack: output can never pass the ceiling.
        env[e] = std::max(fabsf(x), env[e] * s.limitHold);
        float red = env[e] > s.ceiling ? s.ceiling / env[e] : 1.f;
        minRed = std::min(minRed, red);
        x *= red;
        if (!std::isfinite(x)) { resetState(); x = 0; g = 0; step = 0; target = 0; }
        (e ? right : left)[i] = std::min(s.ceiling, std::max(-s.ceiling, x));
      }
    }
    gain = target;
    limiterDb = db(minRed);
    detectHowl();
  }

 private:
  Biquad hp, eq[2][4];
  float env[2] = {}, gain = 0, level = 1e-9f, fade = -80;
  int limitedMs = 0, howlMs = 0;

  static float db(float a) { return 20 * log10f(std::max(a, 1e-9f)); }

  void resetState() {
    hp.z1 = hp.z2 = 0;
    for (auto &ear : eq) for (auto &q : ear) q.z1 = q.z2 = 0;
    env[0] = env[1] = 0; level = 1e-9f; fade = -80;
  }

  float gainTarget() {
    if (fade < 0) fade += 0.08f;  // 1 s fade-in after a start or a fault
    float g = s.boostDb - (std::max(spl, s.compressFromSpl) - 65) * (1 - 1 / s.compRatio);
    if (spl < s.expandBelowSpl) g -= std::min(15.f, s.expandBelowSpl - spl);
    return powf(10, (g + fade + (howlMs > 0 ? -25 : 0)) / 20);
  }

  // Speech has gaps, a howl does not: a long stretch of unbroken limiting drops the gain for 2 s.
  void detectHowl() {
    limitedMs = limiterDb < -3 ? limitedMs + 1 : 0;
    if (limitedMs > s.howlAfterMs) { howlMs = 2000; limitedMs = 0; }
    if (howlMs > 0) howlMs--;
    howl = howlMs > 0;
  }
};
