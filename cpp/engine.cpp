// Mic -> hearing DSP -> wired headphones, using Android's AAudio directly.
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <sched.h>
#include <sys/system_properties.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <vector>
#include "settings.h"
#include "chain.h"

namespace {
std::atomic<bool> muteOwn{false}, moving{false}, voiceNet{false};
std::atomic<int> reserve{192};  // remembered while the app lives; grows if the mic runs dry
struct Engine {
  AAudioStream *in = nullptr, *out = nullptr;
  Chain chain;  // mic a = phone, mic b = headphone cable (after setup.sh oneplus6)
  HearingDsp &dsp = chain.dsp;
  CableGate &gate = chain.gate;
  std::atomic<int> ownMs{0}, talkMs{0};
  std::vector<float> mic, l, r, a, b;
  int ch = 1;
  uint32_t seed = 1;
  bool hiss = false;
  std::atomic<bool> dead{false};
  std::atomic<int> drained{0}, missing{0};
  int calls = 0, preset = 0, have = 0, low = INT32_MAX, margin = reserve, seconds = 0, xruns = 0;
  std::atomic<int> queue{0}, gaps{0};
  bool pinned = false, i16 = false, filling = true, lastBlock = false;
  std::vector<int16_t> raw;
  std::vector<float> tape;  // test recording: mic, left ear
  std::atomic<int> tapeAt{-1};
} *e = nullptr;
std::mutex lock;
int32_t lastError = 0;

int32_t readMic(Engine &g, float *m, int32_t n) {
  if (!g.i16) return AAudioStream_read(g.in, m, n, 0);
  int32_t k = AAudioStream_read(g.in, g.raw.data(), n, 0);
  for (int i = 0; i < k * g.ch; i++) m[i] = g.raw[i] / 32768.f;
  return k;
}

int debugProp(const char *n, int d) { char v[PROP_VALUE_MAX]; return __system_property_get(n, v) > 0 ? atoi(v) : d; }

aaudio_data_callback_result_t onAudio(AAudioStream *s, void *u, void *data, int32_t n) {
  auto &g = *static_cast<Engine *>(u);
  auto *o = static_cast<float *>(data);
  if (!g.pinned) {  // the four small cores are fast enough and need far less power
    g.pinned = true;
    cpu_set_t c; CPU_ZERO(&c); for (int i = 0; i < 4; i++) CPU_SET(i, &c);
    if (debugProp("debug.hearing.small", 1)) sched_setaffinity(0, sizeof c, &c);
  }
  float *m = g.mic.data();
  const int C = g.ch;
  // Take in everything the mic has, so the true queue length is known.
  int32_t k;
  while (g.have < 4096 && (k = readMic(g, m + g.have * C, 480)) > 0) g.have += k;
  if (g.have < n && !g.filling) {  // ran dry: pause once and refill a slightly larger reserve
    g.filling = true; g.gaps++; g.missing += n - g.have; g.chain.cancel.jumped(n - g.have);
    if (g.seconds > 1) reserve = g.margin = std::min(g.margin + 96, 960);
    for (int i = 0; i < g.have * C; i++) m[i] *= 1.f - float(i / C + 1) / g.have;  // fade out what is left
    std::fill(m + g.have * C, m + n * C, 0.f);
    g.have = n;
    g.lastBlock = true;
  } else g.lastBlock = false;
  if (g.filling && g.have >= n + g.margin) {
    g.filling = false; g.calls = 0; g.low = INT32_MAX;
    for (int i = 0; i < n * C; i++) m[i] *= float(i / C) / n;  // fade back in
  }
  if (g.filling && !g.lastBlock) {
    std::fill(o, o + 2 * n, 0.f);
    g.missing += n; g.chain.cancel.jumped(n);  // what is played from now on comes back that much later
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
  }
  // Whatever is always left over during a second is needless delay, so skip it.
  g.low = std::min(g.low, g.have - n);
  if (++g.calls >= FS / n) {
    int32_t extra = g.low - g.margin;
    if (extra > 24) {
      for (int i = 0; i < 48 * C; i++) m[extra * C + i] = (m[i] * (48 - i / C) + m[extra * C + i] * (i / C)) / 48;  // blend the join
      std::copy(m + extra * C, m + g.have * C, m);
      g.have -= extra; g.drained += extra; g.chain.cancel.jumped(-extra);
    }
    g.calls = 0; g.low = INT32_MAX; g.seconds++;
    int32_t x = AAudioStream_getXRunCount(s);  // output stuttered: give it one more chunk
    if (x > g.xruns) { g.xruns = x; AAudioStream_setBufferSizeInFrames(s, AAudioStream_getBufferSizeInFrames(s) + 48); }
  }
  for (int i = 0; i < n; i++) { g.a[i] = m[i * C]; g.b[i] = m[i * C + C - 1]; }
  g.gate.on = muteOwn && C == 2;
  g.chain.useNet = voiceNet;
  // Phone in the hand while walking: voices from behind also reach the cable first, so only turn down a little.
  g.gate.ownDb = moving ? -6 : CableGate().ownDb;
  for (int i = 0; i + BLOCK <= n; i += BLOCK) {
    g.chain.step(&g.a[i], &g.b[i], &g.l[i], &g.r[i]);
    if (g.gate.state) { g.talkMs++; if (g.gate.state < 0) g.ownMs++; }
  }
  int at = g.tapeAt;
  if (at >= 0 && at + 3 * n <= int(g.tape.size())) {
    // Loop test: quiet hiss instead of the mic, from 1 s to 5 s, to time headphones -> air -> mic.
    if (g.hiss) for (int i = 0; i < n; i++) {
      g.seed = g.seed * 1664525u + 1013904223u;
      int t = at / 3 + i;
      g.l[i] = g.r[i] = t > FS && t < 5 * FS ? (int32_t(g.seed) >> 16) / 32768.f * 0.05f : 0.f;
    }
    for (int i = 0; i < n; i++) { g.tape[at + 3 * i] = g.a[i]; g.tape[at + 3 * i + 1] = g.b[i]; g.tape[at + 3 * i + 2] = g.l[i]; }
    g.tapeAt = at + 3 * n;
  }
  for (int i = 0; i < n; i++) { o[2 * i] = g.l[i]; o[2 * i + 1] = g.r[i]; }
  std::copy(m + n * C, m + g.have * C, m);
  g.have -= n;
  g.queue = g.have;
  return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
void onError(AAudioStream *, void *u, aaudio_result_t) { static_cast<Engine *>(u)->dead = true; }

void closeAll() {
  if (!e) return;
  if (e->out) { AAudioStream_requestStop(e->out); AAudioStream_close(e->out); }
  if (e->in) { AAudioStream_requestStop(e->in); AAudioStream_close(e->in); }
  delete e; e = nullptr;
}

AAudioStream *open(Engine *g, bool input, int dev, int cb, int preset = 0, bool i16 = false, int ch = 1) {
  AAudioStreamBuilder *b; AAudio_createStreamBuilder(&b);
  AAudioStreamBuilder_setDirection(b, input ? AAUDIO_DIRECTION_INPUT : AAUDIO_DIRECTION_OUTPUT);
  AAudioStreamBuilder_setDeviceId(b, dev);
  AAudioStreamBuilder_setSampleRate(b, FS);
  AAudioStreamBuilder_setChannelCount(b, input ? ch : 2);
  AAudioStreamBuilder_setFormat(b, i16 ? AAUDIO_FORMAT_PCM_I16 : AAUDIO_FORMAT_PCM_FLOAT);
  AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
  AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_EXCLUSIVE);
  if (input) {
    AAudioStreamBuilder_setInputPreset(b, preset);
  } else {
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_MEDIA);  // the volume buttons control it
    AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_SPEECH);
    if (cb) AAudioStreamBuilder_setFramesPerDataCallback(b, cb);
    AAudioStreamBuilder_setDataCallback(b, onAudio, g);
  }
  AAudioStreamBuilder_setErrorCallback(b, onError, g);
  AAudioStream *s = nullptr;
  lastError = AAudioStreamBuilder_openStream(b, &s);
  AAudioStreamBuilder_delete(b);
  return lastError == AAUDIO_OK ? s : nullptr;
}

