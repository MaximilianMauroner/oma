#pragma once
// Turns down the wearer's own voice using the mic in the headphone cable.
// That mic hangs near the wearer's mouth, so it hears the wearer well before the phone does.
// Everyone else reaches both at nearly the same time. Nothing to learn, no loudness involved.
#include <algorithm>
#include <cmath>
#include "settings.h"

class CableGate {
 public:
  static constexpr int M = 110;    // looks at +-2.3 ms, 79 cm of air
  int minLead = 30;                // samples: 0.6 ms, 21 cm further to the phone than to the cable mic
  float ownDb = -16, attack = 0.1f, enter = 0.4f, other = -0.4f;
  int holdMs = 400;                // stay down through the gaps between words, unless someone else clearly speaks
  float keep = 0.98f;              // how long sound is compared: about 50 ms, steadier with noise
  float loudRatio = 4;             // how far speech must stand out from the background
  float clear = 0.3f;              // how alike the two mics must sound (0 to 1); rumble and rustle have no clear direction
  float minOwnDb = -59;            // the wearer is never this faint at the cable mic
  bool on = true;
  int state = 0;                   // -1 wearer, 0 quiet, +1 someone else
  float evidence = 0;
  float step(const float *phone, const float *cable) {
    float e[2] = {};
    for (int m = 0; m < 2; m++) for (int i = 0; i < BLOCK; i++) { float y = whiten(m, (m ? cable : phone)[i]); h[m][M + i] = y; e[m] += y * y; }
    for (int m = 0; m < 2; m++) pw[m] = pw[m] * keep + e[m];
    noise += (e[0] - noise) * (e[0] < noise ? 0.02f : 0.0002f);
    bool loud = pw[0] * (1 - keep) > loudRatio * noise + 1e-12f;
    // Comparing the mics is most of the work, so in silence it is skipped to save battery.
    if (loud) {
      for (int L = 0; L <= M; L++) {
        float p = 0, q = 0;
        for (int i = M; i < M + BLOCK; i++) { p += h[0][i] * h[1][i - L]; q += h[1][i] * h[0][i - L]; }
        corr[M + L] = corr[M + L] * keep + p;           // cable heard it L samples earlier
        if (L) corr[M - L] = corr[M - L] * keep + q;
      }
    } else for (float &c : corr) c *= keep;
    for (auto &x : h) std::copy(x + BLOCK, x + BLOCK + M, x);
    float mine = -1e9f, rest = -1e9f, scale = sqrtf(pw[0] * pw[1]) + 1e-12f;
    for (int i = 0; i <= 2 * M; i++) {
      float x = corr[i];
      if (i >= M + minLead) mine = std::max(mine, x); else if (i < M + minLead - 6) rest = std::max(rest, x);
    }
    if (std::max(mine, rest) < clear * scale) loud = false;
    near = std::max(10 * log10f(pw[1] * (1 - keep) / BLOCK + 1e-15f), near - 0.02f);
    bool may = near > minOwnDb;
    float vote = !loud ? 0 : mine > rest && !may ? -0.3f : std::min(1.f, std::max(-1.f, 6 * (mine - rest) / scale));
    evidence += (vote - evidence) * (!loud ? 0.004f : vote > evidence ? attack : 0.04f);
    if (evidence > enter) { state = -1; hold = holdMs; }
    else if (hold > 0 && evidence > other) hold--;
    else { hold = 0; state = loud ? 1 : 0; }
    float to = on && state < 0 ? ownDb : 0;
    gain += (to - gain) * 0.12f;                      // 8 ms, soft enough not to click
    return powf(10, gain / 20);
  }
 private:
  float h[2][M + BLOCK] = {}, corr[2 * M + 1] = {}, z[2][3] = {}, pw[2] = {}, noise = 1e-7f, gain = 0, near = -150;
  int hold = 0;
  float whiten(int m, float x) {
    float d = x - 0.97f * z[m][0]; z[m][0] = x;
    z[m][1] += 0.45f * (d - z[m][1]); z[m][2] += 0.45f * (z[m][1] - z[m][2]);
    return z[m][2];
  }
};
