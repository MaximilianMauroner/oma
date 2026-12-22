#pragma once
// Everything worth tuning about the sound.
constexpr int FS = 48000;
constexpr int BLOCK = 48;  // 1 ms
// Android asks makers for 90 dB SPL = -22.4 dBFS rms. Real phones vary by several dB.
constexpr float MIC_FS_SPL = 109.4f;

struct Settings {
  // dB per ear at 500 Hz (shelf), 1 kHz, 2 kHz, 3.5 kHz (shelf).
  // A modest starting guess for age-related hearing loss, NOT a fitting. Adjust it from a hearing test.
  // 1 kHz adds much loudness and little clarity: turning it down makes room for s, f, t and k at the same loudness.
  // More at 3.5 kHz whistles sooner, and then often at two pitches at once, which Whistle misses.
  float eqLeft[4] = {-3, -5, 5, 8}, eqRight[4] = {-3, -5, 5, 8};

  float boostDb = 29;                 // gain for speech at 65 dB SPL; the volume buttons come on top
  float compRatio = 8.0f;             // near and far voices end up about equally loud
  float compressFromSpl = 60;         // quieter than this gets full gain but no more
  float expandBelowSpl = 66;          // turn down room noise below this
  float limitHold = 0.9995f;          // limiter release, 40 ms
  int howlAfterMs = 3000;             // 700 was set off by loud speech close to the phone

  // Hard digital maximum, chosen by ear on one pair of headphones: 1.5 dB more started to distort.
  // At full volume speech is then at least about 90 dB, with peaks above 100 dB: too loud for more than
  // a short while. Other headphones can be louder. DO NOT RAISE; lower it if you can.
  // For the earlier, much safer limit use ceiling 0.056 and boostDb 13.
  float ceiling = 0.316f;
};