// Use the first setting that the phone gives a fast path; otherwise plain voice recognition.
void openMic(Engine *g, int dev) {
  const int presets[] = {AAUDIO_INPUT_PRESET_VOICE_RECOGNITION, AAUDIO_INPUT_PRESET_UNPROCESSED, AAUDIO_INPUT_PRESET_VOICE_PERFORMANCE};
  for (int ch : {2, 1}) for (int p : presets) for (bool i16 : {false, true}) {
    AAudioStream *s = open(g, true, dev, 0, p, i16, ch);
    if (!s) continue;
    __android_log_print(ANDROID_LOG_INFO, "HearingAmp", "mic ch %d preset %d i16 %d: mode %d burst %d share %d", AAudioStream_getChannelCount(s), p, i16,
        AAudioStream_getPerformanceMode(s), AAudioStream_getFramesPerBurst(s), AAudioStream_getSharingMode(s));
    if (AAudioStream_getPerformanceMode(s) == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY) { g->in = s; g->preset = p; g->i16 = i16; g->ch = ch; return; }
    AAudioStream_close(s);
  }
  g->preset = presets[0];
  g->in = open(g, true, dev, 0, presets[0]);
}

double latencyMs(AAudioStream *s, bool input) {
  int64_t f, t; timespec now;
  if (AAudioStream_getTimestamp(s, CLOCK_MONOTONIC, &f, &t) != AAUDIO_OK) return -1;
  clock_gettime(CLOCK_MONOTONIC, &now);
  double ns = now.tv_sec * 1e9 + now.tv_nsec;
  int64_t app = input ? AAudioStream_getFramesRead(s) : AAudioStream_getFramesWritten(s);
  double when = t + (app - f) * 1e9 / FS;  // when the app's current frame is at the hardware
  return (input ? ns - when : when - ns) / 1e6;
}
}  // namespace

