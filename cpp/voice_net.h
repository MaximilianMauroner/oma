#pragma once
// A small network that hears past sound and sets 24 gains, while the sound itself goes straight through.
//   out = sound + sum over bands of (gain - 1) * share * band(sound)
// With all gains at 1 the output IS the input, sample for sample. Nothing is delayed. 48 kHz, blocks of 1 ms.
// Three parts, so that the network can run on another thread:
//   Bank::step     audio thread: 1 ms of sound into 24 bands, and how loud each is
//   Net::run       anywhere: once per `hop` ms, loudness in, gains out (in dB, -CUT to 0)
//   Apply::step    audio thread: moves smoothly to the newest gains it has been given
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "voice_net_weights.h"

namespace gn {
constexpr int RATE = 48000, MS = 48, N = 24;
static const float EDGE[N + 1] = {80, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 1150, 1300, 1500, 1750, 2000, 2350, 2750, 3200, 3700, 4300, 5000, 5800, 6800, 8000, 10000};
static const float SHARE[N] = {1.402f, .413f, .48f, .535f, .56f, .566f, .562f, .555f, .529f, .646f, .577f, .627f, .641f, .573f, .64f, .602f, .589f, .543f, .531f, .487f, .428f, .374f, .335f, 1.425f};

struct Pass {   // second order band pass (first order low or high pass for the outermost bands)
  float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  float run(float x) { float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
  static Pass band(double f, double width) { double w = 2 * M_PI * f / RATE, al = sin(w) * width / f / 2, a0 = 1 + al; Pass p; p.b0 = float(al / a0); p.b2 = -p.b0; p.a1 = float(-2 * cos(w) / a0); p.a2 = float((1 - al) / a0); return p; }
  static Pass edge(double f, bool high) { double k = tan(M_PI * f / RATE); Pass p; p.b0 = float((high ? 1 : k) / (k + 1)); p.b1 = high ? -p.b0 : p.b0; p.a1 = float((k - 1) / (k + 1)); return p; }
};

// Does the sound repeat itself 75 to 400 times a second, like a voice? 0 to 1, renewed every 8 ms.
struct Pitch {
  float like = 0;
  Pitch() { for (int i = 0; i < 2; i++) { lp[i] = butter(1200, false); hp[i] = butter(200, true); } }
  void step(const float *x) {
    for (int i = 0; i < MS; i++) {
      float y = lp[1].run(lp[0].run(hp[1].run(hp[0].run(x[i]))));
      if (++n % 8 == 0) { std::copy(b + 1, b + LEN, b); b[LEN - 1] = y; }
    }
    if (++ms % 8) return;
    float e0 = 1e-12f; like = 0;
    for (int i = LEN - W; i < LEN; i++) e0 += b[i] * b[i];
    for (int L = 15; L <= 80; L++) {
      float c = 0, e = 1e-12f;
      for (int i = LEN - W; i < LEN; i++) { c += b[i] * b[i - L]; e += b[i - L] * b[i - L]; }
      like = std::max(like, c / sqrtf(e0 * e));
    }
  }
 private:
  static constexpr int W = 170, LEN = W + 80;
  static Pass butter(double f, bool high) { double w = 2 * M_PI * f / RATE, c = cos(w), al = sin(w) / 1.41421, a0 = 1 + al, k = high ? 1 + c : 1 - c; Pass p; p.b0 = p.b2 = float(k / 2 / a0); p.b1 = float((high ? -k : k) / a0); p.a1 = float(-2 * c / a0); p.a2 = float((1 - al) / a0); return p; }
  Pass lp[2], hp[2]; float b[LEN] = {}; int n = 0, ms = 0;
};

struct Bank {                                    // all bands side by side, so that the compiler can work on several at once
  float band[MS][N], power[N];
  Pitch pitch;
  Bank() {
    for (int k = 0; k < N; k++) {
      double f = sqrt(double(EDGE[k]) * EDGE[k + 1]), w = EDGE[k + 1] - EDGE[k];
      Pass b = Pass::band(f, w), a = k == 0 ? Pass::edge(200, false) : k == N - 1 ? Pass::edge(8000, true) : b;
      one.set(k, a); two.set(k, b);
    }
  }
  void step(const float *x) {
    float e[N] = {};
    for (int i = 0; i < MS; i++) {
      float in[N], y[N]; for (float &v : in) v = x[i];
      one.run(in, band[i]); two.run(band[i], y);
      for (int k = 0; k < N; k++) e[k] += y[k] * y[k];
    }
    for (int k = 0; k < N; k++) power[k] = e[k] / MS;
    pitch.step(x);
  }
 private:
  struct Row {
    float b0[N], b1[N], b2[N], a1[N], a2[N], z1[N] = {}, z2[N] = {};
    void set(int k, const Pass &p) { b0[k] = p.b0; b1[k] = p.b1; b2[k] = p.b2; a1[k] = p.a1; a2[k] = p.a2; }
    void run(const float *x, float *y) {
      for (int k = 0; k < N; k++) { float v = b0[k] * x[k] + z1[k]; z1[k] = b1[k] * x[k] - a1[k] * v + z2[k]; z2[k] = b2[k] * x[k] - a2[k] * v; y[k] = v; }
    }
  } one, two;
};

struct Net {
  int hop = 0, H = 0, layers = 0, outs = 0, IN = 0; bool usesPitch = false, fine = false; float cut = 12;   // fine: hears each ms by itself, not the mean over `hop`
  bool load(const float *w, size_t n) {            // header of 8 floats, then the weights
    if (n < 8 || w[0] != 7001) return false;
    hop = int(w[1]); H = int(w[2]); layers = int(w[3]); outs = int(w[4]); usesPitch = int(w[5]) & 1; fine = int(w[5]) & 2; cut = w[6]; IN = N * (fine ? hop : 1) + 1;
    size_t need = 8 + (IN + 1) * H + size_t(layers) * (6 * H * H + 6 * H) + (H + 1) * outs;
    p = w + 8; h.assign(layers * H, 0); x.assign(IN, 0); a.assign(H, 0); r = z = c = a; return n == need;
  }
  // power: Bank::power of the last `hop` ms, oldest first. db: gain per band, dB
  void run(const float (*power)[N], float like, float *db) {
    auto loud = [](float e) { return std::max(-1.75f, (10 * log10f(e + 1e-13f) + 75) / 20); };
    for (int k = 0; k < N; k++) {
      if (fine) { for (int t = 0; t < hop; t++) x[t * N + k] = loud(power[t][k]); continue; }
      float e = 0; for (int t = 0; t < hop; t++) e += power[t][k]; x[k] = loud(e / hop);
    }
    x[IN - 1] = usesPitch ? 2 * like - 1 : 0;
    const float *q = p;
    for (int i = 0; i < H; i++) { float s = q[H * IN + i]; for (int j = 0; j < IN; j++) s += q[i * IN + j] * x[j]; a[i] = tanhf(s); }
    q += H * IN + H;
    for (int l = 0; l < layers; l++) {
      const float *wi = q, *wh = q + 3 * H * H, *bi = wh + 3 * H * H, *bh = bi + 3 * H; float *s = &h[l * H]; q = bh + 3 * H;
      auto dot = [&](const float *w, const float *v) { float t = 0; for (int j = 0; j < H; j++) t += w[j] * v[j]; return t; };
      for (int i = 0; i < H; i++) {
        r[i] = sig(dot(wi + i * H, &a[0]) + bi[i] + dot(wh + i * H, s) + bh[i]);
        z[i] = sig(dot(wi + (H + i) * H, &a[0]) + bi[H + i] + dot(wh + (H + i) * H, s) + bh[H + i]);
        c[i] = tanhf(dot(wi + (2 * H + i) * H, &a[0]) + bi[2 * H + i] + r[i] * (dot(wh + (2 * H + i) * H, s) + bh[2 * H + i]));
      }
      for (int i = 0; i < H; i++) a[i] = s[i] = (1 - z[i]) * c[i] + z[i] * s[i];
    }
    for (int k = 0; k < outs; k++) { float s = q[outs * H + k]; for (int j = 0; j < H; j++) s += q[k * H + j] * a[j]; db[k] = -cut * (1 - sig(s)); }
  }
  void reset() { std::fill(h.begin(), h.end(), 0.f); }
 private:
  const float *p = nullptr; std::vector<float> h, x, a, r, z, c;   // no memory is asked for while sound runs
  static float sig(float x) { return 1 / (1 + expf(-x)); }
};

struct Apply {
  float now[N];
  Apply() { std::fill(now, now + N, 1.f); std::copy(now, now + N, to); }
  void take(const float *db, int hop) { for (int k = 0; k < N; k++) { to[k] = powf(10, db[k] / 20); by[k] = (to[k] - now[k]) / hop; } left = hop; }
  void step(const float *x, const float band[MS][N], float *out) {
    float g[N], d[N];
    for (int k = 0; k < N; k++) { g[k] = (now[k] - 1) * SHARE[k]; d[k] = left ? by[k] * SHARE[k] / MS : 0; }
    for (int i = 0; i < MS; i++) { float y = 0; for (int k = 0; k < N; k++) { g[k] += d[k]; y += g[k] * band[i][k]; } out[i] = x[i] + y; }
    if (left) { for (int k = 0; k < N; k++) now[k] = left == 1 ? to[k] : now[k] + by[k]; left--; }
  }
 private:
  float to[N], by[N] = {}; int left = 0;
};

// All of it for one mic. The sound is not delayed; the gains act 4 ms after the sound they were worked out from, as in training.
struct Voice {
  bool on = false;                               // an experiment, see docs/voice-net.md
  Voice() { ok = net.load(GAIN_NET, sizeof GAIN_NET / sizeof *GAIN_NET) && net.hop == HOP && net.outs == N; }
  void step(const float *in, float *out) {
    if (!on || !ok) { std::copy(in, in + MS, out); return; }
    if (ms == 0 && ready) apply.take(db, HOP);
    bank.step(in); apply.step(in, bank.band, out);
    std::copy(bank.power, bank.power + N, power[ms]);
    if (++ms == HOP) { ms = 0; ready = have; if (have) std::copy(next, next + N, db); net.run(power, bank.pitch.like, next); have = true; }
  }
  bool ok = false;
 private:
  static constexpr int HOP = 4;
  Bank bank; Net net; Apply apply; float power[HOP][N] = {}, db[N] = {}, next[N] = {}; int ms = 0; bool ready = false, have = false;
};
}  // namespace gn
