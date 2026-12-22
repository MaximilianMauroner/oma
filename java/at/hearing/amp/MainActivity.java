package at.hearing.amp;

import android.Manifest;
import android.app.Activity;
import android.content.*;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.media.AudioManager;
import android.net.Uri;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import android.widget.*;

/** One screen, large and high in contrast. Mostly black: on this display black pixels use no power. */
public class MainActivity extends Activity {
    private static final int CARD = 0xFF1B1D21, LINE = 0xFF34383F, SOFT = 0xFFB4BAC4, GREEN = 0xFF7BE08A, AMBER = 0xFFFFC55C, RED = 0xFFFF8A80;
    private static MainActivity shown;
    private TextView status, hint, battery, level, own, ownState, power;
    private View dot, ownRow;
    private Bar bar;
    private AudioManager audio;
    private float dp;
    private PowerManager.WakeLock covered;  // screen and touch off while something covers it, such as clothes

    static void refresh() { if (shown != null) shown.draw(); }

    private final BroadcastReceiver changes = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) {
            if (!Intent.ACTION_BATTERY_CHANGED.equals(i.getAction())) { draw(); return; }
            int p = 100 * i.getIntExtra(BatteryManager.EXTRA_LEVEL, 0) / Math.max(1, i.getIntExtra(BatteryManager.EXTRA_SCALE, 100));
            boolean plug = i.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0;
            battery.setText(getString(plug ? R.string.battery_charging : p <= 20 ? R.string.battery_low : R.string.battery, p));
            battery.setTextColor(!plug && p <= 20 ? RED : SOFT);
        }
    };

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        dp = getResources().getDisplayMetrics().density;
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        audio = getSystemService(AudioManager.class);
        covered = getSystemService(PowerManager.class).newWakeLock(PowerManager.PROXIMITY_SCREEN_OFF_WAKE_LOCK, "hearing:covered");
        covered.setReferenceCounted(false);
        LinearLayout v = column();
        v.setBackgroundColor(Color.BLACK);
        v.setPadding(px(20), px(48), px(20), px(64));

        battery = text(v, 20, SOFT, false);
        LinearLayout head = column();
        head.setGravity(Gravity.CENTER);
        v.addView(head, new LinearLayout.LayoutParams(-1, 0, 1));
        dot = new View(this);
        head.addView(dot, new LinearLayout.LayoutParams(px(28), px(28)));
        status = text(head, 40, Color.WHITE, true);
        status.setPadding(0, px(14), 0, px(8));
        hint = text(head, 22, SOFT, false);

        LinearLayout sound = column();
        sound.setBackground(card(CARD, false));
        sound.setPadding(px(16), px(18), px(16), px(16));
        v.addView(sound, new LinearLayout.LayoutParams(-1, -2));
        level = text(sound, 24, Color.WHITE, true);
        bar = new Bar(this);
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(-1, px(16));
        bp.setMargins(px(4), px(14), px(4), px(18));
        sound.addView(bar, bp);
        LinearLayout row = new LinearLayout(this);
        sound.addView(row, new LinearLayout.LayoutParams(-1, px(96)));
        for (int d : new int[]{AudioManager.ADJUST_LOWER, AudioManager.ADJUST_RAISE}) {
            boolean up = d == AudioManager.ADJUST_RAISE;
            TextView k = label(up ? "+" : "−", 52, Color.BLACK, true);
            k.setBackground(card(Color.WHITE, true));
            k.setContentDescription(getString(up ? R.string.louder : R.string.quieter));
            k.setOnClickListener(x -> { audio.adjustStreamVolume(AudioManager.STREAM_MUSIC, d, 0); draw(); });
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, -1, 1);
            if (up) p.setMarginStart(px(12));
            row.addView(k, p);
        }

        LinearLayout o = new LinearLayout(this);
        ownRow = o;
        o.setGravity(Gravity.CENTER_VERTICAL);
        o.setPadding(px(20), 0, px(20), 0);
        o.setBackground(card(CARD, true));
        own = label(getString(R.string.own_voice), 24, Color.WHITE, true);
        own.setGravity(Gravity.START);
        o.addView(own, new LinearLayout.LayoutParams(0, -2, 1));
        ownState = label("", 24, GREEN, true);
        o.addView(ownState);
        o.setOnClickListener(x -> {
            AmpService.prefs(this).edit().putBoolean("ownQuiet", !AmpService.muteOwn(this)).apply();
            Engine.muteOwn(AmpService.muteOwn(this));
            draw();
        });
        add(v, o, 76);

        power = label("", 26, Color.WHITE, true);
        power.setOnClickListener(x -> {
            if (!micAllowed()) { askForMic(); return; }
            AmpService.prefs(this).edit().putBoolean("on", !AmpService.on(this)).apply();
            if (AmpService.self != null) AmpService.self.update();
            draw();
        });
        add(v, power, 76);
        setContentView(v);
        if (b == null && !micAllowed()) requestPermissions(PERMISSIONS, 1);
    }
    private static final String[] PERMISSIONS = {Manifest.permission.RECORD_AUDIO, Manifest.permission.POST_NOTIFICATIONS};
    private boolean micAllowed() { return checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED; }
    // Android stops showing its question after two refusals; then only the settings page helps.
    private void askForMic() {
        if (shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO)) requestPermissions(PERMISSIONS, 1);
        else startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", getPackageName(), null)));
    }
    private int px(float d) { return Math.round(d * dp); }
    private LinearLayout column() { LinearLayout l = new LinearLayout(this); l.setOrientation(LinearLayout.VERTICAL); return l; }
    private void add(LinearLayout v, View k, int height) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, px(height));
        p.topMargin = px(12);
        v.addView(k, p);
    }
    private TextView label(String s, int size, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s); t.setTextSize(size); t.setTextColor(color); t.setGravity(Gravity.CENTER);
        if (bold) t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return t;
    }
    private TextView text(LinearLayout v, int size, int color, boolean bold) {
        TextView t = label("", size, color, bold);
        v.addView(t, new LinearLayout.LayoutParams(-1, -2));
        return t;
    }
    private Drawable card(int color, boolean press) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color); g.setCornerRadius(px(22));
        if (color == CARD) g.setStroke(px(1), LINE);
        return press ? new RippleDrawable(ColorStateList.valueOf(0x55808080), g, null) : g;
    }
    /** How loud, as a bar. */
    private static class Bar extends View {
        float part;
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        Bar(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), t = getHeight(), r = t / 2;
            p.setColor(LINE); c.drawRoundRect(0, 0, w, t, r, r, p);
            p.setColor(GREEN); if (part > 0) c.drawRoundRect(0, 0, Math.max(t, w * part), t, r, r, p);
        }
    }
    // The side buttons change the same volume: show it.
    @Override public boolean onKeyUp(int code, KeyEvent e) {
        boolean r = super.onKeyUp(code, e);
        if (code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN) level.postDelayed(this::draw, 200);
        return r;
    }
    private void draw() {
        boolean mic = micAllowed(), on = mic && AmpService.on(this), quiet = AmpService.muteOwn(this);
        int state = mic ? AmpService.state : R.string.no_mic;
        status.setText(state);
        hint.setText(state == R.string.no_mic ? getString(R.string.no_mic_hint) : state == R.string.listening ? getString(R.string.listening_hint)
            : state == R.string.plug_in ? getString(R.string.plug_in_hint) : state == R.string.failed ? getString(R.string.failed_hint, AmpService.error)
            : getString(R.string.off_hint));
        GradientDrawable d = new GradientDrawable();
        d.setShape(GradientDrawable.OVAL);
        d.setColor(!mic ? RED : !on ? 0xFF6B717B : state == R.string.listening ? GREEN : AMBER);
        dot.setBackground(d);
        power.setText(!mic ? R.string.allow_mic : on ? R.string.turn_off : R.string.turn_on);
        power.setTextColor(on ? Color.WHITE : Color.BLACK);
        power.setBackground(card(on ? CARD : GREEN, true));
        ownState.setText(quiet ? R.string.own_quiet : R.string.own_normal);
        ownState.setTextColor(quiet ? GREEN : SOFT);
        ownRow.setContentDescription(getString(R.string.own_voice) + ": " + ownState.getText());
        int now = audio.getStreamVolume(AudioManager.STREAM_MUSIC), max = audio.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
        level.setText(getString(R.string.volume, now));
        level.setContentDescription(getString(R.string.volume_of, now, max));
        bar.part = now / (float) max;
        bar.invalidate();
    }
    // Android only lets a service use the mic if it was started while the app is on screen.
    @Override protected void onResume() {
        super.onResume();
        shown = this;
        covered.acquire();
        registerReceiver(changes, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (micAllowed()) startForegroundService(new Intent(this, AmpService.class));
        draw();
    }
    @Override protected void onPause() { shown = null; covered.release(); unregisterReceiver(changes); super.onPause(); }
}
