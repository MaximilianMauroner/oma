#!/bin/sh
# Sets up the phone over USB. Run ./setup.sh without anything to see the steps.
cd "$(dirname "$0")" || exit 1
APP=at.hearing.amp
MIXER=/vendor/etc/mixer_paths_tavil.xml

# Switched off by "dedicate", if the phone has them. Nothing is deleted.
APPS="com.google.android.gms com.google.android.gsf com.android.vending com.google.android.googlequicksearchbox
com.google.android.apps.wellbeing com.google.android.apps.restore com.google.android.contactkeys com.google.android.feedback
com.google.android.gm.exchange com.google.android.markup com.google.android.partnersetup com.google.android.projection.gearhead
com.google.android.safetycore com.google.android.syncadapters.calendar com.google.android.syncadapters.contacts com.google.ar.core
com.android.hotwordenrollment.okgoogle com.android.hotwordenrollment.xgoogle com.android.printspooler com.android.bips com.android.egg
org.lineageos.audiofx org.lineageos.updater org.lineageos.twelve org.lineageos.recorder org.lineageos.etar org.lineageos.aperture
org.lineageos.glimpse org.lineageos.jelly com.stevesoltys.seedvault org.calyxos.backup.contacts"
SETTINGS="secure/location_mode secure/wake_gesture_enabled secure/doze_enabled secure/doze_pulse_on_pick_up
secure/double_tap_to_wake system/haptic_feedback_enabled system/screen_off_timeout"

usage() { cat <<'T'
Connect the phone by USB, turn on USB debugging, then:

  ./setup.sh check      what is set up and what is missing (changes nothing)
  ./setup.sh install    1. build and install the app; enough to try it
  ./setup.sh oneplus6   2. OnePlus 6 with LineageOS only: less delay, quieter own voice (needs root)
  ./setup.sh dedicate   3. turn the phone into a hearing amp and nothing else; saves battery
  ./setup.sh undo       put back everything that steps 2 and 3 changed
  ./setup.sh record     for tuning: 12 seconds of sound (or: record 60) to local/recording.f32
  ./setup.sh net on     experiment: a small voice network instead of the noise reduction (or: net off)

T
}
say() { printf '%s\n' "$@"; }
stop() { say "$*" >&2; exit 1; }
ask() { printf '%s [y/N] ' "$1"; read -r a; [ "$a" = y ] || [ "$a" = Y ] || stop "Nothing changed."; }
sh_() { "$ADB" -s "$ID" shell "$@" </dev/null | tr -d '\r'; }

connect() {
  ADB=${ADB:-$(command -v adb)}
  for d in "$ANDROID_HOME" "$HOME/Library/Android/sdk" "$HOME/Android/Sdk"; do
    [ -n "$ADB" ] || { [ -x "$d/platform-tools/adb" ] && ADB=$d/platform-tools/adb; }
  done
  [ -n "$ADB" ] || stop "adb not found. Install Android Studio or the Android platform tools."
  list=$("$ADB" devices | sed 1d | grep .)
  case $list in
    '') stop "No phone found. Check the cable (some only charge) and turn on USB debugging:
Settings > About phone > tap Build number 7 times, then System > Developer options > USB debugging.";;
    *unauthorized*) stop "Unlock the phone and tap Allow when it asks about USB debugging, then try again.";;
  esac
  [ "$(say "$list" | wc -l)" -eq 1 ] || [ -n "$SERIAL" ] || stop "More than one phone. Pick one: SERIAL=... ./setup.sh $1
$list"
  ID=${SERIAL:-$(say "$list" | cut -f1)}
  KEEP=local/$ID; mkdir -p "$KEEP"   # what the phone was like before
}
root() {
  "$ADB" -s "$ID" root >/dev/null 2>&1; sleep 2; "$ADB" -s "$ID" wait-for-device
  [ "$(sh_ id -u)" = 0 ] || stop "No root. In Developer options turn on 'Rooted debugging' (LineageOS), then try again."
}
restart() { say "Restarting the phone ..."; "$ADB" -s "$ID" reboot; "$ADB" -s "$ID" wait-for-device
  i=0; until [ "$(sh_ getprop sys.boot_completed)" = 1 ]; do i=$((i+1)); [ $i -lt 90 ] || stop "The phone has not come back yet. Check its screen."; sleep 2; done; }
