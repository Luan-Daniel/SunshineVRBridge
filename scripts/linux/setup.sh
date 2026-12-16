#!/usr/bin/env bash
# Installs and configures sunshineVRbridge on Linux for the current user (no root needed):
# files, SteamVR driver, and a "VR (SteamVR)" app in Sunshine / Apollo / Vibeshine / Vibepollo
# (native or Flatpak). Run it from the extracted release package. Safe to run again.
#
#   setup.sh                 install or update
#   setup.sh --check         report what is installed and what is missing
#   setup.sh --uninstall     undo everything (--purge also deletes configuration and logs)
#   setup.sh --print-app-json  print the app entry, to add it by hand in a host's web UI
#
# Options:
#   --prefix DIR             install folder (default ~/.local/share/sunshinevrbridge)
#   --host-config-dir DIR    a host's config folder (with apps.json) that is not found by itself;
#                            can be given more than once
#   --app-name NAME          default "VR (SteamVR)"
#   --skip-driver --skip-host-app --no-service-restart
#   --firewall               also open UDP 6970 from the local network (ufw or firewalld, uses sudo)
#   --force-driver           make SteamVR use our driver even with another headset driver installed
#   --configure-vrto3d       turn on VRto3D's OpenTrack input (M1 path)
set -euo pipefail

mode=install
prefix="${XDG_DATA_HOME:-$HOME/.local/share}/sunshinevrbridge"
app_name="VR (SteamVR)"
host_dirs=()
skip_driver=0
skip_host_app=0
no_restart=0
firewall=0
force_driver=0
vrto3d=0
purge=0
port=6970

original_args=("$@")
while [ $# -gt 0 ]; do
    case "$1" in
        --check) mode=check ;;
        --uninstall) mode=uninstall ;;
        --purge) purge=1 ;;
        --print-app-json) mode=print ;;
        --prefix) prefix="$2"; shift ;;
        --host-config-dir) host_dirs+=("$2"); shift ;;
        --app-name) app_name="$2"; shift ;;
        --skip-driver) skip_driver=1 ;;
        --skip-host-app) skip_host_app=1 ;;
        --no-service-restart) no_restart=1 ;;
        --firewall) firewall=1 ;;
        --force-driver) force_driver=1 ;;
        --configure-vrto3d) vrto3d=1 ;;
        -h | --help) sed -n '2,22p' "$0"; exit 0 ;;
        *) echo "unknown option: $1 (see --help)" >&2; exit 2 ;;
    esac
    shift
done

package_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
config_dir="${XDG_CONFIG_HOME:-$HOME/.config}/sunshinevrbridge"
state_dir="${XDG_STATE_HOME:-$HOME/.local/state}/sunshinevrbridge"
driver_name=sunshinevr
problems=0

step() { printf '\n\033[36m== %s\033[0m\n' "$*"; }
ok() { printf '  \033[32m[ok]\033[0m   %s\n' "$*"; }
info() { printf '         %s\n' "$*"; }
warn() {
    problems=$((problems + 1))
    printf '  \033[33m[!!]\033[0m   %s\n' "$*"
}

if ! command -v python3 >/dev/null; then
    echo "python3 is needed to edit the JSON settings files; install it first." >&2
    exit 1
fi

# json_edit ACTION FILE [ARGS...]: every JSON read/write goes through here.
json_edit() {
    python3 -I - "$@" <<'PY'
import json, os, shutil, sys, time, uuid

action, path = sys.argv[1], sys.argv[2]
args = sys.argv[3:]

def load():
    with open(path, encoding="utf-8") as f:
        text = f.read()
    return json.loads(text) if text.strip() else {}

def save(obj):
    shutil.copy2(path, "%s.bak-%s" % (path, time.strftime("%Y%m%d-%H%M%S")))
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=4, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, path)

def app_entry(name, start, stop, with_uuid):
    e = {"name": name, "detached": [start],
         "prep-cmd": [{"do": "", "undo": stop, "elevated": False}]}
    if with_uuid:
        e["uuid"] = str(uuid.uuid4()).upper()
    return e

