// Checks the sound processing on a computer, with made-up sounds. Run test/run.sh
#include <cstdio>
#include <random>
#include <string>
#include <vector>
#include "../cpp/chain.h"

static int failed = 0;
static void check(bool ok, const std::string &what, float v) { printf("%s  %-62s %8.3f\n", ok ? "PASS" : "FAIL", what.c_str(), v); failed += !ok; }
static std::mt19937 rnd(1);
static float hiss() { static std::normal_distribution<float> n(0, 1); return n(rnd); }
static const float LIMIT = 0.31601f;  // see settings.h before changing this
static float amp(float spl) { return powf(10, (spl - MIC_FS_SPL - 3) / 20); }

// The limit has to hold for every kind of input. This is the check that protects ears.
static void limit() {
  float worst = 0;
  for (int spl : {30, 50, 65, 80, 100, 130}) {
    Chain c; float a = amp(spl), m[BLOCK], L[BLOCK], R[BLOCK];
    for (int k = 0; k < 10000; k++) {
      for (float &x : m) x = std::min(1.f, std::max(-1.f, a * hiss()));
      if (k % 2000 == 1999) for (float &x : m) x = k % 4000 == 1999 ? 1 : -1;  // a bang
      c.step(m, m, L, R);
      for (int i = 0; i < BLOCK; i++) worst = std::max({worst, fabsf(L[i]), fabsf(R[i])});
    }
  }
  check(worst <= LIMIT && Settings().ceiling <= LIMIT, "loudest output, silence to 130 dB and bangs (limit 0.316)", worst);

  HearingDsp d; float m[BLOCK], L[BLOCK], R[BLOCK], after = 0; bool ok = true;
  for (int k = 0; k < 4000; k++) {
    for (float &x : m) x = amp(65) * hiss();
    if (k == 1000) m[7] = NAN;
    d.process(m, L, R);
    for (float x : L) { ok &= std::isfinite(x) && fabsf(x) <= LIMIT; if (k > 3000) after = std::max(after, fabsf(x)); }
  }
  check(ok && after > 0, "broken input: output stays valid and comes back", after);
}

static float level(float spl) {
  HearingDsp d; d.s.ceiling = 1;  // without the limiter, which would also make them equal
  float m[BLOCK], L[BLOCK], R[BLOCK]; double s = 0; int n = 0;
  for (int k = 0; k < 4000; k++) { for (float &x : m) x = amp(spl) * hiss(); d.process(m, L, R); if (k > 2000) for (float x : L) s += x * x, n++; }
  return 10 * log10(s / n);
}

// A made-up voice: a 130 Hz buzz through two resonances. Words of 300 ms with gaps of 100 ms.
static std::vector<float> talk(int n) {
  std::vector<float> v(n); Biquad f1 = Biquad::peak(600, 18, 3), f2 = Biquad::peak(1500, 14, 3), soft = Biquad::pass(2500, false); double p = 0, e = 0;
  for (int i = 0; i < n; i++) {
    p += (130 + 15 * sin(i * 2e-5)) / FS; bool puff = p >= 1; if (puff) p -= 1;
    v[i] = soft.run(f2.run(f1.run((puff ? 1.f : 0.f) + 0.004f * hiss()))) * (i / (FS / 10) % 4 == 3 ? 0 : 1); e += v[i] * v[i];
  }
  for (float &x : v) x /= sqrt(e / n);
  return v;
}

// The wearer talks (cable mic first by `own` samples), then someone else (first by `lead`), again and again.
// Returns the share of each one's talking time in which the sound is turned down.
struct Down { float wearer, other; int learned; };
static Down turnedDown(int own, int lead, float noise) {
  CableGate g; const int T = 4 * FS, D = 200; static const std::vector<float> v = talk(T + 2 * D), w = talk(T + 2 * D);
  int down[2] = {}, all[2] = {};
  for (int turn = own ? 0 : 1; turn < 8; turn += own ? 1 : 2) for (int k = 0; k < T / BLOCK; k++) {
    int who = turn % 2; float a[BLOCK], b[BLOCK];
    for (int i = 0; i < BLOCK; i++) {
      int j = k * BLOCK + i + D; const auto &s = who ? v : w;
      a[i] = 0.02f * s[j] + noise * hiss(); b[i] = (who ? 0.02f : 0.04f) * s[j + (who ? lead : own)] + noise * hiss();
    }
    float x = g.step(a, b);
    if (turn >= 4 && k > 1000 && k / 100 % 4 != 3) all[who]++, down[who] += x < 0.5f;
  }
  return {all[0] ? 100.f * down[0] / all[0] : 0, 100.f * down[1] / all[1], g.own};
}

// How often a sound is taken for a voice, in %.
static float voice(int kind) {
  Voiced z; auto v = talk(8 * FS); int on = 0;
  for (int k = 0; k < 8000; k++) {
    float m[BLOCK];
    for (int i = 0; i < BLOCK; i++) { int j = k * BLOCK + i; m[i] = kind == 0 ? 0.02f * v[j] + 0.0005f * hiss() : kind == 1 ? 0.01f * hiss() : 0.0005f * hiss() + (j % (FS / 2) < 960 ? 0.2f * hiss() : 0); }
    if (z.step(m) && k > 1000) on++;
  }
  return on / 70.f;
}

