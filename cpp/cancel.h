#pragma once
// Takes the sound of the headphones back out of the phone's mic before anything is amplified, so it cannot go round.
// It learns the way headphones -> air -> mic (delay, tone, strength) from what was played and what comes back.
// Speech that is played is also speech that is heard, which fools a simple echo canceller. Against that:
//  - nothing is touched until one certain delay clearly stands out (a voice or a held note resembles itself at many delays);
//  - both sounds are first made equally strong at all pitches (prediction error filter), so tones and vowels hardly count;
//  - how much is learned at each pitch follows how sure it is (Kalman filter);
//  - what was learned is only used as far as it really predicts the mic, separately in B pitch ranges.
// Learning works on the side at 24 kHz. The played sound is known 25 ms before it comes back: the mic is not delayed.
#include <algorithm>
#include <cmath>
#include <cstring>
#include "settings.h"

class Cancel {
 public:
  bool on = true;
  float lowest = 800;         // Hz. Earbuds leak little below that, and there voices resemble themselves the most
  float moves = 0.015f;       // per 5 ms: how much of the path (power) may change ...
  float movesMost = 1;        // ... and when it stops matching, because an earbud, the phone or the volume was moved
  float slack = 0.3f, range = 0.4f, moveMs = 40;
  float appears = 2e-4f;      // per 5 ms: how quickly a new path may appear, relative to what makes it ring
  float keep = 0.9995f;       // per 5 ms: slowly forget
  float proofMs = 200, enough = 0.5f, full = 0.85f;  // share of the prediction that has to be right: from here on, used fully
  float faintest = 0.002f;    // a leak this much below the mic (power) is left alone
  float clearFrom = 2.8f, quickFrom = 4.0f;  // how much one delay must stand out from the next best (power), over 0.5 s or over 0.1 s
  int hold = 2000, trial = 300;  // for so many steps of 5 ms after that the path counts as known; the second when only the short look says so
  float hint = 2.0f;             // from here on it starts to learn, without using it yet; 1.5 at the start
  float flatFloor = 1e-5f;    // power, against the strongest pitch: weaker ones are not lifted
  float silence = 1e-9f;      // power: when less than this is played there is nothing to learn, which saves battery
  // for the log
  float clear = 0, quick = 0, drift = 0;
  float removedDb = 0;        // how much quieter the mic gets, above 1 kHz or so
  int lag = 1280, moved = 0;  // samples at 48 kHz where the modelled 5.3 ms start; how often that changed
  bool active() const { return since < hold && sure() > 0; }

  Cancel() {
    for (int i = 0; i < N; i++) { co[i] = cosf(2 * float(M_PI) * i / N); si[i] = -sinf(2 * float(M_PI) * i / N); }
    float sum = 0;
    for (int i = 0; i < H; i++) { int d = i - C; hb[i] = (0.54f + 0.46f * cosf(float(M_PI) * d / (C + 1))) * (d ? sinf(float(M_PI) * d / 2) / (float(M_PI) * d) : 0.5f); sum += hb[i]; }
    for (float &x : hb) x /= sum;
    for (int i = 0; i < WIN; i++) hann[i] = 0.5f - 0.5f * cosf(2 * float(M_PI) * (i + 0.5f) / WIN);
    for (int k = 0; k < K; k++) {
      float f = k * 24000.f / N;
      mask[k] = std::min(1.f, std::max(0.f, (f - lowest) / 400)) * std::min(1.f, std::max(0.f, (10500 - f) / 1000));
      band[k] = std::min(B - 1.f, std::max(0.f, B * log2f(std::max(f, 1.f) / 1200) / log2f(9500.f / 1200) - 0.5f));
      if (mask[k] > 0) count[int(band[k] + 0.5f)]++;
    }
    reset();
  }

