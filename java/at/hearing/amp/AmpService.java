package at.hearing.amp;

import android.app.*;
import android.content.*;
import android.content.pm.ServiceInfo;
import android.hardware.*;
import android.media.*;
import android.os.*;
import android.util.Log;

/** Waits for wired headphones. While they are plugged in, the mic runs; otherwise everything is off. */
public class AmpService extends Service {
    static int state = R.string.off, error;
    static AmpService self;
    private final Handler h = new Handler(Looper.getMainLooper());
    private AudioManager am;
    private PowerManager.WakeLock wake;
    private int outId = 0;
    private boolean ready;

    private final AudioDeviceCallback devices = new AudioDeviceCallback() {
        @Override public void onAudioDevicesAdded(AudioDeviceInfo[] d) { update(); }
        @Override public void onAudioDevicesRemoved(AudioDeviceInfo[] d) { update(); }
    };
    // Only while running, when the processor is awake anyway.
    private final Runnable check = new Runnable() {
        @Override public void run() {
            Log.i("HearingAmp", Engine.status());
            if (!Engine.healthy()) { outId = 0; update(); } else h.postDelayed(this, 30000);
        }
    };

    static SharedPreferences prefs(Context c) { return c.getSharedPreferences("amp", MODE_PRIVATE); }
    static boolean on(Context c) { return prefs(c).getBoolean("on", true); }
    static boolean voiceNet(Context c) { return prefs(c).getBoolean("voiceNet", false); }
    static boolean muteOwn(Context c) { return prefs(c).getBoolean("ownQuiet", true); }

    // Walking shakes the phone by 1 to 3 m/s²; on a table or on someone sitting it is far less.
    private float mean = 9.8f, shake = 0;
    private int still = 0;
    private final SensorEventListener motion = new SensorEventListener() {
        @Override public void onSensorChanged(SensorEvent e) {
            float x = e.values[0], y = e.values[1], z = e.values[2], g = (float) Math.sqrt(x * x + y * y + z * z), d = g - mean;
            mean += d * 0.05f;
            shake += (d * d - shake) * 0.08f;  // about 1 s
            if (shake > 0.5f) { still = 0; Engine.moving(true); }
            else if (++still == 30) Engine.moving(false);  // 3 s after the last step
        }
        @Override public void onAccuracyChanged(Sensor s, int a) { }
    };
    private void watchMotion(boolean on) {
        SensorManager m = getSystemService(SensorManager.class);
        m.unregisterListener(motion);
        mean = 9.8f; shake = 0; still = 0;
        Engine.moving(false);
        if (on) m.registerListener(motion, m.getDefaultSensor(Sensor.TYPE_ACCELEROMETER), 100000, 1000000, h);  // delivered once a second, to save power
    }

    // Test recording. Only the adb shell (or root) holds DUMP, so other apps can't trigger it.
    private final BroadcastReceiver test = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) {
            if (i.hasExtra("net")) {  // the experimental voice network, see docs/voice-net.md
                prefs(c).edit().putBoolean("voiceNet", i.getBooleanExtra("net", false)).apply();
                Engine.voiceNet(voiceNet(c));
                return;
            }
            int sec = Math.max(1, Math.min(300, i.getIntExtra("sec", 12)));
            Engine.record(i.getBooleanExtra("hiss", false), sec);
            h.postDelayed(() -> Engine.save(getCacheDir() + "/test.f32"), sec * 1000L + 500);
        }
    };

    @Override public void onCreate() {
        self = this;
        am = getSystemService(AudioManager.class);
        wake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "hearing:amp");
        getSystemService(NotificationManager.class).createNotificationChannel(
            new NotificationChannel("amp", getString(R.string.app_name), NotificationManager.IMPORTANCE_LOW));
        Notification n = new Notification.Builder(this, "amp").setSmallIcon(R.drawable.ic_notification)
            .setContentTitle(getString(R.string.ready)).setOngoing(true)
            .setContentIntent(PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE)).build();
        try {
            startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE);
        } catch (SecurityException e) {  // Android restarted us, but the mic is no longer allowed: wait until the app is opened
            Log.w("HearingAmp", e.getMessage());
            stopSelf();
            return;
        }
        ready = true;
        am.registerAudioDeviceCallback(devices, h);
        registerReceiver(test, new IntentFilter("at.hearing.amp.TEST"), android.Manifest.permission.DUMP, h, RECEIVER_EXPORTED);
    }
    @Override public int onStartCommand(Intent i, int f, int id) { if (ready) update(); return START_STICKY; }
    @Override public IBinder onBind(Intent i) { return null; }

    private int find(int flag, int... types) {
        for (int t : types) for (AudioDeviceInfo d : am.getDevices(flag)) if (d.getType() == t) return d.getId();
        return 0;
    }

    void update() {
        if (!ready) return;
        int out = on(this) ? find(AudioManager.GET_DEVICES_OUTPUTS, AudioDeviceInfo.TYPE_WIRED_HEADPHONES,
            AudioDeviceInfo.TYPE_WIRED_HEADSET, AudioDeviceInfo.TYPE_USB_HEADSET) : 0;
        if (out != 0 && out == outId && Engine.healthy()) return;
        h.removeCallbacks(check);
        Engine.stop();
        watchMotion(false);
        outId = 0;
        if (out == 0) {
            state = on(this) ? R.string.plug_in : R.string.off;
            if (wake.isHeld()) wake.release();
        } else {
            if (!prefs(this).getBoolean("volumeSet", false)) {  // first time: start quietly
                am.setStreamVolume(AudioManager.STREAM_MUSIC, am.getStreamMaxVolume(AudioManager.STREAM_MUSIC) / 3, 0);
                prefs(this).edit().putBoolean("volumeSet", true).apply();
            }
            Engine.muteOwn(muteOwn(this));
            Engine.voiceNet(voiceNet(this));
            // The phone's own mic picks up the others; the one in the cable only helps to recognise the wearer.
            error = Engine.start(find(AudioManager.GET_DEVICES_INPUTS, AudioDeviceInfo.TYPE_BUILTIN_MIC), out);
            if (error == 0) {
                outId = out; state = R.string.listening;
                watchMotion(true);
                if (!wake.isHeld()) wake.acquire();
                h.postDelayed(check, 5000);
            } else {
                state = R.string.failed;
                Log.w("HearingAmp", "start failed: " + error);
                h.postDelayed(this::update, 2000);
            }
        }
        MainActivity.refresh();
    }

    @Override public void onDestroy() {
        if (!ready) { self = null; return; }
        am.unregisterAudioDeviceCallback(devices);
        unregisterReceiver(test);
        h.removeCallbacksAndMessages(null);
        Engine.stop();
        watchMotion(false);
        if (wake.isHeld()) wake.release();
        state = R.string.off; self = null;
    }
}
