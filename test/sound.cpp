// Checks the sound processing on a computer, with made-up sounds. Run test/run.sh
#include <cstdio>
#include <random>
#include <string>
#include <vector>
#include "../cpp/cable_gate.h"
#include "../cpp/dsp.h"
#include "../cpp/noise_cut.h"

static int failed = 0;
static void check(bool ok, const std::string &what, float v) { printf("%s  %-62s %8.3f\n", ok ? "PASS" : "FAIL", what.c_str(), v); failed += !ok; }
static std::mt19937 rnd(1);
static float hiss() { static std::normal_distribution<float> n(0, 1); return n(rnd); }
static float amp(float spl) { return powf(10, (spl - MIC_FS_SPL - 3) / 20); }

// The limit has to hold for every kind of input. This is the check that protects ears.
static void limit() {
  float worst = 0;
  for (int spl : {30, 50, 65, 80, 100, 130}) {
    HearingDsp d; NoiseCut q; float a = amp(spl), m[BLOCK], L[BLOCK], R[BLOCK];
    for (int k = 0; k < 10000; k++) {
      for (float &x : m) x = std::min(1.f, std::max(-1.f, a * hiss()));
      if (k % 2000 == 1999) for (float &x : m) x = k % 4000 == 1999 ? 1 : -1;  // a bang
      q.process(m, m); d.process(m, L, R);
      for (int i = 0; i < BLOCK; i++) worst = std::max({worst, fabsf(L[i]), fabsf(R[i])});
    }
  }
  check(worst <= 0.05601f && Settings().ceiling <= 0.05601f, "loudest output, silence to 130 dB and bangs (limit 0.056)", worst);

  HearingDsp d; float m[BLOCK], L[BLOCK], R[BLOCK], after = 0; bool ok = true;
  for (int k = 0; k < 4000; k++) {
    for (float &x : m) x = amp(65) * hiss();
    if (k == 1000) m[7] = NAN;
    d.process(m, L, R);
    for (float x : L) { ok &= std::isfinite(x) && fabsf(x) <= 0.05601f; if (k > 3000) after = std::max(after, fabsf(x)); }
  }
  check(ok && after > 0, "broken input: output stays valid and comes back", after);
}

static float level(float spl) {
  HearingDsp d; d.s.ceiling = 1;  // without the limiter, which would also make them equal
  float m[BLOCK], L[BLOCK], R[BLOCK]; double s = 0; int n = 0;
  for (int k = 0; k < 4000; k++) { for (float &x : m) x = amp(spl) * hiss(); d.process(m, L, R); if (k > 2000) for (float x : L) s += x * x, n++; }
  return 10 * log10(s / n);
}

// Words of 300 ms with gaps of 100 ms. lead: samples by which the cable mic hears them first.
// Returns the share of the talking time in which the sound is turned down.
static float turnedDown(int lead, float noise) {
  CableGate g; const int N = 6 * FS, D = 200; std::vector<float> v(N + 2 * D); float lp = 0;
  for (int i = 0; i < N + 2 * D; i++) { lp += 0.3f * (hiss() - lp); v[i] = i / (FS / 10) % 4 == 3 ? 0 : lp; }
  int down = 0, all = 0;
  for (int k = 0; k < N / BLOCK; k++) {
    float a[BLOCK], b[BLOCK];
    for (int i = 0; i < BLOCK; i++) { int j = k * BLOCK + i + D; a[i] = 0.02f * v[j] + noise * hiss(); b[i] = 0.04f * v[j + lead] + noise * hiss(); }
    float x = g.step(a, b);
    if (k > 1000 && k / 100 % 4 != 3) all++, down += x < 0.5f;
  }
  return 100.f * down / all;
}

int main() {
  limit();
  float near = level(75), far = level(60);
  check(near - far < 7, "75 dB and 60 dB voices end up this close, dB", near - far);
  for (float noise : {0.f, 0.0006f}) {
    std::string n = noise ? ", with noise" : "";
    check(turnedDown(53, noise) > 90, "wearer (cable mic 1.1 ms first): turned down, %" + n, turnedDown(53, noise));
    check(turnedDown(0, noise) < 1, "someone at the side: turned down, %" + n, turnedDown(0, noise));
    check(turnedDown(-40, noise) < 1, "someone near the phone: turned down, %" + n, turnedDown(-40, noise));
  }
  check(turnedDown(0, 0) < 1 && turnedDown(20, 0) < 1, "two mics inside one phone (max. 20 samples): never turned down, %", turnedDown(20, 0));
  printf("%d failed\n", failed);
  return failed != 0;
}
