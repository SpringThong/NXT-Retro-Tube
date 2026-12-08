#!/bin/sh
# NXT Retro Tube 2.8.6 — by Nguyễn Xuân Thông — NX Redux (TrimUI Smart Pro S, tg5050)
DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
cd "$DIR" || exit 1
DATA="${SHARED_USERDATA_PATH:-$DIR/data}/nxt-retro-tube"
mkdir -p "$DATA/cache" || exit 1
LOG="$DATA/cache/nxt-retro-tube-run.txt"
: > "$LOG"
# this build is for the Smart Pro S (Allwinner A523); the Brick / Brick Pro one is NXT_Retro_Tube_v*_NXRedux.zip
if [ "${PLATFORM:-}" = tg5040 ] || { [ -r /proc/device-tree/compatible ] && ! tr '\0' ' ' < /proc/device-tree/compatible | grep -q sun55i; }; then
    printf '%s\n' 'NXT Retro Tube: bản này dành cho TrimUI Smart Pro S. Máy Brick / Brick Pro dùng gói NXT_Retro_Tube_..._NXRedux.zip.' > "$DIR/NXT_Tube_Log.txt"
    exit 1
fi
export PLATFORM="${PLATFORM:-tg5050}" DEVICE="${DEVICE:-smartpros}"
export NXT_TUBE_SOCKET="${NXT_TUBE_SOCKET:-/tmp/nxt-retro-tube-nxredux-$(id -u).sock}"
BIN="$DIR/bin/tg5040/nxt-retro-tube.elf"     # bin/tg5040 is only the folder name used by every build
chmod +x "$DIR/bin/deno" "$DIR/bin/yt-dlp-runtime/yt-dlp" "$BIN" 2>/dev/null || :
# Free the audio device from the ROM music service, like NXT Retro Music.
CTL="${SYSTEM_PATH:-}/bin/musicplayerctl.elf"
if [ -x "$CTL" ]; then
    if command -v timeout >/dev/null 2>&1; then timeout 2 "$CTL" shutdown >/dev/null 2>&1 || :
    else "$CTL" shutdown >/dev/null 2>&1 || :; fi
fi
export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-alsa}"
# The Smart Pro S GPU driver (libmali) needs the system libstdc++; ours only fills in when there is none.
LIBX="$DIR/bin/tg5040/fallback"
FB=":$LIBX"; for D in /usr/lib /lib /usr/trimui/lib; do [ -e "$D/libstdc++.so.6" ] && FB=""; done
BASE="${LD_LIBRARY_PATH:-}"
# Display stages (see sps_open_display in src/main.c): 0 = the libraries NX Redux gives us,
# 1 = system SDL (/usr/lib) first, 2 = firmware SDL (/usr/trimui/lib) first, then CPU drawing.
# The app exits with code 3 when a stage cannot open the screen; the stage that works is remembered.
LD_STAGE0="$DIR/bin/tg5040:$BASE:/usr/trimui/lib:/usr/lib:/lib$FB"
LD_STAGE1="$DIR/bin/tg5040:/usr/lib:/lib:/usr/trimui/lib:$BASE$FB"
LD_STAGE2="$DIR/bin/tg5040:/usr/trimui/lib:$BASE:/usr/lib:/lib$FB"
STAGE_FILE="$DATA/display-stage"
STAGE=$(cat "$STAGE_FILE" 2>/dev/null); case "$STAGE" in 0|1|2) ;; *) STAGE=0 ;; esac
# NX Redux closes its menu before starting a tool: nothing to park, the app only waits briefly for the screen
export NXT_TUBE_DRM_PARKED=1
# CPU speed is managed by the app (on-demand; full speed only for 60 fps / 1080p video)
# OTA: after an update the previous files wait in .ota/backup; if the new version
# fails to start twice in a row, put them back (the app clears .ota/pending once it runs)
ota_restore() {
    [ -d "$1" ] || return 0
    if [ -d "$1/yt-dlp-runtime" ]; then rm -rf "$2/yt-dlp-runtime"; mv "$1/yt-dlp-runtime" "$2/yt-dlp-runtime"; fi
    (cd "$1" && find . -type f) | while IFS= read -r F; do
        mkdir -p "$2/$(dirname "$F")" && mv -f "$1/$F" "$2/$F"
    done
}
if [ -f "$DIR/.ota/pending" ]; then
    T=$(cat "$DIR/.ota/tries" 2>/dev/null); T=$(( ${T:-0} + 1 )); echo "$T" > "$DIR/.ota/tries"
    if [ "$T" -ge 3 ]; then
        ota_restore "$DIR/.ota/backup/app" "$DIR"; ota_restore "$DIR/.ota/backup/bin" "$DIR/bin"
        rm -rf "$DIR/.ota/backup" "$DIR/.ota/pending" "$DIR/.ota/tries"
    fi
fi
start_app() {
    case "$STAGE" in 1) export LD_LIBRARY_PATH="$LD_STAGE1" ;; 2) export LD_LIBRARY_PATH="$LD_STAGE2" ;; *) export LD_LIBRARY_PATH="$LD_STAGE0" ;; esac
    export NXT_TUBE_DISPLAY_STAGE="$STAGE"
    echo "launch.sh: NX Redux Smart Pro S, platform $PLATFORM, display stage $STAGE" >> "$LOG"
    "$BIN" >> "$LOG" 2>&1 &
    PID=$!
}
start_app
# wait until our instance (or a background one we woke up) is on screen
N=0
while [ "$N" -lt 300 ]; do
    if [ -f "$NXT_TUBE_SOCKET.state" ]; then
        read VIS SPID < "$NXT_TUBE_SOCKET.state"
        if [ "$VIS" = VISIBLE ] && kill -0 "$SPID" 2>/dev/null; then echo "$STAGE" > "$STAGE_FILE"; break; fi
    fi
    if ! kill -0 "$PID" 2>/dev/null && [ ! -f "$NXT_TUBE_SOCKET.state" ]; then
        wait "$PID"; RC=$?
        if [ "$RC" = 3 ] && [ "$STAGE" -lt 2 ]; then STAGE=$((STAGE + 1)); start_app; N=0; continue; fi
        echo "launch.sh: app ended with code $RC" >> "$LOG"
        exit 1
    fi
    N=$((N+1)); sleep 0.1
done
# stay in the foreground while the app is visible; "Nghe nền" returns to the menu
while [ -f "$NXT_TUBE_SOCKET.state" ]; do
    read VIS SPID < "$NXT_TUBE_SOCKET.state"
    [ "$VIS" = VISIBLE ] || break
    kill -0 "$SPID" 2>/dev/null || break
    sleep 0.2
done
for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
    [ -f "$NXT_TUBE_SOCKET.state" ] && break
    [ -w "$g" ] && echo ondemand > "$g" 2>/dev/null
done
exit 0