if action == "set-app":
    name, start, stop = args
    j = load()
    apps = j.setdefault("apps", [])
    with_uuid = any(isinstance(a, dict) and "uuid" in a for a in apps)
    new = app_entry(name, start, stop, with_uuid)
    for a in apps:
        if isinstance(a, dict) and a.get("name") == name:
            new.pop("uuid", None) if "uuid" in a else None
            a.update(new)
            break
    else:
        apps.append(new)
    save(j)
elif action == "remove-app":
    (name,) = args
    j = load()
    apps = j.get("apps", [])
    keep = [a for a in apps if not (isinstance(a, dict) and a.get("name") == name)]
    if len(keep) == len(apps):
        sys.exit(3)
    j["apps"] = keep
    save(j)
elif action == "has-app":
    (name,) = args
    sys.exit(0 if any(isinstance(a, dict) and a.get("name") == name
                      for a in load().get("apps", [])) else 1)
elif action == "print-app":
    name, start, stop = args
    print(json.dumps(app_entry(name, start, stop, False), indent=4))
elif action == "get":
    # get KEY.PATH -> prints value (lists one per line), exit 1 if missing
    v = load()
    for k in args[0].split("."):
        if not isinstance(v, dict) or k not in v:
            sys.exit(1)
        v = v[k]
    for x in (v if isinstance(v, list) else [v]):
        print(x)
elif action == "set":
    # set KEY.PATH JSON_VALUE   (JSON_VALUE "null" removes the key)
    keys, value = args[0].split("."), json.loads(args[1])
    j = load()
    d = j
    for k in keys[:-1]:
        d = d.setdefault(k, {})
    if value is None:
        if keys[-1] not in d:
            sys.exit(0)
        del d[keys[-1]]
    else:
        d[keys[-1]] = value
    save(j)
else:
    sys.exit("unknown action " + action)
PY
}

# ---- Steam / SteamVR discovery ---------------------------------------------------------

openvrpaths="${XDG_CONFIG_HOME:-$HOME/.config}/openvr/openvrpaths.vrpath"

steam_roots() {
    local d
    for d in "$HOME/.steam/steam" "$HOME/.local/share/Steam" "$HOME/.steam/debian-installation" \
        "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
        [ -d "$d" ] && readlink -f "$d"
    done | sort -u
}

steamvr_dir() {
    local r steam lib
    if [ -f "$openvrpaths" ]; then
        while IFS= read -r r; do
            [ -x "$r/bin/vrpathreg.sh" ] && { echo "$r"; return 0; }
        done < <(json_edit get "$openvrpaths" runtime 2>/dev/null || true)
    fi
    while IFS= read -r steam; do
        {
            echo "$steam"
            [ -f "$steam/steamapps/libraryfolders.vdf" ] &&
                sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"/\1/p' "$steam/steamapps/libraryfolders.vdf"
        } | while IFS= read -r lib; do
            [ -x "$lib/steamapps/common/SteamVR/bin/vrpathreg.sh" ] && echo "$lib/steamapps/common/SteamVR"
        done
    done < <(steam_roots) | head -n 1
}

registered_drivers() {
    if [ -f "$openvrpaths" ]; then
        json_edit get "$openvrpaths" external_drivers 2>/dev/null || true
    fi
}

steam_config_file() {
    local steam
    while IFS= read -r steam; do
        [ -f "$steam/config/$1" ] && { echo "$steam/config/$1"; return 0; }
    done < <(steam_roots)
    return 0
}

# ---- Sunshine-family hosts -------------------------------------------------------------