// How much quieter speech is from 0.5 to 2 s after a bang on the phone.
static float afterKnock() {
  const int N = 12 * FS; auto v = talk(N); double e[2] = {};
  for (int bang = 0; bang < 2; bang++) {
    Chain c; float m[BLOCK], n[BLOCK], L[BLOCK], R[BLOCK]; std::mt19937 q(7); std::normal_distribution<float> h(0, 1);
    for (int k = 0; k < N / BLOCK; k++) {
      for (int i = 0; i < BLOCK; i++) { m[i] = n[i] = amp(68) * v[k * BLOCK + i] + 0.0003f * h(q); if (bang && k >= 8000 && k < 8050) { float x = 0.4f * h(q); m[i] += x; n[i] += 0.3f * x; } }
      c.step(m, n, L, R); if (k >= 8550 && k < 10050) for (float x : L) e[bang] += x * x;
    }
  }
  return 10 * log10(e[0] / e[1]);
}

// A person talks while an earbud lies near the mic, so the headphones leak back in.
// Returns the share of 6 s in which the output is one loud pure tone.
static float whistling(float leakDb, bool on) {
  Chain c; c.whistle.on = on; const int D = 1378, N = 9 * FS; auto v = talk(N); std::vector<float> out(N + D, 0.f);
  Biquad hp = Biquad::pass(1500, true), lp = Biquad::pass(5000, false), pk = Biquad::peak(3100, 6, 3);
  float leak = powf(10, leakDb / 20), m[BLOCK], n[BLOCK], L[BLOCK], R[BLOCK]; int bad = 0, all = 0;
  for (int k = 0; k < N / BLOCK; k++) {
    for (int i = 0; i < BLOCK; i++) {
      int j = k * BLOCK + i; float s = j >= D ? leak * lp.run(hp.run(pk.run(out[j - D]))) : 0;
      m[i] = std::min(1.f, std::max(-1.f, amp(65) * v[j] + 0.0003f * hiss() + s)); n[i] = m[i] - 0.5f * s;
    }
    c.step(m, n, L, R); std::copy(L, L + BLOCK, &out[k * BLOCK]);
    if (k > 3000 && k % 40 == 39) {  // one tone: 40 ms predicted from its own last two samples
      const float *y = &out[(k - 39) * BLOCK]; double a = 0, b = 0, e = 0, w = 0;
      for (int i = 16; i < 1920; i++) { a += (y[i] + y[i - 16]) * y[i - 8]; b += y[i - 8] * y[i - 8]; }
      double q = b > 0 ? a / b : 0; for (int i = 16; i < 1920; i++) { double x = y[i] + y[i - 16] - q * y[i - 8]; e += x * x; w += y[i] * y[i]; }
      all++; bad += w / 1904 > 4e-4 && e < 0.1 * w;
    }
  }
  return 100.f * bad / all;
}

// An oven timer: must not be mistaken for feedback for long. Seconds of being turned down in 15 s of beeping.
static float beep(int hz) {
  Whistle w; int down = 0;
  for (int k = 0; k < 18000; k++) { float x[BLOCK]; for (int i = 0; i < BLOCK; i++) x[i] = k > 1000 && k < 16000 ? 0.02f * sin(2 * M_PI * hz * (k * double(BLOCK) + i) / FS) : 0; down += w.step1ms(x) < 0.7f; }
  return down / 1000.f;
}
static float falseAlarms() { Whistle w; auto v = talk(20 * FS); for (int k = 0; k < 20000; k++) { float x[BLOCK]; for (int i = 0; i < BLOCK; i++) x[i] = 0.05f * v[k * BLOCK + i] + 0.0005f * hiss(); w.step1ms(x); } return w.found; }

int main() {
  limit();
  float near = level(75), far = level(60);
  check(near - far < 7, "75 dB and 60 dB voices end up this close, dB", near - far);
  for (float noise : {0.f, 0.0006f}) {
    std::string n = noise ? ", with noise" : "";
    Down x = turnedDown(53, 0, noise);
    check(x.wearer > 85, "wearer (cable mic 1.1 ms first): turned down, %" + n, x.wearer);
    check(x.other < 3, "someone at the side: turned down, %" + n, x.other);
    x = turnedDown(47, 25, noise);
    check(x.wearer > 85, "phone at the stomach, wearer: turned down, %" + n, x.wearer);
    check(x.other < 3, "phone at the stomach, someone close: turned down, %" + n, x.other);
  }
  check(turnedDown(0, 0, 0).other < 1 && turnedDown(0, 20, 0).other < 1, "two mics inside one phone (max. 20 samples): never turned down, %", turnedDown(0, 20, 0).other);
  check(voice(0) > 80, "a voice is recognised as one, % of the time", voice(0));
  check(voice(1) < 10, "steady hiss is taken for a voice, % of the time", voice(1));
  check(voice(2) < 10, "knocking is taken for a voice, % of the time", voice(2));
  check(afterKnock() < 5, "speech after a bang on the phone is this much quieter, dB", afterKnock());
  for (float leak : {-16.f, -8.f}) {
    float before = whistling(leak, false), after = whistling(leak, true); std::string n = leak < -10 ? ", earbud near the mic" : ", earbud at the mic";
    check(before > 20, "without protection it whistles, % of the time" + n, before);
    check(after < 8, "whistling with protection, % of the time" + n, after);
  }
  check(falseAlarms() == 0, "talking is taken for whistling, times in 20 s", falseAlarms());
  check(beep(2000) < 2, "15 s of beeping turns the sound down for, s", beep(2000));
  printf("%d failed\n", failed);
  return failed != 0;
}
