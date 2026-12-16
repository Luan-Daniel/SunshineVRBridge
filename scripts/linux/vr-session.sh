#!/usr/bin/env bash
# Starts or stops a VR session: sunshineVRbridge first, then SteamVR.
#
# Called by the "VR (SteamVR)" app that setup.sh adds to Sunshine / Apollo / Vibeshine:
#   vr-session.sh start   (app "detached" command) start the bridge, wait for the phone, start SteamVR
#   vr-session.sh stop    (app "undo" command) stop the bridge and close SteamVR
#   vr-session.sh status
# Options (after the action): --wait SECONDS (default 20), --no-steamvr, --keep-steamvr
# Log: ${XDG_STATE_HOME:-~/.local/state}/sunshinevrbridge/session.log
set -u

action="${1:-}"
shift || true
wait_s=20
no_steamvr=0
keep_steamvr=0
while [ $# -gt 0 ]; do
    case "$1" in
        --wait) wait_s="$2"; shift ;;
        --no-steamvr) no_steamvr=1 ;;
        --keep-steamvr) keep_steamvr=1 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
bridge="$root/bin/sunshinevrbridge"
config="${XDG_CONFIG_HOME:-$HOME/.config}/sunshinevrbridge/sunshinevrbridge.ini"
[ -f "$config" ] || config="$root/etc/sunshinevrbridge.ini"
state="${XDG_STATE_HOME:-$HOME/.local/state}/sunshinevrbridge"
mkdir -p "$state"
logfile="$state/session.log"

log() {
    local line
    line="$(date '+%Y-%m-%d %H:%M:%S') $*"
    echo "$line"
    echo "$line" >>"$logfile"
}

bridge_status() { "$bridge" --status --config "$config" 2>/dev/null | head -n 1; }
steamvr_running() { pgrep -x vrserver >/dev/null || pgrep -x vrmonitor >/dev/null; }

start_session() {
    log "start: client ${SUNSHINE_CLIENT_WIDTH:-?}x${SUNSHINE_CLIENT_HEIGHT:-?} @ ${SUNSHINE_CLIENT_FPS:-?} fps, app '${SUNSHINE_APP_NAME:-}'"
    if [ ! -x "$bridge" ]; then
        log "error: $bridge not found; run setup.sh again"
        exit 1
    fi
    if [ -n "$(bridge_status)" ]; then
        log "bridge already running"
    else
        log "starting bridge with $config"
        setsid nohup "$bridge" --config "$config" >>"$state/bridge.out" 2>&1 </dev/null &
        local tries=0
        until [ -n "$(bridge_status)" ]; do
            tries=$((tries + 1))
            if [ "$tries" -gt 20 ]; then
                log "error: the bridge did not start; see $state/bridge.out"
                exit 1
            fi
            sleep 0.25
        done
    fi

    [ "$no_steamvr" -eq 1 ] && return 0

    # SteamVR reads the display size once, when the headset starts: let the phone connect first.
    local status deadline
    deadline=$(($(date +%s) + wait_s))
    status="$(bridge_status)"
    while [[ "$status" == *"source=none"* ]] && [ "$(date +%s)" -lt "$deadline" ]; do
        sleep 0.25
        status="$(bridge_status)"
    done
    if [[ "$status" == *"source=none"* ]]; then
        log "warning: no pose from the phone after ${wait_s}s (VR mode on in moonlightVRmod? firewall?); starting SteamVR anyway"
    else
        log "phone connected: $status"
    fi

    if steamvr_running; then
        log "SteamVR already running"
    else
        log "starting SteamVR"
        if command -v steam >/dev/null; then
            setsid nohup steam steam://rungameid/250820 >/dev/null 2>&1 </dev/null &
        elif command -v flatpak >/dev/null && flatpak info com.valvesoftware.Steam >/dev/null 2>&1; then
            setsid nohup flatpak run com.valvesoftware.Steam steam://rungameid/250820 >/dev/null 2>&1 </dev/null &
        else
            setsid nohup xdg-open steam://rungameid/250820 >/dev/null 2>&1 </dev/null &
        fi
    fi
}

stop_session() {
    log "stop"
    [ -x "$bridge" ] && "$bridge" --stop --config "$config" >/dev/null 2>&1
    if [ "$keep_steamvr" -eq 1 ] || ! steamvr_running; then
        return 0
    fi
    pkill -TERM -x vrmonitor

    for _ in $(seq 1 32); do
        steamvr_running || break
        sleep 0.25
    done
    if steamvr_running; then
        log "SteamVR did not close in time; ending its processes"
        pkill -TERM -x vrserver
        pkill -TERM -x vrcompositor
        pkill -TERM -x vrdashboard
        pkill -TERM -x vrwebhelper
    else
        log "SteamVR closed"
    fi
}

case "$action" in
    start) start_session ;;
    stop) stop_session ;;
    status)
        s="$(bridge_status)"
        echo "bridge: ${s:-not running}"
        if steamvr_running; then echo "SteamVR: running"; else echo "SteamVR: not running"; fi
        ;;
    *)
        echo "usage: $0 start|stop|status [--wait SECONDS] [--no-steamvr] [--keep-steamvr]" >&2
        exit 2
        ;;
esac
