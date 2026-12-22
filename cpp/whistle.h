#pragma once
// Stops feedback: headphones -> phone mic -> headphones again, which rings and then whistles.
// A whistle is one steady pure tone. Voices have many tones at once, and theirs keep moving.
#include <algorithm>
#include <cmath>
#include "settings.h"
#include "dsp.h"

class Whistle {
 public:
  bool on = true;
  float cut = 0;          // dB, how much the sound is being turned down right now
  float step = 8;         // dB, for each whistle found
  float most = 30;
  float back = 2;         // dB per second, on the way back up. Slower each time it whistles again within 20 s
  float stands = 18;      // dB, how far the tone stands out from its surroundings
  int frames = 6;         // of 8 ms: how long it must hold still
  int found = 0, hz = 0;  // for the log
  Whistle() {
    for (auto &q : lp) q = Biquad::pass(6800, false);
    for (int i = 0; i < N; i++) { win[i] = 0.5f - 0.5f * cosf(2 * float(M_PI) * i / N); co[i] = cosf(2 * float(M_PI) * i / N); si[i] = -sinf(2 * float(M_PI) * i / N); }
  }
  // Give it the phone's mic; it returns how much louder or quieter to play.
  float step1ms(const float *x) {
    for (int i = 0; i < BLOCK; i++) {
      float y = lp[1].run(lp[0].run(x[i]));
      if (++n % 3 == 0) { buf[at] = y; at = (at + 1) % N; if (++fresh == HOP) { fresh = 0; look(); } }
    }
    if (pause > 0) pause--;
    else if (goal > 0) goal = std::max(0.f, goal - speed / 1000);
    if (calm < 1000000) calm++;
    cut += (goal - cut) * (goal > cut ? 0.1f : 0.005f);
    return on ? powf(10, -cut / 20) : 1;
  }

 private:
  static constexpr int N = 512, HOP = 128;      // at 16 kHz: 32 ms, every 8 ms
  Biquad lp[2];
  float buf[N] = {}, win[N], co[N], si[N], re[N], im[N], p[N / 2];
  float goal = 0, speed = 2, was = 0, first = 0, checkLevel = 0, ignoreLevel = 0;
  int n = 0, at = 0, fresh = 0, same = 0, pause = 0, calm = 1000000, ignore = 0, ignoreMs = 0, ignoreFor = 1000, checkIn = 0, checkBin = 0;

  void fft() {
    for (int i = 0, j = 0; i < N; i++) {
      if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
      int m = N >> 1; while (m >= 1 && j & m) { j ^= m; m >>= 1; } j |= m;
    }
    for (int len = 2; len <= N; len <<= 1) for (int i = 0; i < N; i += len) for (int k = 0; k < len / 2; k++) {
      int t = k * (N / len), a = i + k, b = a + len / 2;
      float r = re[b] * co[t] - im[b] * si[t], q = re[b] * si[t] + im[b] * co[t];
      re[b] = re[a] - r; im[b] = im[a] - q; re[a] += r; im[a] += q;
    }
  }
  static float db(float x) { return 10 * log10f(x + 1e-20f); }

  void look() {
    for (int i = 0; i < N; i++) { re[i] = buf[(at + i) % N] * win[i]; im[i] = 0; }
    fft();
    for (int i = 0; i < N / 2; i++) p[i] = re[i] * re[i] + im[i] * im[i];
    const int from = 28, to = 210;               // 900 to 6500 Hz; headphones leak little below that
    int k = int(std::max_element(p + from, p + to) - p);
    float around = 0; int c = 0;
    for (int d = 9; d <= 20; d++) for (int i : {k - d, k + d}) if (i > 2 && i < N / 2) around += p[i], c++;
    int others = 0;                              // a voice has further tones nearly as strong; a whistle only some close by
    for (int i = 4; i < 220; i++) if (abs(i - k) > 8 && p[i] > p[k] * 0.02f) others++;
    float a = db(p[k - 1]), b = db(p[k]), d = db(p[k + 1]), exact = k + 0.5f * (a - d) / std::min(-1e-3f, a - 2 * b + d);
    bool tone = b - db(around / c) > stands && others <= 2 && b > -45;
    if (ignoreMs > 0) {
      ignoreMs -= 8; if (abs(k - ignore) <= 2) tone = false;
      // A whistle goes on without a break. Beeps have gaps: do not look at those again so soon, or the end of a beep looks like a success.
      if (ignoreFor < 20000 && db(std::max({p[ignore - 1], p[ignore], p[ignore + 1]})) < ignoreLevel - 14) ignoreMs = ignoreFor = 20000;
    }
    // Was the last one really feedback? Then turning down the headphones made it fade at the mic.
    if (checkIn > 0) {
      if ((checkIn -= 8) > 0) return;
      float now = db(std::max({p[checkBin - 1], p[checkBin], p[checkBin + 1]}));
      // Most likely a kettle or a beep: leave it alone. But a real whistle may still have been growing, so look again
      // after 1 s, and wait twice as long each time the same pitch does not fade, up to 20 s.
      if (now > checkLevel - 3) { ignoreFor = ignore == checkBin ? std::min(20000, 2 * ignoreFor) : 1000; ignore = checkBin; ignoreLevel = now; ignoreMs = ignoreFor; goal = std::max(0.f, goal - step); pause = 0; same = 0; return; }
    }
    // Loud whistles flicker, so a miss only takes back part of the count.
    if (tone && same > 0 && fabsf(exact - was) < 1.2f) { same += 2; was += 0.3f * (exact - was); }
    else if (same > 1) same--;
    else { same = tone; first = b; was = exact; }
    if (same >= 2 * frames && b > first - 3) {
      same = 0; found++; hz = int(exact * 31.25f);
      goal = std::min(most, goal + step); pause = 1000;
      speed = calm > 20000 ? back : calm > 1000 ? std::max(0.1f, speed / 2) : speed; calm = 0;
      checkIn = 160; checkBin = k; checkLevel = b;
    }
  }
};
