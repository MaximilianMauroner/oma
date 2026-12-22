#pragma once
// Turns down steady background sound separately in 7 pitch ranges. Adds no block delay:
// the ranges are made by subtraction, so with nothing to change they add up to the input.
// A fixed tone makes words clearer: less boom, more of the range where s, f, t and k are.
// (Lifting soft consonants quickly was tried: it flattened the words and measured worse.)
#include <algorithm>
#include <cmath>
#include "settings.h"
#include "dsp.h"

class NoiseCut {
 public:
  static constexpr int N = 7;
  bool on = true;
  float tone = 0.5f, speechCut = 3;
  float idleOver = 6.3f;            // 8 dB above the noise floor counts as a voice
  float faint = 1.6e-6f;            // -58 dB: quieter than this at the phone is never a voice worth hearing
  float wait = 800;                 // ms
  float idleCut = 18;               // dB more once nobody has spoken for a while: no hush in a quiet room
  float openUp = 0.15f, close = 0.005f;  // how fast each range opens and closes, per ms
  float calm = 0;                   // dB
  bool byPitch = true, pitch = false;  // a pause ends when Voiced hears someone (set by Chain)
  float fade = 2000;                 // ms, to turn down in a pause
  // Many words start with s, f, t, k or h, which have no pitch. So in a pause, a sudden sound opens everything at once, on trial:
  // if no voice follows it closes again, and the next sound has to stand out more, until someone speaks or `trust` ms go by.
  float sudden = 10, doubtStep = 3;  // dB above the noise; dB more after each false alarm
  bool sound = true;                 // set by Chain: something began that both mics hear
  int trialMs = 300;                 // Voiced needs 70 to 300 ms to notice someone
  float trust = 8000;
  float snap = 0.3f, shutUp = 0.15f; // how fast it opens for a trial, and closes after a knock, per ms
  float maxCut = 6, bias = 5.0f;   // dB; 9 made pauses quieter but words less clear
  NoiseCut() {
    const float f[N - 1] = {250, 500, 1000, 2000, 3500, 5500};
    for (int k = 0; k < N - 1; k++) split[k] = Biquad::pass(f[k], false);
    for (int k = 0; k < N; k++) { gain[k] = 1; pw[k] = quick[k] = 0; low[k] = low2[k] = 1; floor[k] = 1e-12f; }
    top[0] = top[1] = Biquad::pass(8500, false);
  }
  void process(const float *in, float *out) {
    float band[N][BLOCK];
    for (int i = 0; i < BLOCK; i++) {
      float x = top[1].run(top[0].run(in[i]));  // above 8.5 kHz there is mostly hiss
      for (int k = 0; k < N - 1; k++) { float lo = split[k].run(x); band[k][i] = lo; x -= lo; }
      band[N - 1][i] = x;
    }
    // Noise = the quietest moment of the last 1 to 2 seconds; speech always has gaps.
    bool turn = ++ms >= 1000;
    if (turn) ms = 0;
    for (int i = 0; i < BLOCK; i++) out[i] = 0;
    float over[N];
    for (int k = 0; k < N; k++) {
      float e = 0;
      for (float x : band[k]) e += x * x;
      e /= BLOCK;
      pw[k] += (e - pw[k]) * 0.06f;             // about 16 ms, for judging the noise
      quick[k] += (e - quick[k]) * (e > quick[k] ? 0.4f : 0.06f);  // about 2 ms, to catch consonants
      if (++age > 100 * N) low[k] = std::min(low[k], pw[k]);
      floor[k] = std::max(1e-13f, bias * std::min(low[k], low2[k]));
      if (turn) { low2[k] = low[k]; low[k] = pw[k]; }
      over[k] = 10 * log10f(std::max(quick[k], 1e-14f) / floor[k]);
    }
    // Someone is speaking if a voice range stands well clear of the noise. Consonants come
    // right before and after, so the high ranges then stay mostly open for a moment.
    if (std::max({over[1], over[2], over[3]}) > 10) speech = 200; else if (speech > 0) speech--;
    // Noise flickers but averages out; even a faint voice stays above it. Averaged over 60 ms, that ends the
    // pause; anything loud ends it at once. After `wait` ms without either, everything fades down.
    bool voice = pitch;
    for (int k = 0; k < N; k++) slow[k] += (quick[k] - slow[k]) / 60;
    for (int k = 1; k < 4; k++) {
      if (!byPitch) voice |= (over[k] > 14 && quick[k] > 4 * faint) || (slow[k] > idleOver * floor[k] && slow[k] > faint);
    }
    bool start = false;
    for (int k = 3; k < N; k++) start |= sound && over[k] > sudden + doubtStep * doubt && quick[k] > faint / 4;
    if (shut > 0) shut--;
    if (doubt > 0) doubt = std::max(0.f, doubt - 1 / trust);
    if (voice) { idle = 0; doubt = 0; trial = 0; } else if (idle < wait + fade) idle++;
    if (trial > 0) { if (--trial == 0) doubt = std::min(6.f, doubt + 1); }
    else if (start && !shut && idle > wait) trial = trialMs;
    float deep = trial > 0 ? 0 : idleCut * std::max(0.f, idle - wait) / fade;
    static const float trim[N] = {-7, -3, 0, 1, 3, 4, 2};           // fixed tone, dB
    for (int k = 0; k < N; k++) {
      // Noise flickers up for an instant, a voice stays: short peaks need to stand out by `calm` dB more to open a range.
      float steady = 10 * log10f(std::max(slow[k], 1e-14f) / floor[k]);
      float open = std::min(1.f, std::max(0.f, (std::max(steady, over[k] - calm) - 2) / 7));
      float cut = maxCut * (1 - open);
      if ((speech || trial > 0) && k >= 3) cut = std::min(cut, speechCut);
      cut += deep;
      float want = !on || age < 1000 * N ? 1.f : powf(10, (tone * trim[k] - cut) / 20);
      float g = gain[k], to = g + (want - g) * (want > g ? (trial > 0 ? snap : openUp) : shut > 0 ? shutUp : close);
      for (int i = 0; i < BLOCK; i++) out[i] += band[k][i] * (g + (to - g) * (i + 1) / BLOCK);
      gain[k] = to;
    }
    if (age > 1 << 30) age = 1000 * N;
  }

  bool trying() const { return trial > 0; }
  bool fresh() const { return trial > trialMs - 15; }  // just begun: a knock is loud from the start, the first sound of a word is softer than the voice
  void giveUp() { trial = 0; shut = 60; doubt = std::min(6.f, doubt + 1); }

 private:
  Biquad split[N - 1], top[2];
  float gain[N], pw[N], quick[N], slow[N] = {}, low[N], low2[N], floor[N];
  int ms = 0, age = 0, speech = 0, idle = 0, trial = 0, shut = 0;
  float doubt = 0;
};
