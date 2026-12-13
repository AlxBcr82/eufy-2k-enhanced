#!/bin/sh
# Persistent timing policy; invoked only by the versioned boot hook.
# Saved rtsp keeps RTSP and SD timing; saved video adds Home video, and is only
# written after a video trial has passed.
# A failed boot latches timing off until an explicit configuration change.
set -eu
state=/data/eufy-streaming
runtime=/tmp/eufy-streaming
boot=/proc/sys/kernel/random/boot_id
bounded_file() {
 test -f "$1" && test ! -L "$1" && test "$(wc -c < "$1")" -le "$2"
}
case "${1:-}" in
select)
 test ! -L "$state/capture-mode"
 test -e "$state/capture-mode" || exit 0
 bounded_file "$state/capture-mode" 8
 # Read once: a setting saved for the next boot while this one starts must not change what was validated.
 mode=$(cat "$state/capture-mode")
 case "$mode" in off) exit 0;; rtsp|video) ;; *) exit 1;; esac
 if test -e "$state/capture-boot-pending" || test -L "$state/capture-boot-pending"; then
  echo previous-unconfirmed-timing > "$runtime/capture-status"
  exit 0
 fi
 # Never enable timing on a streaming/recording fallback or an unrelated trial.
 test -f "$state/enabled" && test ! -e "$state/disabled" || exit 0
 for marker in boot-pending trial recording-boot-pending; do
  if test -e "$state/$marker" || test -L "$state/$marker"; then
   echo profile-unavailable > "$runtime/capture-status"
   exit 0
  fi
 done
 bounded_file "$boot" 37
 umask 077
 temporary=$(mktemp "$state/.capture-boot.XXXXXX")
 trap 'rm -f "$temporary"' EXIT
 cat "$boot" > "$temporary"
 mv "$temporary" "$state/capture-boot-pending"
 sync
 # The receipt holds what this boot selected; a setting saved later is for the next boot.
 echo "$mode" > "$runtime/capture-persistent"
 echo "$mode"
 ;;
confirm)
 test -f "$runtime/capture-persistent" || exit 0
 test ! -L "$runtime/capture-persistent"
 pending=0
 if test -e "$state/capture-boot-pending" || test -L "$state/capture-boot-pending"; then
  bounded_file "$state/capture-boot-pending" 37
  test "$(cat "$state/capture-boot-pending")" = "$(cat "$boot")"
  pending=1
 else
  # RTSP restart checks may repeat within this already-confirmed boot.
  test "$(cat "$runtime/capture-status")" = persistent-confirmed
 fi
 bounded_file "$runtime/capture-persistent" 8
 test "$(cat "$runtime/capture-mode")" = "$(cat "$runtime/capture-persistent")"
 # The caller has already checked actual hooks, encoder and advancing audio.
 # Require the hook receipt as well; a request or load message is insufficient.
 bounded_file "$runtime/capture.json" 4096
 grep -q '"hooks_verified":true' "$runtime/capture.json"
 grep -q '"latched_off":false' "$runtime/capture.json"
 grep -q '"epoch_state":2' "$runtime/capture.json"
 if test "$pending" = 1; then rm "$state/capture-boot-pending"; sync; fi
 echo persistent-confirmed > "$runtime/capture-status"
 ;;
*) exit 2;;
esac