  // Before everything else: takes the headphones out of the mic.
  void remove(const float *mic, float *out) {
    if (on) for (int i = 0; i < BLOCK / 2; i++) put(est, t + i, dot(use, &ref[at(t + i + C - useLag / 2 - (L - 1))], L));  // use[] is backwards
    float a = 0, b = 0;
    for (int i = 0; i < BLOCK; i++) {
      float m = std::isfinite(mic[i]) ? std::min(1.f, std::max(-1.f, mic[i])) : 0;
      micIn.push(m); upIn.push(i & 1 ? 2 * est[at(t + i / 2)] : 0.f);
      if (i & 1) put(heard, t + i / 2, dot(hb, micIn.get(), H));
      out[i] = on ? m - dot(hb, upIn.get(), H) : m;
      a += (m - m1) * (m - m1); b += (out[i] - o1) * (out[i] - o1); m1 = m; o1 = out[i];
    }
    before += (a - before) * 0.05f; after += (b - after) * 0.05f;
    // It must never add sound for long: if the mic is quieter without it, stop at once and prove it again.
    if (after > 1.6f * before + 1e-9f) { memset(use, 0, sizeof use); for (int k = 0; k < B; k++) agree[k] = power[k] = proof[k] = 0; after = before; }
    removedDb = 10 * log10f((before + 1e-12f) / (after + 1e-12f));
  }
  // After everything else: remembers what is played, and learns. The work is spread over 5 ms.
  void played(const float *l, const float *r) {
    if (!on) return;
    for (int i = 0; i < BLOCK; i++) { refIn.push(0.5f * (l[i] + r[i])); if (i & 1) put(ref, t + i / 2, dot(hb, refIn.get(), H)); }
    t += BLOCK / 2;
    switch (t / (BLOCK / 2) % 5) {
      case 0: flatten(); break;
      case 1: compare(0, LAGS / 2); break;
      case 2: compare(LAGS / 2, LAGS); break;
      case 3: learn(); break;
      case 4: apply(); break;
    }
  }
  // The app itself changed the delay by so many samples (more = the sound comes back later).
  void jumped(int samples) {
    int d = int(floorf(samples / 2.f)); useLag = 2 * inside(useLag / 2 + d); half += samples - 2 * d; jump += d;
  }
  void reset() {
    for (auto *z : {Wr, Wi, unsure}) memset(z, 0, K * sizeof(float));
    for (auto *z : {agree, power, proof}) memset(z, 0, B * sizeof(float));
    for (auto *z : {match, steady}) memset(z, 0, LAGS * sizeof(float));
    memset(use, 0, sizeof use); memset(w, 0, sizeof w);
    for (int k = 0; k < K; k++) nearPsd[k] = micPsd[k] = 1e-6f, refPsd[k] = 1e-3f;
    fastAgree = fastPower = drift = 0; since = 1 << 20; compared = 0;
  }

  // N: transform, L: length of the path (5.3 ms), HOP: 5 ms, C and H: half-band filter, P: order of the flattening filter
  static constexpr int N = 256, L = 128, HOP = 120, K = N / 2 + 1, R = 4096, C = 23, H = 2 * C + 1, P = 24, WIN = 720, B = 8;
  static constexpr int FROM = 500, LAGS = 1024;  // where the sound may come back: after 21 to 63 ms
  float w[L] = {}, proof[B] = {};                // the learned path at 24 kHz; how far it is trusted

 private:
  struct Line {                                  // the last H samples in one piece
    float b[2 * 64] = {}; int n = 0;
    void push(float x) { b[n] = b[n + 64] = x; n = (n + 1) & 63; }
    const float *get() const { return b + n + 64 - H; }
  } micIn, upIn, refIn;
  float co[N], si[N], hb[H], hann[WIN], mask[K], band[K]; int count[B] = {};
  float ref[2 * R] = {}, flat[2 * R] = {}, heard[2 * R] = {}, est[2 * R] = {};  // rings, stored twice so that any stretch is in one piece
  float use[L], Wr[K], Wi[K], unsure[K], nearPsd[K], micPsd[K], refPsd[K], agree[B], power[B], match[LAGS], steady[LAGS];
  float x[N], y[N], e[N], mw[HOP], scale = 0;    // handed from one of the five steps to the next
  float fastAgree = 0, fastPower = 0, before = 0, after = 0, m1 = 0, o1 = 0;
  int since = 1 << 20, awake = 0, turn = 0, compared = 0, useLag = 1280, half = 0, jump = 0; bool skip = true, look = true;
  long t = 40 * HOP;

