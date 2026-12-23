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

// How much a tone at 65 dB is turned up, in dB, without the limiter.
static float gainAt(float hz) {
  HearingDsp d; d.s.ceiling = 100; d.heldSpl = 65; float m[BLOCK], L[BLOCK], R[BLOCK]; double in = 0, out = 0;
  for (int k = 0; k < 3000; k++) {
    for (int i = 0; i < BLOCK; i++) m[i] = 0.001f * sin(2 * M_PI * hz * (k * double(BLOCK) + i) / FS);
    d.process(m, L, R);
    if (k >= 2000) for (int i = 0; i < BLOCK; i++) in += m[i] * m[i], out += std::max(L[i] * L[i], R[i] * R[i]);
  }
  return 10 * log10(out / in);
}
// How much louder everyday speech gets, as the ear counts it (dBA): speech level per octave from 250 Hz (ANSI S3.5), A-weighted.
static float louder() {
  const float speech[6] = {57.2f, 59.8f, 53.5f, 48.8f, 43.8f, 38.6f}, a[6] = {-8.6f, -3.2f, 0, 1.2f, 1, -1.1f}; double in = 0, out = 0;
  for (int k = 0; k < 6; k++) { double p = pow(10, (speech[k] + a[k]) / 10); in += p; out += p * pow(10, gainAt(250 << k) / 10); }
  return 10 * log10(out / in);
}