host_configs() {
    local d f
    {
        for d in sunshine apollo vibeshine vibepollo; do
            echo "${XDG_CONFIG_HOME:-$HOME/.config}/$d"
        done
        echo "$HOME/.var/app/dev.lizardbyte.app.Sunshine/config/sunshine"
        # Other forks keep the same layout: <config>/<name>/{apps.json,*.conf}.
        for f in "${XDG_CONFIG_HOME:-$HOME/.config}"/*/apps.json "$HOME"/.var/app/*/config/*/apps.json; do
            d="$(dirname "$f")"
            compgen -G "$d/*.conf" >/dev/null && echo "$d"
        done
        for d in "${host_dirs[@]+"${host_dirs[@]}"}"; do echo "$d"; done
    } | while IFS= read -r d; do
        [ -f "$d/apps.json" ] && readlink -f "$d/apps.json"
    done | sort -u
}

host_name() {
    case "$1" in
        */.var/app/*) echo "$(basename "$(dirname "$1")") (Flatpak)" ;;
        *) basename "$(dirname "$1")" ;;
    esac
}

# Commands as the host must run them. A Flatpak host runs them inside its sandbox, so they
# go through flatpak-spawn --host to reach this install.
session_cmd() {
    local apps_json="$1" action="$2"
    local cmd="\"$prefix/scripts/vr-session.sh\" $action"
    case "$apps_json" in
        */.var/app/*) cmd="flatpak-spawn --host $cmd" ;;
    esac
    echo "$cmd"
}

restart_host() {
    local name="$1" unit
    if [ "$no_restart" -eq 1 ]; then
        info "restart $name yourself to load the new app"
        return
    fi
    unit="$(systemctl --user list-units --type=service --state=running --no-legend 2>/dev/null |
        awk '{print $1}' | grep -i "$name" | head -n 1 || true)"
    if [ -n "$unit" ]; then
        systemctl --user restart "$unit" && ok "restarted $unit"
    else
        info "no running $name user service found: restart $name yourself to load the new app"
    fi
}

# ---- Steps -----------------------------------------------------------------------------

install_files() {
    step "Files -> $prefix"
    if [ ! -x "$package_root/bin/sunshinevrbridge" ]; then
        echo "bin/sunshinevrbridge not found in $package_root. Run setup.sh from the extracted" \
            "release package, or make one with: cmake --install build/linux-release --prefix <dir>" >&2
        exit 1
    fi
    if [ "$(readlink -f "$package_root")" = "$(readlink -f "$prefix" 2>/dev/null || echo "$prefix")" ]; then
        ok "running from the install folder, nothing to copy"
    else
        if [ -x "$prefix/bin/sunshinevrbridge" ]; then "$prefix/bin/sunshinevrbridge" --stop >/dev/null 2>&1 || true; fi
        mkdir -p "$prefix"
        local item
        for item in bin etc sunshinevr scripts docs LICENSE README.md; do
            [ -e "$package_root/$item" ] || continue
            rm -rf "${prefix:?}/$item"
            cp -a "$package_root/$item" "$prefix/$item"
        done
        ok "copied"
    fi

    step "Configuration -> $config_dir"
    mkdir -p "$config_dir" "$state_dir"
    local ini="$config_dir/sunshinevrbridge.ini"
    if [ -f "$ini" ]; then
        ok "kept existing $ini"
    else
        sed -e "s|^file[[:space:]]*=[[:space:]]*\$|file = $state_dir/bridge.log|" \
            -e "s|^listen_port[[:space:]]*=.*\$|listen_port = $port|" \
            "$prefix/etc/sunshinevrbridge.ini" >"$ini"
        ok "created $ini (log: $state_dir/bridge.log)"
    fi
}

install_driver() {
    step "SteamVR driver"
    if [ "$skip_driver" -eq 1 ]; then info "skipped (--skip-driver)"; return; fi
    local vr d
    vr="$(steamvr_dir)"
    if [ -z "$vr" ]; then
        warn "SteamVR not found. Install SteamVR from Steam, start it once, then run this again."
        return
    fi
    while IFS= read -r d; do
        if [ "$(basename "$d")" = "$driver_name" ] && [ "$d" != "$prefix/$driver_name" ]; then
            "$vr/bin/vrpathreg.sh" removedriver "$d" >/dev/null 2>&1 || true
            info "unregistered old copy $d"
        fi
    done < <(registered_drivers)
    "$vr/bin/vrpathreg.sh" adddriver "$prefix/$driver_name" >/dev/null 2>&1 || true
    if registered_drivers | grep -qxF "$prefix/$driver_name"; then
        ok "registered $prefix/$driver_name"
    else
        warn "vrpathreg did not record the driver; try: \"$vr/bin/vrpathreg.sh\" adddriver \"$prefix/$driver_name\""
    fi
    local others
    others="$(registered_drivers | grep -v "/$driver_name\$" | paste -sd, - || true)"
    [ -n "$others" ] && info "other registered drivers: $others"
    info "Linux note: the driver runs in extended mode only for now (see docs/linux.md)."
    if [ "$force_driver" -eq 1 ]; then set_forced_driver "\"$driver_name\""; fi
}

set_forced_driver() {
    local f
    f="$(steam_config_file steamvr.vrsettings)"
    if [ -z "$f" ]; then warn "steamvr.vrsettings not found (start SteamVR once first)"; return; fi
    if [ "$1" = null ]; then
        [ "$(json_edit get "$f" steamvr.forcedDriver 2>/dev/null || true)" = "$driver_name" ] || return 0
        json_edit set "$f" steamvr.forcedDriver null && ok "removed forcedDriver from $f"
    else
        json_edit set "$f" steamvr.forcedDriver "$1" && ok "SteamVR forced to use $driver_name ($f)"
    fi
}

configure_vrto3d() {
    step "VRto3D (OpenTrack input)"
    local f
    f="$(steam_config_file vrto3d/default_config.json)"
    if [ -z "$f" ]; then
        warn "VRto3D config not found: install VRto3D and start SteamVR once, then run with --configure-vrto3d again."
        return
    fi
    json_edit set "$f" use_open_track true
    json_edit set "$f" open_track_port 4242
    ok "use_open_track = true, open_track_port = 4242 in $f"
}

local_subnet() {
    command -v ip >/dev/null || return 0
    ip -o -f inet route show scope link 2>/dev/null | awk '$1 ~ /\// {print $1; exit}' || true
}

install_firewall() {
    step "Firewall (UDP $port from the local network)"
    local subnet
    subnet="$(local_subnet)"
    if command -v ufw >/dev/null; then
        if [ "$firewall" -eq 1 ]; then
            sudo ufw allow proto udp from "${subnet:-any}" to any port "$port" comment sunshineVRbridge &&
                ok "ufw rule added"
        else
            info "if ufw is on: sudo ufw allow proto udp from ${subnet:-<your LAN>} to any port $port (or rerun with --firewall)"
        fi
    elif command -v firewall-cmd >/dev/null; then
        if [ "$firewall" -eq 1 ]; then
            sudo firewall-cmd --permanent --add-port="$port/udp" && sudo firewall-cmd --reload &&
                ok "firewalld port opened"
        else
            info "if firewalld is on: sudo firewall-cmd --permanent --add-port=$port/udp && sudo firewall-cmd --reload (or rerun with --firewall)"
        fi
    else
        info "no ufw or firewalld found; open UDP $port in your firewall if you use one"
    fi
}

install_host_apps() {
    step "Streaming host app '$app_name'"
    if [ "$skip_host_app" -eq 1 ]; then info "skipped (--skip-host-app)"; return; fi
    local found=0 c
    while IFS= read -r c; do
        [ -n "$c" ] || continue
        found=1
        json_edit set-app "$c" "$app_name" "$(session_cmd "$c" start)" "$(session_cmd "$c" stop)"
        ok "app '$app_name' in $c (backup next to it)"
        restart_host "$(host_name "$c")"
    done < <(host_configs)
    if [ "$found" -eq 0 ]; then
        warn "no Sunshine, Apollo, Vibeshine or Vibepollo config found. Start the host once, pass --host-config-dir, or add the app by hand (--print-app-json)."
    fi
}

next_steps() {
    step "Next steps"
    info "1. On the phone: install moonlightVRmod, pair it with this PC as usual (host web UI, PIN)."
    info "2. Long-press the PC in moonlightVRmod and turn VR mode on; pick your viewer (or scan its QR)."
    info "3. Set the stream resolution to the size SteamVR should render (both eyes side by side)."
    info "4. Start the '$app_name' app. SteamVR starts once the phone sends poses."
    info "   Logs: $state_dir/session.log and $state_dir/bridge.log"
    info "Full guide: $prefix/docs/setup.md"
}

do_check() {
    step "Files"
    if [ -x "$prefix/bin/sunshinevrbridge" ]; then ok "$prefix/bin/sunshinevrbridge"; else warn "$prefix/bin/sunshinevrbridge missing"; fi
    if [ -f "$config_dir/sunshinevrbridge.ini" ]; then ok "$config_dir/sunshinevrbridge.ini"; else warn "$config_dir/sunshinevrbridge.ini missing"; fi
    step "Bridge"
    local s
    s="$("$prefix/bin/sunshinevrbridge" --status --config "$config_dir/sunshinevrbridge.ini" 2>/dev/null || true)"
    if [ -n "$s" ]; then ok "running: $s"; else info "not running (it is started by the streaming app)"; fi
    if command -v ss >/dev/null && ss -lun 2>/dev/null | grep -q ":$port\b"; then info "UDP $port is in use"; fi
    step "SteamVR"
    local vr
    vr="$(steamvr_dir)"
    if [ -n "$vr" ]; then ok "SteamVR at $vr"; else warn "SteamVR not found (install it and start it once)"; fi
    if registered_drivers | grep -qxF "$prefix/$driver_name"; then ok "driver registered"; else warn "driver not registered"; fi
    local f
    f="$(steam_config_file steamvr.vrsettings)"
    if [ -n "$f" ] && s="$(json_edit get "$f" steamvr.forcedDriver 2>/dev/null)"; then info "forcedDriver = $s"; fi
    step "Streaming hosts"
    local c any=0
    while IFS= read -r c; do
        [ -n "$c" ] || continue
        any=1
        if json_edit has-app "$c" "$app_name"; then ok "$(host_name "$c"): app '$app_name' present"
        else warn "$(host_name "$c"): app '$app_name' missing ($c)"; fi
    done < <(host_configs)
    [ "$any" -eq 1 ] || warn "no Sunshine-family host config found"
    echo
    if [ "$problems" -eq 0 ]; then echo "Everything looks set up."; else echo "$problems problem(s) found."; fi
}

do_uninstall() {
    # This script may live in the folder it is about to delete: carry on from a copy.
    if [ -z "${SVB_SETUP_COPY:-}" ] && [ "$(readlink -f "$package_root")" = "$(readlink -f "$prefix" 2>/dev/null || true)" ]; then
        local copy
        copy="$(mktemp)"
        cp "$0" "$copy"
        SVB_SETUP_COPY=1 exec bash "$copy" "${original_args[@]}"
    fi
    step "Streaming host apps"
    local c
    while IFS= read -r c; do
        [ -n "$c" ] || continue
        if json_edit remove-app "$c" "$app_name"; then
            ok "removed '$app_name' from $c"
            restart_host "$(host_name "$c")"
        fi
    done < <(host_configs)
    step "SteamVR driver"
    local vr d
    vr="$(steamvr_dir)"
    if [ -n "$vr" ]; then
        while IFS= read -r d; do
            if [ "$(basename "$d")" = "$driver_name" ]; then
                "$vr/bin/vrpathreg.sh" removedriver "$d" >/dev/null 2>&1 || true
                ok "unregistered $d"
            fi
        done < <(registered_drivers)
        set_forced_driver null
    fi
    step "Files"
    if [ -x "$prefix/bin/sunshinevrbridge" ]; then "$prefix/bin/sunshinevrbridge" --stop >/dev/null 2>&1 || true; fi
    if [ -d "$prefix" ]; then rm -rf "${prefix:?}" && ok "deleted $prefix"; fi
    if [ "$purge" -eq 1 ]; then
        rm -rf "${config_dir:?}" "${state_dir:?}" && ok "deleted $config_dir and $state_dir"
    else
        info "kept $config_dir and $state_dir (--purge deletes them)"
    fi
    info "firewall rules, if you added any, stay: remove them with ufw/firewall-cmd"
}

case "$mode" in
    print)
        cmd="\"$prefix/scripts/vr-session.sh\""
        json_edit print-app /dev/null "$app_name" "$cmd start" "$cmd stop"
        ;;
    check) do_check ;;
    uninstall) do_uninstall ;;
    install)
        echo "sunshineVRbridge setup (install folder: $prefix)"
        install_files
        install_driver
        [ "$vrto3d" -eq 1 ] && configure_vrto3d
        install_firewall
        install_host_apps
        next_steps
        echo
        if [ "$problems" -eq 0 ]; then echo "Done."; else echo "Done, with $problems warning(s) above."; fi
        ;;
esac