  static int at(long n) { return int(n & (R - 1)); }
  static void put(float *b, long n, float x) { b[at(n)] = b[at(n) + R] = x; }
  static int inside(int d) { return std::min(FROM + LAGS - L, std::max(FROM, d)); }
  static float dot(const float *a, const float *b, int n) {
#if defined(__clang__)
#pragma clang fp reassociate(on) contract(fast)
#endif
    float s = 0; for (int i = 0; i < n; i++) s += a[i] * b[i]; return s;
  }
  float sure() const { return *std::max_element(proof, proof + B); }
  void fft(float *re, float *im) const {
    for (int i = 0, j = 0; i < N; i++) {
      if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
      int m = N >> 1; while (m >= 1 && j & m) { j ^= m; m >>= 1; } j |= m;
    }
    for (int len = 2; len <= N; len <<= 1) for (int k = 0, s = N / len; k < len / 2; k++) {
      float c = co[k * s], d = si[k * s];
      for (int a = k; a < N; a += len) {
        int b = a + len / 2; float r = re[b] * c - im[b] * d, q = re[b] * d + im[b] * c;
        re[b] = re[a] - r; im[b] = im[a] - q; re[a] += r; im[a] += q;
      }
    }
  }
  void toSignal(const float *r, const float *i, float *out) const {
    float im[N]; for (int k = 0; k < K; k++) { out[k] = r[k]; im[k] = -i[k]; if (k && k < N / 2) { out[N - k] = r[k]; im[N - k] = i[k]; } }
    fft(out, im); for (int k = 0; k < N; k++) out[k] /= N;
  }
  // two real signals at once; a and b are overwritten
  void toSpectra(float *a, float *b, float *ar, float *ai, float *br, float *bi) const {
    fft(a, b);
    for (int k = 0; k < K; k++) { int m = (N - k) % N; ar[k] = 0.5f * (a[k] + a[m]); ai[k] = 0.5f * (b[k] - b[m]); br[k] = 0.5f * (b[k] + b[m]); bi[k] = 0.5f * (a[m] - a[k]); }
  }