home() { sh_ cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.HOME | tail -1; }
on() { [ "$(sh_ settings get global "$1")" = 1 ] && say 1 || say 0; }
nfc() { sh_ dumpsys nfc | grep -q 'mState=on' && say 1 || say 0; }

# Adds one line: with a headset plugged in, the mic in the cable replaces the phone's second mic.
patch_mixer() { awk '
  /<path name="voice-rec-dmic-ef">/ { inside = 1 }
  { print }
  inside && /<path name="dmic-endfire" \/>/ { print "        <ctl name=\"AMIC MUX8\" value=\"ADC2\" />"; inside = 0; n++ }
  END { exit n != 1 }' "$1"; }
mixer_done() { awk '/<path name="voice-rec-dmic-ef">/ { i = 1 } i && /"AMIC MUX8" value="ADC2"/ { f = 1 } i && /<\/path>/ { i = 0 } END { exit !f }' "$1"; }
write_mixer() {  # only root can; check the copy before and after
  want=$(shasum -a 256 "$1" | cut -d' ' -f1)
  "$ADB" -s "$ID" push "$1" /data/local/tmp/mixer.xml >/dev/null || stop "Could not copy to the phone. Nothing changed."
  [ "$(sh_ sha256sum /data/local/tmp/mixer.xml | cut -d' ' -f1)" = "$want" ] || stop "The copy was damaged. Nothing changed."
  sh_ "mount -o rw,remount /vendor && cat /data/local/tmp/mixer.xml > $MIXER; sync; mount -o ro,remount /vendor; rm /data/local/tmp/mixer.xml"
  [ "$(sh_ sha256sum $MIXER | cut -d' ' -f1)" = "$want" ] || stop "The sound settings were not written correctly. DO NOT restart the phone. Run this step again; the original is in $KEEP/mixer.xml"
}

check() {
  line() { printf '  %-22s %s\n' "$1" "$2"; }
  say "$(sh_ getprop ro.product.model), Android $(sh_ getprop ro.build.version.release)"
  if sh_ pm list packages $APP | grep -q "$APP$"; then
    line "App" "installed"
    sh_ dumpsys package $APP | grep -q 'RECORD_AUDIO: granted=true' && line "Microphone" "allowed" || line "Microphone" "NOT allowed: open the app and allow it"
  else line "App" "missing: ./setup.sh install"; fi
  case $(sh_ dumpsys audio | grep -m1 -o 'Devices: headset\|Devices: headphone\|Devices: usb_headset') in
    *' headset') line "Headphones" "plugged in, with a mic in the cable";;
    *headphone) line "Headphones" "plugged in, no mic in the cable: own voice can't be turned down";;
    *usb*) line "Headphones" "USB headphones plugged in";;
    *) line "Headphones" "not in use right now";;
  esac
  sh_ getprop aaudio.mmap_policy | grep -q 2 && line "Fast sound path" "on" || line "Fast sound path" "off (more delay)"
  "$ADB" -s "$ID" exec-out cat $MIXER > "$KEEP/now.xml" 2>/dev/null
  mixer_done "$KEEP/now.xml" && line "Own voice quieter" "ready" || line "Own voice quieter" "not possible yet (OnePlus 6 only: ./setup.sh oneplus6)"
  rm -f "$KEEP/now.xml"
  case $(home) in $APP/*) line "Home screen" "hearing amp, opens by itself";; *) line "Home screen" "normal";; esac
  [ "$(on airplane_mode_on)$(on wifi_on)" = 10 ] && line "Wireless" "off" || line "Wireless" "on (uses more battery)"
  line "Battery" "$(sh_ dumpsys battery | sed -n 's/^ *level: //p') %"
}

install() {
  ./build.sh || exit 1
  "$ADB" -s "$ID" install --no-incremental -r out/hearing.apk || stop "Not installed. If it says INSTALL_FAILED_UPDATE_INCOMPATIBLE, the app on the phone
was signed with another key: remove it from the phone first, then try again."
  # Android can drop the choice of home screen; without it, a restart would end in a question
  [ -f "$KEEP/before" ] && sh_ cmd package set-home-activity --user 0 $APP/.MainActivity >/dev/null
  sh_ pm grant $APP android.permission.RECORD_AUDIO; sh_ pm grant $APP android.permission.POST_NOTIFICATIONS
  sh_ input keyevent KEYCODE_WAKEUP; sh_ am start -n $APP/.MainActivity >/dev/null
  say "" "Installed and open on the phone." \
    "Plug in wired headphones but do NOT put them on yet. Turn the volume down, put them on, then turn it up slowly."
}

oneplus6() {
  [ "$(sh_ getprop ro.product.device)" = OnePlus6 ] || stop "This step is only for the OnePlus 6: it edits that phone's own sound settings."
  root
  "$ADB" -s "$ID" exec-out cat $MIXER > "$KEEP/now.xml"
  if mixer_done "$KEEP/now.xml"; then say "The cable mic is already set up."; new=
  else patch_mixer "$KEEP/now.xml" > "$KEEP/new.xml" || stop "This LineageOS version has different sound settings. Nothing changed."; new=1; fi
  say "This changes two system settings: the fast sound path, and which mics are used with a headset." \
      "The original is saved in $KEEP. A mistake could leave the phone without sound until './setup.sh undo'." \
      "A LineageOS update may remove the mic change; then run this step again."
  ask "Go on and restart the phone?"
  if [ "$new" ]; then cp "$KEEP/now.xml" "$KEEP/mixer.xml"; write_mixer "$KEEP/new.xml"; fi
  rm -f "$KEEP/now.xml" "$KEEP/new.xml"
  sh_ 'grep -qs "^aaudio.mmap_policy=2" /data/local.prop || printf "aaudio.mmap_policy=2\naaudio.mmap_exclusive_policy=2\n" >> /data/local.prop; chown root:root /data/local.prop; chmod 600 /data/local.prop'
  touch "$KEEP/fast-path"
  restart; check
  say "" "Done. You can turn off 'Rooted debugging' in Developer options now."
}

dedicate() {
  sh_ pm list packages $APP | grep -q "$APP$" || stop "Install the app first: ./setup.sh install"
  say "The phone will only be a hearing amp afterwards:" \
      "  - the app is the home screen and opens after a restart" \
      "  - NO calls, messages or internet; airplane mode is on" \
      "  - Google services, Play Store and other extras are switched off, not deleted" \
      "  - the screen lock is removed if it is only a swipe; a PIN has to be removed in Settings" \
      "'./setup.sh undo' puts everything back."
  ask "Go on?"
  if [ ! -f "$KEEP/before" ]; then
    { for s in $SETTINGS; do say "$s=$(sh_ settings get "${s%/*}" "${s#*/}")"; done
      say "home=$(home)"; say "lock_off=$(sh_ locksettings get-disabled)"; say "nfc=$(nfc)"
      for s in bluetooth_on wifi_on airplane_mode_on; do say "$s=$(on $s)"; done; } > "$KEEP/before.tmp" && mv "$KEEP/before.tmp" "$KEEP/before"
  fi
  for s in $SETTINGS; do grep -q "^$s=" "$KEEP/before" || say "$s=$(sh_ settings get "${s%/*}" "${s#*/}")" >> "$KEEP/before"; done  # added in a later version
  have=$(sh_ pm list packages -e | sed 's/package://')
  for p in $APPS; do
    say "$have" | grep -qx "$p" || continue
    sh_ pm disable-user --user 0 "$p" 2>&1 | grep -q 'new state: disabled' && say "$p" >> "$KEEP/apps-off" || say "  could not switch off $p"
  done
  sh_ 'settings put secure location_mode 0; settings put secure wake_gesture_enabled 0
    settings put secure doze_enabled 0; settings put secure doze_pulse_on_pick_up 0
    settings put system haptic_feedback_enabled 0; settings put system screen_off_timeout 15000
    settings put secure double_tap_to_wake 0
    locksettings set-disabled true; dumpsys deviceidle whitelist +at.hearing.amp
    cmd package set-home-activity --user 0 at.hearing.amp/.MainActivity
    svc nfc disable; svc bluetooth disable' >/dev/null 2>&1
  sh_ am start -n $APP/.MainActivity >/dev/null
  case $ID in *:*) say "You are connected over Wi-Fi, so turn on airplane mode and turn off Wi-Fi yourself.";;
    *) sh_ 'cmd connectivity airplane-mode enable; svc wifi disable' >/dev/null;; esac
  sleep 3; check
}

