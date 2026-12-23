#pragma once
// Everything between the mics and the ears, one millisecond at a time. The app and the tests both use this.
#include "settings.h"
#include "dsp.h"
#include "noise_cut.h"
#include "cable_gate.h"
#include "voiced.h"
#include "whistle.h"
#include "cancel.h"
#include "voice_net.h"

struct Chain {
  HearingDsp dsp;
  CableGate gate;
  NoiseCut noise;
  Voiced voiced;
  Whistle whistle;
  Cancel cancel;
  gn::Voice net;                             // off unless asked for. Tells voices from noise; NoiseCut then only sets the tone and fades down pauses
  // Only while someone talks. In a pause NoiseCut works as it does alone: the network would take the lone s at the start of a word for noise.
  bool useNet = false;
  float wet = 0, wetMs = 800; int since = 1 << 20;
  const float cutAlone = NoiseCut().maxCut, speechCutAlone = NoiseCut().speechCut;
  // The volume follows people talking and nothing else, and stands still in between.
  float voiceSpl = 68;                       // how loud people here talk, at the phone
  float quickSpl = 0, pow10 = 0;
  float up = 200, down = 1500, most = 12;    // ms, to follow a louder or softer voice; dB, so a knock hardly counts
  float loudest = 78, usual = 68;            // dB. Anyone louder than this at the phone is most likely the wearer: never let that make others quiet
  // NoiseCut opens on trial for the first sound of a word. That is softer than the voice that follows; a knock is loud from the start.
  float trialMargin = -6, knock = -6;        // dB; dB against the voices
  int silent = 0;
  float above = 6;                           // dB: the loud parts of words matter, not the average
  float margin = -3;                         // anything that would come out louder than the voices by 3 dB is turned down at once ...
  float quickMs = 500;                       // ... and let go again over this long
  float past[10] = {68, 68, 68, 68, 68, 68, 68, 68, 68, 68};  // the last half second
  int at = 0, tick = 0;
  bool wasOwn = false;
  float g0 = 0;
  void step(const float *mic, const float *cable, float *l, float *r) {
    float phone[BLOCK]; cancel.remove(mic, phone);
    float to = gate.step(phone, cable) * whistle.step1ms(phone), clean[BLOCK], e = 0;
    noise.pitch = voiced.step(phone); noise.sound = gate.sudden;
    net.on = useNet || wet > 0;              // fades out before it stops
    float voice[BLOCK]; net.step(phone, voice);
    since = voiced.on ? 0 : std::min(since + 1, 1 << 20);
    float w1 = useNet && net.ok && since < wetMs ? std::min(1.f, wet + 0.02f) : std::max(0.f, wet - 0.005f);
    for (int j = 0; j < BLOCK; j++) voice[j] = phone[j] + (voice[j] - phone[j]) * (wet + (w1 - wet) * (j + 1) / BLOCK);
    wet = w1; noise.maxCut = cutAlone * (1 - wet); noise.speechCut = speechCutAlone * (1 - wet);
    noise.process(voice, clean);
    for (float x : clean) e += x * x;
    pow10 += (e / BLOCK - pow10) * 0.1f;
    float now = 10 * log10f(pow10 + 1e-12f) + MIC_FS_SPL + 3;
    bool own = gate.on && gate.state < 0;    // the wearer's loud voice must not turn down the answer
    // It takes a moment to recognise the wearer: go back to the loudness from before they started.
    if (own && !wasOwn) voiceSpl = std::min(voiceSpl, past[(at + 1) % 10]);
    wasOwn = own;
    if (!own && ++tick % 50 == 0) past[at = (at + 1) % 10] = voiceSpl;
    if (voiced.on && !own && gate.rub < 3 && now > voiceSpl - 25) voiceSpl += std::min(most, std::max(-most, now - voiceSpl)) / (now > voiceSpl ? up : down);
    if (voiced.on && !own) silent = 0; else if (++silent > 5000) voiceSpl += (usual - voiceSpl) / 3000;  // nobody talking: back to normal
    voiceSpl = std::min(loudest, std::max(50.f, voiceSpl));
    quickSpl += (now - quickSpl) / (now > quickSpl ? 3 : quickMs);
    if (noise.fresh() && now > voiceSpl + knock) noise.giveUp();
    dsp.heldSpl = std::max(voiceSpl + above, quickSpl - (noise.trying() ? trialMargin : margin));
    dsp.process(clean, l, r);
    for (int j = 0; j < BLOCK; j++) { float x = g0 + (to - g0) * (j + 1) / BLOCK; l[j] *= x; r[j] *= x; }
    g0 = to;
    cancel.played(l, r);
  }
};