#define FN(R, N) extern "C" JNIEXPORT R JNICALL Java_at_hearing_amp_Engine_##N
FN(jint, start)(JNIEnv *, jclass, jint micId, jint outId) {
  std::lock_guard<std::mutex> g(lock);
  closeAll();
  // Ask for the direct hardware path (MMAP) for this app only. Same call Google's Oboe library uses.
  if (void *lib = dlopen("libaaudio.so", RTLD_NOW))
    if (auto f = reinterpret_cast<int32_t (*)(int32_t)>(dlsym(lib, "AAudio_setMMapPolicy")))
      __android_log_print(ANDROID_LOG_INFO, "HearingAmp", "mmap request: %d", f(2 /* auto */));
  e = new Engine;
  openMic(e, micId);
  if (!e->in || !(e->out = open(e, false, outId, debugProp("debug.hearing.cb", 96)))) { closeAll(); return lastError; }
  if (AAudioStream_getSampleRate(e->in) != FS || AAudioStream_getSampleRate(e->out) != FS ||
      AAudioStream_getChannelCount(e->in) != e->ch || AAudioStream_getChannelCount(e->out) != 2 ||
      AAudioStream_getDeviceId(e->out) != outId) { closeAll(); return -1; }  // never fall back to the speaker
  e->raw.resize(16384); e->mic.resize(16384); e->a.resize(8192); e->b.resize(8192); e->l.resize(8192); e->r.resize(8192);
  AAudioStream_setBufferSizeInFrames(e->out, 2 * std::max(96, AAudioStream_getFramesPerBurst(e->out)));
  if ((lastError = AAudioStream_requestStart(e->in)) || (lastError = AAudioStream_requestStart(e->out))) closeAll();
  return lastError;
}
FN(void, stop)(JNIEnv *, jclass) { std::lock_guard<std::mutex> g(lock); closeAll(); }
FN(void, moving)(JNIEnv *, jclass, jboolean b) { moving = b; }
FN(void, muteOwn)(JNIEnv *, jclass, jboolean b) { muteOwn = b; }
FN(void, voiceNet)(JNIEnv *, jclass, jboolean b) { voiceNet = b; }
FN(jboolean, healthy)(JNIEnv *, jclass) { std::lock_guard<std::mutex> g(lock); return e && !e->dead; }
FN(jstring, status)(JNIEnv *j, jclass) {
  std::lock_guard<std::mutex> g(lock);
  char s[800] = "stopped";
  if (e) snprintf(s, sizeof s, "%s%s, hears %s, wearer %d of %d ms talk, head start %d | voices %.0f, mic %.0f dB SPL, limiter %.0f dB%s, whistles %d (%d Hz, -%.0f dB), feedback %s %.0f dB at %.1f ms | delay in %.1f + out %.1f ms | burst in %d out %d buf %d | "
      "mode in %d out %d share in %d out %d dev in %d out %d | underruns %d missing %d in %d gaps, drained %d, reserve %d", moving ? "WALKING" : "still", voiceNet ? ", VOICE NET" : "", e->gate.state < 0 ? "WEARER" : e->gate.state ? "OTHER" : "quiet", e->ownMs.exchange(0), e->talkMs.exchange(0), e->gate.own, e->chain.voiceSpl, e->chain.quickSpl, e->dsp.limiterDb,
      e->dsp.howl ? " HOWL" : "", e->chain.whistle.found, e->chain.whistle.hz, e->chain.whistle.cut, e->chain.cancel.active() ? "REMOVED" : "none", e->chain.cancel.removedDb, e->chain.cancel.lag / 48.0, latencyMs(e->in, true) + e->queue * 1000.0 / FS, latencyMs(e->out, false), AAudioStream_getFramesPerBurst(e->in),
      AAudioStream_getFramesPerBurst(e->out), AAudioStream_getBufferSizeInFrames(e->out), AAudioStream_getPerformanceMode(e->in),
      AAudioStream_getPerformanceMode(e->out), AAudioStream_getSharingMode(e->in), AAudioStream_getSharingMode(e->out),
      AAudioStream_getDeviceId(e->in), AAudioStream_getDeviceId(e->out), AAudioStream_getXRunCount(e->out), e->missing.load(), e->gaps.load(), e->drained.load(), e->margin);
  return j->NewStringUTF(s);
}
// Test aid, started only over USB debugging: keeps up to 5 minutes in memory, then writes it to a file.
FN(void, record)(JNIEnv *, jclass, jboolean hiss, jint sec) {
  std::lock_guard<std::mutex> g(lock);
  if (e) {
    e->tapeAt = -1; timespec w{0, 20000000}; nanosleep(&w, nullptr);  // let the audio thread leave the old tape
    e->tape.assign(std::min(std::max(int(sec), 1), 300) * FS * 3, 0); e->hiss = hiss; e->tapeAt = 0; }
}
FN(void, save)(JNIEnv *j, jclass, jstring path) {
  std::lock_guard<std::mutex> g(lock);
  if (!e || e->tapeAt < 0) return;
  const char *c = j->GetStringUTFChars(path, nullptr);
  if (FILE *f = fopen(c, "wb")) { fwrite(e->tape.data(), 4, e->tapeAt, f); fclose(f); }
  e->tapeAt = -1; timespec w{0, 20000000}; nanosleep(&w, nullptr);
  std::vector<float>().swap(e->tape);
  j->ReleaseStringUTFChars(path, c);
}