undo() {
  [ -f "$KEEP/before" ] || [ -f "$KEEP/mixer.xml" ] || [ -f "$KEEP/fast-path" ] || stop "Nothing to undo: no saved state for this phone in $KEEP."
  ask "Put the phone back to how it was before?"
  if [ -f "$KEEP/mixer.xml" ] || [ -f "$KEEP/fast-path" ]; then root; fi
  if [ -f "$KEEP/before" ]; then
    was() { sed -n "s|^$1=||p" "$KEEP/before"; }
    [ -f "$KEEP/apps-off" ] && for p in $(sort -u "$KEEP/apps-off"); do sh_ pm enable "$p" >/dev/null || say "  could not switch on $p"; done
    for s in $SETTINGS; do grep -q "^$s=" "$KEEP/before" || continue; v=$(was "$s")
      if [ "$v" = null ]; then sh_ settings delete "${s%/*}" "${s#*/}" >/dev/null; else sh_ settings put "${s%/*}" "${s#*/}" "$v"; fi; done
    sh_ cmd package set-home-activity --user 0 "$(was home)" >/dev/null
    sh_ locksettings set-disabled "$(was lock_off)" >/dev/null
    sh_ dumpsys deviceidle whitelist -$APP >/dev/null
    [ "$(was airplane_mode_on)" = 1 ] || sh_ cmd connectivity airplane-mode disable
    for x in nfc:nfc bluetooth:bluetooth_on wifi:wifi_on; do [ "$(was "${x#*:}")" = 1 ] && sh_ svc "${x%:*}" enable >/dev/null; done
    rm -f "$KEEP/before" "$KEEP/apps-off"
  fi
  if [ -f "$KEEP/fast-path" ]; then
    sh_ 'sed -i "/^aaudio\.mmap_/d" /data/local.prop; [ -s /data/local.prop ] || rm -f /data/local.prop'; rm -f "$KEEP/fast-path"; again=1; fi
  if [ -f "$KEEP/mixer.xml" ]; then
    "$ADB" -s "$ID" exec-out cat $MIXER > "$KEEP/now.xml"
    # After a LineageOS update the file is new and has nothing to undo.
    if mixer_done "$KEEP/now.xml"; then write_mixer "$KEEP/mixer.xml"; fi
    rm -f "$KEEP/now.xml" "$KEEP/mixer.xml"; again=1; fi
  [ -z "$again" ] || restart
  sleep 3; check
  say "" "Undone. The app is still installed; remove it like any other app."
}

net() {
  case $1 in on) v=true;; off) v=false;; *) stop "Say ./setup.sh net on, or ./setup.sh net off.";; esac
  sh_ dumpsys activity services $APP | grep -q AmpService || stop "Open the app first."
  sh_ am broadcast -a $APP.TEST -p $APP --ez net $v >/dev/null
  say "The voice network is $1 and stays that way. If it whistles more or the sound stutters, turn it off again."
}

record() {
  n=${1:-12}; case $n in *[!0-9]*) stop "Seconds must be a number from 1 to 300.";; esac
  [ "$n" -ge 1 ] && [ "$n" -le 300 ] || stop "Seconds must be a number from 1 to 300."
  say "Recording $n seconds: the phone's mic, the second mic and the sound for the left ear."
  sh_ am broadcast -a $APP.TEST -p $APP --ei sec "$n" >/dev/null; sleep $((n + 2))
  "$ADB" -s "$ID" exec-out run-as $APP cat cache/test.f32 > local/recording.f32
  sh_ run-as $APP rm -f cache/test.f32
  [ -s local/recording.f32 ] || stop "Nothing recorded. The app has to be listening: plug in the headphones."
  say "Saved local/recording.f32 (3 channels, 48000 Hz, 32-bit float). It contains voices, so keep it private."
}

case $1 in
  check|install|oneplus6|dedicate|undo|record) connect "$1"; "$1" "$2";;
  *) usage;;
esac