  // Step 1: what does the room alone sound like right now? A filter that makes this equally strong at all pitches goes over both sounds.
  void flatten() {
    float s[WIN], ac[P + 1], a[P + 1] = {1}, top = 0; const float *h = &heard[at(t - WIN)], *p = &est[at(t - WIN - C)];
    const float *r = &ref[at(t - lag / 2 - N - P)], *q = &ref[at(t - HOP - P)];
    skip = dot(r, r, N) < silence * N && dot(q, q, HOP) < silence * HOP; if (skip) { memset(mw, 0, sizeof mw); for (int i = 0; i < HOP; i++) put(flat, t - HOP + i, 0); return; }
    for (int i = 0; i < WIN; i++) s[i] = (h[i] - p[i]) * hann[i];
    for (int i = WIN - HOP; i < WIN; i++) top = std::max(top, fabsf(h[i]));
    for (int k = 0; k <= P; k++) ac[k] = dot(s, s + k, WIN - k);
    ac[0] = ac[0] * (1 + flatFloor) + 1e-9f; float err = ac[0];
    for (int k = 1; k <= P; k++) {               // Levinson-Durbin
      float g = ac[k]; for (int j = 1; j < k; j++) g += a[j] * ac[k - j];
      g /= -err; for (int j = 1; j <= k / 2; j++) { float u = a[j], v = a[k - j]; a[j] = u + g * v; a[k - j] = v + g * u; }
      a[k] = g; err *= 1 - g * g; if (err < 1e-12f) break;
    }
    std::reverse(a, a + P + 1);
    // To save battery: look for the delay less often while all is well, and do not learn while nothing hints at a way back.
    if (awake > 0) awake--;
    turn++; look = drift > 0 || (since >= hold ? awake > 0 || turn % 2 == 0 : turn % 4 == 0 || compared < 200);
    for (int i = 0; i < N; i++) x[i] = dot(a, r + i, P + 1);
    const float *m = &heard[at(t - HOP - P)]; float em = 1e-12f, ex = 1e-12f;
    for (int i = 0; i < HOP; i++) { mw[i] = dot(a, m + i, P + 1); em += mw[i] * mw[i]; }
    const float *f = &flat[at(t - HOP - FROM - LAGS)]; for (int i = 0; i < HOP + LAGS; i++) ex += f[i] * f[i];
    scale = top > 0.98f ? 0 : 1 / sqrtf(em * ex * HOP / (HOP + LAGS));   // overloaded mic: nothing to learn
    if (ex > 1e-6f && look) compared++;
    for (int i = 0; i < HOP; i++) put(flat, t - HOP + i, dot(a, q + i, P + 1));
  }
  // Steps 2 and 3: how much is the mic like what was played some time ago?
  void compare(int from, int to) {
    if (skip || !look) return;
    const float *f = &flat[at(t - t % HOP - HOP - FROM - LAGS + 1)] + LAGS - 1;
    for (int l = from; l < to; l++) { float z = scale * dot(mw, f - l, HOP); match[l] += z - 0.04f * match[l]; steady[l] += z - 0.01f * steady[l]; }
  }
  // Step 4: compare the prediction with the mic, and correct the path.
  void learn() {
    if (skip || scale == 0 || (since >= hold && !awake)) { drift = 0; return; }
    float zero[N] = {}, yy[N] = {}, Xr[K], Xi[K], Er[K], Ei[K], Yr[K], Yi[K];
    toSpectra(x, zero, Xr, Xi, Er, Ei);
    for (int k = 0; k < K; k++) { Yr[k] = Xr[k] * Wr[k] - Xi[k] * Wi[k]; Yi[k] = Xr[k] * Wi[k] + Xi[k] * Wr[k]; }
    toSignal(Yr, Yi, y); memset(e, 0, sizeof e);
    for (int i = 0; i < HOP; i++) { int j = N - HOP + i; e[j] = mw[i] - y[j]; yy[j] = y[j]; }
    toSpectra(e, yy, Er, Ei, Yr, Yi);
    // Each pitch counts the same, so a loud tone cannot prove anything on its own.
    float ag[B] = {}, po[B] = {}, sa = 0, sp = 0;
    for (int k = 0; k < K; k++) if (mask[k] > 0) {
      float mr = Er[k] + Yr[k], mi = Ei[k] + Yi[k], p = mr * mr + mi * mi; int b = int(band[k] + 0.5f);
      micPsd[k] += (p - micPsd[k]) * 0.05f; float n = 1 / (std::max(micPsd[k], 0.3f * p) + 1e-14f);
      ag[b] += (mr * Yr[k] + mi * Yi[k]) * n; po[b] += (Yr[k] * Yr[k] + Yi[k] * Yi[k]) * n;
    }
    for (int b = 0; b < B; b++) {
      sa += ag[b]; sp += po[b]; agree[b] += (ag[b] / count[b] - agree[b]) * 5 / proofMs; power[b] += (po[b] / count[b] - power[b]) * 5 / proofMs;
      proof[b] = since < hold && power[b] > faintest ? std::min(1.f, std::max(0.f, (agree[b] / power[b] - enough) / (full - enough))) : 0;
    }
    fastAgree += (sa - fastAgree) * 5 / moveMs; fastPower += (sp - fastPower) * 5 / moveMs;
    drift = sure() > 0.3f ? std::min(1.f, std::max(0.f, (fabsf(1 - fastAgree / (fastPower + 1e-9f)) - slack) / range)) : 0;
    const float share = float(HOP) / N, may = 0.1f * (moves + (movesMost - moves) * drift);
    for (int k = 0; k < K; k++) {
      float x2 = Xr[k] * Xr[k] + Xi[k] * Xi[k], e2 = Er[k] * Er[k] + Ei[k] * Ei[k];
      nearPsd[k] += (e2 - nearPsd[k]) * 0.1f; refPsd[k] += (x2 - refPsd[k]) * 0.02f;
      unsure[k] = unsure[k] * keep * keep + may * (Wr[k] * Wr[k] + Wi[k] * Wi[k]) + appears * nearPsd[k] / (share * std::max(refPsd[k], 1e-9f));
      float g = mask[k] * unsure[k] / (share * x2 * unsure[k] + std::max(nearPsd[k], 0.3f * e2) + 1e-12f);
      float r = keep * Wr[k] + g * (Xr[k] * Er[k] + Xi[k] * Ei[k]), i = keep * Wi[k] + g * (Xr[k] * Ei[k] - Xi[k] * Er[k]);
      Wr[k] = r; Wi[k] = i; unsure[k] *= std::max(0.f, 1 - share * g * x2);
    }
  }
  // Step 5: a path is short, so everything after 5.3 ms goes. Then use as much of it as is proven.
  void apply() {
    if (!skip && scale > 0 && (since < hold || awake)) {
      float g[N], zero[N] = {}, a[K], b[K]; toSignal(Wr, Wi, g); bool ok = true;
      for (int i = 0; i < L; i++) { w[i] = g[i]; ok &= std::isfinite(g[i]) && fabsf(g[i]) < 100; }
      if (!ok) { reset(); return; }
      memset(g + L, 0, (N - L) * sizeof(float)); toSpectra(g, zero, Wr, Wi, a, b);
    }
    if (!skip && scale > 0) { if (since < 1 << 20) since++; if (look) find(); }
    if (jump || half) {                          // the app said that the delay changed
      if (jump) for (auto *m : {match, steady}) { float s[LAGS]; for (int l = 0; l < LAGS; l++) s[l] = l - jump >= 0 && l - jump < LAGS ? m[l - jump] : 0; memcpy(m, s, sizeof s); }
      shift(jump, 0.5f * half, 0.02f); jump = half = 0;
    }
    if (skip || since >= hold) { if (since >= hold) memset(use, 0, sizeof use), memset(proof, 0, sizeof proof); useLag = lag; return; }
    float r[K], i[K], g[N];
    for (int k = 0; k < K; k++) { int b = int(band[k]); float f = band[k] - b, z = proof[b] * (1 - f) + proof[std::min(b + 1, B - 1)] * f; r[k] = z * Wr[k]; i[k] = z * Wi[k]; }
    toSignal(r, i, g); for (int j = 0; j < L; j++) use[L - 1 - j] = g[j];
    useLag = lag;
  }
  // How much the best delay stands out from the next best somewhere else.
  // While it rings, what went round twice looks as strong as what went round once: at twice the delay. With `ringing` that is no rival.
  static float stands(const float *m, int &top, bool ringing) {
    constexpr int S = 16, M = LAGS / S; float e[M], next = 0; top = 0;
    for (int j = 0; j < M; j++) e[j] = dot(m + S * j, m + S * j, S);
    for (int j = 0; j + 1 < M; j++) { e[j] += e[j + 1]; if (e[j] > e[top]) top = j; }
    const int twice = ringing ? (FROM + 2 * S * top) / S : 2 * M;
    for (int j = 0; j + 1 < M; j++) if (abs(j - top) > 5 && (j < twice - 2 || j > twice + 8)) next = std::max(next, e[j]);
    top *= S; return e[top / S] / (next + 1e-20f);
  }
  // The modelled 5.3 ms must hold the strongest part of the way back. Locked on an echo it would leave the direct sound in,
  // and still look right, because the echo does match. Returns how far to move, 0 if no other place explains clearly more.
  int better(const float *m) const {
    constexpr int W = L - 16; float sum[LAGS - W + 1], e = 0, all = 0; int best = 0;
    for (int i = 0; i < W; i++) e += m[i] * m[i];
    for (int i = 0; ; i++) { sum[i] = std::max(e, 0.f); if (sum[i] > sum[best]) best = i; if (i == LAGS - W) break; e += m[i + W] * m[i + W] - m[i] * m[i]; }
    for (int i = 0; i < LAGS; i++) all += m[i] * m[i];
    if (sum[best] < 1.25f * sum[std::min(LAGS - W, std::max(0, lag / 2 - FROM + 8))] || sum[best] < 3 * all * W / LAGS) return 0;
    while (best < LAGS - W && sum[best + 1] > 0.95f * sum[best]) best++;   // as late as possible: room for what comes after
    int d = best - 8 - (lag / 2 - FROM); return abs(d) < 8 ? 0 : d;
  }
  // Is there a way back at all, and has its delay changed?
  void find() {
    int top;
    clear = stands(steady, top, false); if (clear > (compared > 200 ? clearFrom : quickFrom) && compared > 60) since = 0;
    quick = stands(match, top, true); if (quick > quickFrom && compared > 60) since = std::min(since, hold - trial);
    if (std::max(clear, quick) > (compared < 400 ? 1.5f : hint)) awake = 200;
    if (int d = compared > 60 ? better(steady) : 0) {
      if (abs(d) < L) shift(d, -d, 0.1f); else { shift(d, 0); forget(); }
      return;
    }
    if (quick <= quickFrom || compared <= 60) return;
    int peak = top, core = 0, D = lag / 2 - FROM;
    for (int i = top; i < top + 32; i++) if (fabsf(match[i]) > fabsf(match[peak])) peak = i;
    for (int i = 0; i < L; i++) if (fabsf(w[i]) > fabsf(w[core])) core = i;
    if (sure() > 0.3f) {                         // the path is known: how far must it be moved to fit?
      int lo = std::max(0, core - 16), hi = std::min(L, core + 32), mid = peak - D - core, best = 0;
      auto fit = [&](int d) { float f = 0; for (int i = lo; i < hi; i++) { int j = D + d + i; if (j >= 0 && j < LAGS) f += w[i] * match[j]; } return f; };
      float f0 = std::max(fit(0), 0.f), fb = f0;
      for (int d = mid - 16; d <= mid + 16; d++) { float f = fit(d); if (f > fb) fb = f, best = d; }
      if (best == 0 || fb < 1.2f * f0) {         // only move the window: what arrives first belongs near its start, even if an echo is stronger
        int first = 0; while (fabsf(w[first]) < 0.4f * fabsf(w[core])) first++;
        if (first < 10 || first > 40) shift(first - 20, 20 - first);
        return;
      }
      float a = fit(best - 1), c = fit(best + 1), part = 0.5f * (a - c) / std::min(-1e-20f, a - 2 * fb + c);
      if (fabsf(best + part) > 1.5f) shift(best, std::min(1.f, std::max(-1.f, part)), 0.2f);                 // less than that is learned
    } else if (int d = better(match)) { shift(d, 0); forget(); }                                             // not known yet
  }
  void forget() { memset(w, 0, sizeof w); memset(Wr, 0, sizeof Wr); memset(Wi, 0, sizeof Wi); }
  // Moves the modelled window by d, and the path by `part` within it (steps of 1/24 ms).
  void shift(int d, float part, float grow = 0) {
    int to = inside(lag / 2 + d); if (to - lag / 2 != d) part = 0;
    if (d) moved++;
    lag = 2 * to;
    for (int k = 0; k < K; k++) {
      float p = -2 * float(M_PI) * k / N * part, c = cosf(p), s = sinf(p), r = Wr[k], i = Wi[k];
      Wr[k] = r * c - i * s; Wi[k] = r * s + i * c; unsure[k] += grow * (r * r + i * i);
    }
  }
};