// A made-up voice: a 130 Hz buzz through two resonances. Words of 300 ms with gaps of 100 ms.
// `lively`: with the melody of real speech instead of an almost constant pitch.
static std::vector<float> talk(int n, bool lively = false) {
  std::vector<float> v(n); Biquad f1 = Biquad::peak(600, 18, 3), f2 = Biquad::peak(1500, 14, 3), soft = Biquad::pass(2500, false); double p = 0, e = 0;
  for (int i = 0; i < n; i++) {
    p += (130 + (lively ? 25 * sin(i * 1.7e-4) + 12 * sin(i * 4.1e-4) : 15 * sin(i * 2e-5))) / FS; bool puff = p >= 1; if (puff) p -= 1;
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

// After 4 s of silence a word starts with an s, which has no pitch: how much quieter is that s than the same one in the middle of talking?
// kind 0: the s reaches both mics. 1: the same hiss, but only at the phone, like clothes rubbing. 2: knocks on the phone, with no voice after them.
static float firstSound(int kind, bool net = false) {
  const int N = 16 * FS; static const auto v = talk(N); Biquad hp = Biquad::pass(4000, true), hp2 = Biquad::pass(4000, true); std::vector<float> ess(N);
  for (float &x : ess) x = 1.6f * hp2.run(hp.run(hiss()));
  double e[2] = {};
  for (int late = 0; late < 2; late++) {  // the s from 8.0 to 8.1 s; talking stops at 7.9 or at 4 s
    Chain c; c.useNet = net; float m[BLOCK], n[BLOCK], L[BLOCK], R[BLOCK]; std::mt19937 q(7); std::normal_distribution<float> h(0, 1);
    for (int k = 0; k < 8100; k++) {
      for (int i = 0; i < BLOCK; i++) {
        int j = k * BLOCK + i; float x = k > 1000 && k < (late ? 4000 : 7900) ? amp(68) * v[j] : 0, r = 0;
        if (k >= 8000) r = kind < 2 ? amp(55) * ess[j] : k < 8030 ? amp(75) * h(q) : 0;
        m[i] = x + r + amp(30) * h(q); n[i] = x + (kind == 1 ? 0 : r) + amp(30) * h(q);
      }
      c.step(m, n, L, R); if (k >= 8000) for (float x : L) e[late] += x * x;
    }
  }
  return 10 * log10(e[0] / e[1]);
}

// Someone answers the wearer after a gap: how much quieter are the first 200 ms than the rest, dB
static float answer(int gapMs) {
  CableGate g; const int T = 3900, D = 200; static const std::vector<float> v = talk(40 * FS), w = talk(8 * FS); double early = 0, rest = 0;
  for (int k = 0; k < 7 * (T + 100) + gapMs + 1000; k++) {
    int t = k - 7 * (T + 100); bool wearer = t < 0 && k % (T + 100) < T; float a[BLOCK], b[BLOCK];
    for (int i = 0; i < BLOCK; i++) {
      int j = k * BLOCK + i + D, o = (t - gapMs) * BLOCK + i + D; a[i] = 0.0003f * hiss(); b[i] = 0.0003f * hiss();
      if (wearer) a[i] += 0.02f * v[j], b[i] += 0.04f * v[j + 45]; else if (t >= gapMs) a[i] += 0.02f * w[o], b[i] += 0.02f * w[o + 12];
    }
    float x = g.step(a, b); if (t >= gapMs) (t < gapMs + 200 ? early : rest) += x * x / (t < gapMs + 200 ? 200 : 800);
  }
  return 10 * log10(rest / early);
}

// A whistle that is still growing when it is checked, as when an earbud drops onto the mic. Turned down by after 4 s, dB
static float growing() {
  Whistle w; float a = 0.002f, x[BLOCK], g = 1;
  for (int k = 0; k < 4000; k++) {
    a = std::min(0.5f, k < 600 ? a * 1.012f : a * (g < 0.5f ? 0.98f : 1.012f));
    for (int i = 0; i < BLOCK; i++) x[i] = a * sin(2 * M_PI * 3000 * (k * double(BLOCK) + i) / FS) + 0.0003f * hiss();
    g = w.step1ms(x);
  }
  return std::min(99.0, -20 * log10(a / 0.5 + 1e-9));
}

// A person talks while an earbud lies near the mic, so the headphones leak back in.
// Returns the share of 6 s in which the output is one loud pure tone.
// After 5 s the delay may change by `jump` samples; `told` = the app knows about it.
static float whistling(float leakDb, bool whistle, bool cancel, int D = 1378, int jump = 0, bool told = false, bool lively = false, float echo = 0) {
  Chain c; c.whistle.on = whistle; c.cancel.on = cancel; const int N = 9 * FS; auto v = talk(N, lively); std::vector<float> out(N, 0.f);
  Biquad hp = Biquad::pass(1500, true), lp = Biquad::pass(5000, false), pk = Biquad::peak(3100, 6, 3);
  float leak = powf(10, leakDb / 20), m[BLOCK], n[BLOCK], L[BLOCK], R[BLOCK]; int bad = 0, all = 0;
  for (int k = 0; k < N / BLOCK; k++) {
    if (jump && k == 5000) { D += jump; if (told) c.cancel.jumped(jump); }
    for (int i = 0; i < BLOCK; i++) {
      int j = k * BLOCK + i; float s = j >= D ? leak * lp.run(hp.run(pk.run(out[j - D] + (j >= D + 150 ? echo * out[j - D - 150] : 0)))) : 0;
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

// Without any way back the canceller must not change a single sample, whatever is heard. Largest difference:
static float untouched(int kind) {
  Chain a, b; b.cancel.on = false; auto v = talk(15 * FS); float worst = 0, L[BLOCK], R[BLOCK], l[BLOCK], r[BLOCK], m[BLOCK];
  for (int k = 0; k < 15000; k++) {
    for (int i = 0; i < BLOCK; i++) { int j = k * BLOCK + i; double t = j / double(FS); m[i] = 0.0003f * hiss() + (kind == 0 ? amp(68) * v[j] : kind == 1 ? 0.02f * sin(2 * M_PI * 2000 * t) * (j % FS < FS / 2) : kind == 2 ? 0.01f * (sin(2 * M_PI * 440 * t) + sin(2 * M_PI * 1320 * t) + sin(2 * M_PI * 3080 * t)) : 0); }
    a.step(m, m, L, R); b.step(m, m, l, r); for (int i = 0; i < BLOCK; i++) worst = std::max(worst, fabsf(L[i] - l[i]));
  }
  return worst;
}
// The earbud lies at the mic for 6 s and is then taken away. How different the sound still is 1 s later, dB (power) against never.
static float takenAway(bool &found) {
  found = false;
  Chain a, b; const int D = 1378, N = 12 * FS; auto v = talk(N, true); std::vector<float> o(N, 0.f); float m[BLOCK], n[BLOCK], L[BLOCK], R[BLOCK], l[BLOCK], r[BLOCK]; double e = 0, d = 0;
  Biquad hp = Biquad::pass(1500, true);
  for (int k = 0; k < N / BLOCK; k++) {
    for (int i = 0; i < BLOCK; i++) { int j = k * BLOCK + i; n[i] = amp(65) * v[j] + 0.0003f * hiss(); m[i] = n[i] + (j >= D ? hp.run(o[j - D]) * (k < 6000 ? 0.2f : 0) : 0); }
    a.step(m, n, L, R); b.step(n, n, l, r); std::copy(L, L + BLOCK, &o[k * BLOCK]);
    if (k == 5999) found = a.cancel.active();
    if (k > 7000) for (int i = 0; i < BLOCK; i++) d += (L[i] - l[i]) * (L[i] - l[i]), e += l[i] * l[i];
  }
  return 10 * log10(d / e + 1e-12);
}
// Broken numbers or overload at the mic, with a weak leak (a strong one makes the level vary by itself): loudest output, and how loud speech is afterwards (dB against before).
static float broken(int kind, float &loudest) {
  Chain c; const int D = 1378, N = 12 * FS; auto v = talk(N, true); std::vector<float> o(N, 0.f); float m[BLOCK], L[BLOCK], R[BLOCK]; double e[2] = {}; Biquad hp = Biquad::pass(1500, true); loudest = 0; bool ok = true;
  for (int k = 0; k < N / BLOCK; k++) {
    for (int i = 0; i < BLOCK; i++) { int j = k * BLOCK + i; m[i] = amp(65) * v[j] + 0.0003f * hiss() + (j >= D ? 0.03f * hp.run(o[j - D]) : 0); if (k >= 6000 && k < 6300) m[i] = kind == 0 ? NAN : kind == 1 ? INFINITY : hiss() > 0 ? 1 : -1; }
    c.step(m, m, L, R); std::copy(L, L + BLOCK, &o[k * BLOCK]);
    for (int i = 0; i < BLOCK; i++) { ok &= std::isfinite(L[i]) && std::isfinite(R[i]); loudest = std::max({loudest, fabsf(L[i]), fabsf(R[i])}); if (k >= 3000 && k < 6000) e[0] += L[i] * L[i]; if (k >= 9000) e[1] += L[i] * L[i]; }
  }
  return ok ? 10 * log10(e[1] / e[0] + 1e-12) : 99;
}

// An oven timer: must not be mistaken for feedback for long. Seconds of being turned down in 15 s of beeping.
static float beep(int hz, int on = 1, int every = 1) {  // ms
  Whistle w; int down = 0;
  for (int k = 0; k < 18000; k++) { float x[BLOCK]; for (int i = 0; i < BLOCK; i++) x[i] = k > 1000 && k < 16000 && k % every < on ? 0.02f * sin(2 * M_PI * hz * (k * double(BLOCK) + i) / FS) : 0; down += w.step1ms(x) < 0.7f; }
  return down / 1000.f;
}
static float falseAlarms() { Whistle w; auto v = talk(20 * FS); for (int k = 0; k < 20000; k++) { float x[BLOCK]; for (int i = 0; i < BLOCK; i++) x[i] = 0.05f * v[k * BLOCK + i] + 0.0005f * hiss(); w.step1ms(x); } return w.found; }

// The voice network (docs/voice-net.md): how much hiss it takes away, dB. It may only ever turn down.
static float netCut(float &top) {
  gn::Voice net; net.on = true; top = 0; double a = 0, b = 0; float m[BLOCK], o[BLOCK];
  for (int k = 0; k < 6000; k++) { for (float &x : m) x = amp(60) * hiss(); net.step(m, o); if (k >= 2000) for (int i = 0; i < BLOCK; i++) a += m[i] * m[i], b += o[i] * o[i]; }
  Chain c; c.useNet = true; float L[BLOCK], R[BLOCK]; auto v = talk(4 * FS);
  for (int k = 0; k < 4000; k++) { for (int i = 0; i < BLOCK; i++) m[i] = k % 1000 == 999 ? 1 : amp(80) * v[k * BLOCK + i]; c.step(m, m, L, R); for (int i = 0; i < BLOCK; i++) top = std::max({top, fabsf(L[i]), fabsf(R[i])}); }
  return 10 * log10(a / b);
}
int main() {
  limit();
  float near = level(75), far = level(60);
  check(near - far < 7, "75 dB and 60 dB voices end up this close, dB", near - far);
  float clear = std::min(gainAt(2500), gainAt(4000)) - gainAt(1000);
  check(clear > 6, "consonants (2.5 and 4 kHz) are turned up more than 1 kHz, dB", clear);
  check(louder() < 28.8f, "everyday speech gets louder by, dBA", louder());
  check(firstSound(0) < 5, "an s after 4 s of silence is this much quieter, dB", firstSound(0));
  check(firstSound(1) > 10, "the same hiss at the phone only (clothes): stays down by, dB", firstSound(1));
  check(firstSound(2) > 4, "a knock after 4 s of silence: stays down by, dB", firstSound(2));
  check(answer(400) < 3, "answer 0.4 s after the wearer: first 0.2 s quieter by, dB", answer(400));
  check(growing() > 20, "a whistle that was still growing when checked: faded by, dB", growing());
  for (float noise : {0.f, 0.0006f}) {
    std::string n = noise ? ", with noise" : "";
    Down x = turnedDown(53, 0, noise);
    check(x.wearer > 85, "wearer (cable mic 1.1 ms first): turned down, %" + n, x.wearer);
    check(x.other < 3, "someone at the side: turned down, %" + n, x.other);
    x = turnedDown(47, 25, noise);
    check(x.wearer > 85, "phone at the stomach, wearer: turned down, %" + n, x.wearer);
    check(x.other < 3, "phone at the stomach, someone close: turned down, %" + n, x.other);
  }
  check(turnedDown(0, 84, 0).other < 1, "headphones on a table, 60 cm closer to someone than the phone: turned down, %", turnedDown(0, 84, 0).other);
  check(turnedDown(47, 84, 0).other < 1, "the same after the wearer was learned: turned down, %", turnedDown(47, 84, 0).other);
  check(turnedDown(0, 0, 0).other < 1 && turnedDown(0, 20, 0).other < 1, "two mics inside one phone (max. 20 samples): never turned down, %", turnedDown(0, 20, 0).other);
  check(voice(0) > 80, "a voice is recognised as one, % of the time", voice(0));
  check(voice(1) < 10, "steady hiss is taken for a voice, % of the time", voice(1));
  check(voice(2) < 10, "knocking is taken for a voice, % of the time", voice(2));
  check(afterKnock() < 5, "speech after a bang on the phone is this much quieter, dB", afterKnock());
  for (float leak : {-16.f, -8.f}) {
    float before = whistling(leak, false, false), after = whistling(leak, true, false), both = whistling(leak, true, true); std::string n = leak < -10 ? ", earbud near the mic" : ", earbud at the mic";
    check(before > 20, "without protection it whistles, % of the time" + n, before);
    check(after < 8, "whistling with only whistle.h, % of the time" + n, after);
    check(both < 3, "whistling with cancel.h too, % of the time" + n, both);
  }
  float alone = whistling(-8, false, true, 1378, 0, false, true);
  check(alone < 3, "whistling with only cancel.h, lively voice, % of the time", alone);
  float echo = 0; for (int i = 0; i < 6; i++) echo += whistling(-14, true, true, 1378, 0, false, true, 1.2f) / 6;  // varies a lot with the noise
  check(echo < 5, "echo after 3 ms, stronger than the direct sound: whistling, % of the time, mean of 6", echo);
  for (int d : {1080, 1700, 2500}) check(whistling(-14, true, true, d) < 3, "delay of " + std::to_string(d) + " samples is found: whistling, %", whistling(-14, true, true, d));
  for (int j : {-331, 170, 480}) {
    std::string n = "delay jumps by " + std::to_string(j) + ": whistling, % of the time";
    check(whistling(-14, true, true, 1378, j) < 5, n, whistling(-14, true, true, 1378, j));
    check(whistling(-14, true, true, 1378, j, true) < 3, n + ", app says so", whistling(-14, true, true, 1378, j, true));
  }
  for (int k = 0; k < 4; k++) check(untouched(k) == 0, std::string("no way back: cancel.h changes ") + (k == 0 ? "speech" : k == 1 ? "beeps" : k == 2 ? "a held chord" : "silence") + " by", untouched(k));
  bool found; float x = takenAway(found);
  check(found, "earbud at the mic: the way back is found", found); check(x < -15, "earbud taken away: difference from 1 s later on, dB", x);
  for (int k = 0; k < 3; k++) {
    float top, x = broken(k, top); std::string n = k == 0 ? "NaN" : k == 1 ? "inf" : "overload";
    check(top <= LIMIT, n + " at the mic: loudest output", top); check(fabsf(x) < 4, n + " at the mic: speech 3 s later, dB against before", x);
  }
  check(falseAlarms() == 0, "talking is taken for whistling, times in 20 s", falseAlarms());
  check(beep(2000) < 2, "15 s of beeping turns the sound down for, s", beep(2000));
  check(beep(1200, 500, 1000) < 2.5f, "15 s of beeping with gaps, 0.5 s each: turned down for, s", beep(1200, 500, 1000));
  check(beep(2300, 250, 1050) < 2.5f, "15 s of beeping with gaps, 0.25 s each: turned down for, s", beep(2300, 250, 1050));
  check(gn::Voice().ok && !Chain().useNet, "voice network: readable, and off unless asked for", gn::Voice().ok);
  float top, cut = netCut(top); check(cut > 3 && cut < 13, "voice network: hiss is turned down by, dB", cut); check(top <= LIMIT, "voice network: loudest output", top);
  check(firstSound(0, true) < 5, "voice network: an s after 4 s of silence is this much quieter, dB", firstSound(0, true));
  printf("%d failed\n", failed);
  return failed != 0;
}
