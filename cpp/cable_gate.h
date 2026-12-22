#pragma once
// Turns down the wearer's own voice using the mic in the headphone cable.
// That mic hangs near the wearer's mouth, so it hears the wearer well before the phone does.
// With the phone worn low, other people reach the cable mic first too, just by less. How much depends on
// the headphones and on where the phone hangs, so the wearer's head start is learned while they talk
// (again each time headphones are plugged in). Until it is known, nothing is turned down.
#include <algorithm>
#include <cmath>
#include "settings.h"

class CableGate {
 public:
  static constexpr int M = 110;    // looks at +-2.3 ms, 79 cm of air
  int minLead = 33;                // samples: 0.7 ms, 24 cm further to the phone than to the cable mic. Less is never the wearer
  int maxLead = 70;                // samples: 1.5 ms, 50 cm. Worn, the two mics are never that far apart; then the headphones lie on a table
  int width = 8;                   // a voice counts as the wearer's down to this much below the learned head start
  float needMs = 1500;             // this much matching speech before anything is turned down
  float sure = 0.3f;               // learn only from sound that is this alike at both mics (0 to 1)
  int own = 0;                     // the learned head start in samples, 0 = not known yet
  float down = 0.03f, up = 0.03f;  // how fast the wearer's voice fades down and back, per ms
  float ownDb = -14, attack = 0.1f, enter = 0.4f, other = -0.4f;
  int holdMs = 200;                // stay down through the gaps between words, unless someone else clearly speaks
  float keep = 0.98f;              // how long sound is compared: about 50 ms, steadier with noise
  float loudRatio = 4;             // how far speech must stand out from the background
  float clear = 0.3f;              // how alike the two mics must sound (0 to 1); rumble and rustle have no clear direction
  float minOwnDb = -59;            // the wearer is never this faint at the cable mic
  float rubOver = 9, rubMax = 18;  // dB. Clothes rubbing on the phone are loud in its mic only; a voice reaches both
  float rub = 0;                   // how much is being cut for that right now, dB
  bool on = true;
  int state = 0;                   // -1 wearer, 0 quiet, +1 someone else
  float evidence = 0;
  float jump = 4, apart = 5;       // a new sound in the room rises this many times at the cable mic, and is not this many dB too loud at the phone
  bool sudden = false;             // such a sound just began. Rustling and knocks on one mic do not count
  float step(const float *phone, const float *cable) {
    float e[2] = {};
    for (int m = 0; m < 2; m++) for (int i = 0; i < BLOCK; i++) { float y = whiten(m, (m ? cable : phone)[i]); h[m][M + i] = y; e[m] += y * y; }
    for (int m = 0; m < 2; m++) { pw[m] = pw[m] * keep + e[m]; fast[m] += (e[m] - fast[m]) * 0.4f; }
    sudden = fast[1] > jump * before && 10 * log10f((fast[0] + 1e-9f) / (fast[1] + 1e-9f)) - usual < apart;
    before += (e[1] - before) / 200;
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
    float mine = -1e9f, rest = -1e9f, table = -1e9f, scale = sqrtf(pw[0] * pw[1]) + 1e-12f;
    for (int i = 0; i <= 2 * M; i++) {
      float x = corr[i];
      if (own && i - M > maxLead + 6) table = std::max(table, x);
      else if (own && i - M >= own - width) mine = std::max(mine, x); else if (!own || i - M < own - width - 6) rest = std::max(rest, x);
    }
    if (table > 1.25f * mine) rest = std::max(rest, table);
    // Compared with the usual difference between the mics, so a covered or missing cable mic does not mute everything.
    float ratio = 10 * log10f((pw[0] + 1e-9f) / (pw[1] + 1e-9f)), extra = ratio - usual;
    if (loud) usual += (ratio - usual) / 4000;
    float cutTo = loud && extra > rubOver && std::max(mine, rest) < clear * scale ? std::min(rubMax, 1.5f * (extra - rubOver) + 6) : 0;
    rub += (cutTo - rub) * (cutTo > rub ? 0.2f : 0.01f);
    if (std::max(mine, rest) < clear * scale) loud = false;
    near = std::max(10 * log10f(pw[1] * (1 - keep) / BLOCK + 1e-15f), near - 0.02f);
    bool may = near > minOwnDb;
    if (loud && may && std::max(mine, rest) > sure * scale) learn();
    float vote = !loud ? 0 : !own || (mine > rest && !may) ? -0.3f : std::min(1.f, std::max(-1.f, 6 * (mine - rest) / scale));
    evidence += (vote - evidence) * (!loud ? 0.004f : vote > evidence ? attack : 0.04f);
    if (evidence > enter) { state = -1; hold = holdMs; }
    else if (hold > 0 && evidence > other) hold--;
    else { hold = 0; state = loud ? 1 : 0; }
    float to = on && state < 0 ? ownDb : 0;
    gain += (to - gain) * (to < gain ? down : up);
    return powf(10, (gain - rub) / 20);
  }
 private:
  float seen[M + 1] = {}, total = 0;
  void learn() {
    int at = int(std::max_element(corr, corr + 2 * M + 1) - corr) - M;
    if (at < minLead || at > maxLead) return;
    seen[at]++; total++;
    if (total > 20000) { total = 0; for (float &x : seen) total += x *= 0.5f; }  // follow slow changes
    if (int(total) % 50) return;
    auto sum = [&](int c) { float x = 0; for (int i = std::max(minLead, c - 4); i <= std::min(M, c + 4); i++) x += seen[i]; return x; };
    // One steady head start is the wearer; the longest, if there are several. No clear one: other people, echoes or rustling.
    int c = maxLead;
    while (c >= minLead && sum(c) < 0.3f * total) c--;
    if (c < minLead) { own = 0; return; }
    int top = c;
    for (int i = c; i >= std::max(minLead, c - 8); i--) if (sum(i) > sum(top)) top = i;
    if (sum(top) > needMs) own = top;
  }
  float h[2][M + BLOCK] = {}, corr[2 * M + 1] = {}, z[2][3] = {}, pw[2] = {}, fast[2] = {}, before = 1e-7f, noise = 1e-7f, usual = 0, gain = 0, near = -150;
  int hold = 0;
  float whiten(int m, float x) {
    float d = x - 0.97f * z[m][0]; z[m][0] = x;
    z[m][1] += 0.45f * (d - z[m][1]); z[m][2] += 0.45f * (z[m][1] - z[m][2]);
    return z[m][2];
  }
};
