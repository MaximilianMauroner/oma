#pragma once
// Everything worth tuning about the sound.
constexpr int FS = 48000;
constexpr int BLOCK = 48;  // 1 ms
// Android asks makers for 90 dB SPL = -22.4 dBFS rms. Real phones vary by several dB.
constexpr float MIC_FS_SPL = 109.4f;

struct Settings {
  // dB per ear at 500 Hz (shelf), 1 kHz, 2 kHz, 3.5 kHz (shelf).
  // A modest starting guess for age-related hearing loss, NOT a fitting. Adjust it from a hearing test.
  float eqLeft[4] = {-3, 0, 4, 6}, eqRight[4] = {-3, 0, 4, 6};

  float boostDb = 11;                 // gain for speech at 65 dB SPL; the volume buttons come on top
  float compRatio = 5.0f;             // near and far voices end up about equally loud
  float compressFromSpl = 60;         // quieter than this gets full gain but no more
  float expandBelowSpl = 60;          // turn down room noise below this
  float levelRelease = 0.002f;        // 0.5 s: slow compression keeps the shape of words
  float limitHold = 0.9995f;          // limiter release, 40 ms
  int howlAfterMs = 3000;             // 700 was set off by loud speech close to the phone

  // Hard digital maximum. If full output is about 1 V rms and the headphones are
  // 100 dB/mW, 32 ohm (115 dB/V), this is about 90 dB SPL. UNMEASURED: do not raise.
  float ceiling = 0.056f;
};
