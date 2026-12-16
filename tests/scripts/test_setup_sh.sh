#!/usr/bin/env bash
# Smoke test of scripts/linux/setup.sh and vr-session.sh against a fake home folder (fake
# SteamVR, a native and a Flatpak Sunshine) with a real package and bridge.
# Usage: test_setup_sh.sh <package dir from cmake --install>
set -euo pipefail
pkg="$(readlink -f "$1")"
H="$(mktemp -d)"
trap 'HOME=$H "$H/.local/share/sunshinevrbridge/bin/sunshinevrbridge" --stop >/dev/null 2>&1 || true; rm -rf "$H"' EXIT
fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }

vr="$H/.steam/steam/steamapps/common/SteamVR"
mkdir -p "$vr/bin" "$H/.config/openvr" "$H/.config/sunshine" "$H/.steam/steam/config" "$H/fakebin" \
    "$H/.var/app/dev.lizardbyte.app.Sunshine/config/sunshine"
cat >"$vr/bin/vrpathreg.sh" <<EOS
#!/bin/sh
python3 -I - "\$@" <<'PY'
import json, sys
p = "$H/.config/openvr/openvrpaths.vrpath"
j = json.load(open(p)); d = j.setdefault("external_drivers", [])
if sys.argv[1] == "adddriver" and sys.argv[2] not in d: d.append(sys.argv[2])
if sys.argv[1] == "removedriver" and sys.argv[2] in d: d.remove(sys.argv[2])
json.dump(j, open(p, "w"))
PY
EOS
chmod +x "$vr/bin/vrpathreg.sh"
echo "{\"runtime\": [\"$vr\"], \"external_drivers\": [\"/other/vrto3d\"]}" >"$H/.config/openvr/openvrpaths.vrpath"
echo '{"steamvr": {"enableHomeApp": false}}' >"$H/.steam/steam/config/steamvr.vrsettings"
echo '{"env": {}, "apps": [{"name": "Desktop"}]}' >"$H/.config/sunshine/apps.json"
touch "$H/.config/sunshine/sunshine.conf"
echo '{"env": {}, "apps": []}' >"$H/.var/app/dev.lizardbyte.app.Sunshine/config/sunshine/apps.json"
printf '#!/bin/sh\necho "$*" >> "%s/steam.log"\n' "$H" >"$H/fakebin/steam"
chmod +x "$H/fakebin/steam"

export HOME="$H" PATH="$H/fakebin:$PATH"
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_STATE_HOME
inst="$H/.local/share/sunshinevrbridge"
apps="$H/.config/sunshine/apps.json"
flat="$H/.var/app/dev.lizardbyte.app.Sunshine/config/sunshine/apps.json"

bash "$pkg/scripts/setup.sh" --force-driver --no-service-restart >/dev/null
bash "$pkg/scripts/setup.sh" --no-service-restart >/dev/null # twice: idempotent
check "installed" "[ -x '$inst/bin/sunshinevrbridge' ]"
check "config created" "grep -q '^file = $H/.local/state/sunshinevrbridge/bridge.log' '$H/.config/sunshinevrbridge/sunshinevrbridge.ini'"
check "driver registered" "grep -q '$inst/sunshinevr' '$H/.config/openvr/openvrpaths.vrpath'"
check "forcedDriver set" "grep -q '\"forcedDriver\": \"sunshinevr\"' '$H/.steam/steam/config/steamvr.vrsettings'"
check "one app in native Sunshine" "[ \"\$(grep -c '\"VR (SteamVR)\"' '$apps')\" = 1 ]"
check "Desktop kept" "grep -q '\"Desktop\"' '$apps'"
check "Flatpak app uses flatpak-spawn" "grep -q 'flatpak-spawn --host' '$flat'"
check "--check is clean" "bash '$inst/scripts/setup.sh' --check | grep 'Everything looks set up' >/dev/null"

(sleep 2; "$inst/bin/svb_simclient" --seconds 4 --rate 100 >/dev/null 2>&1) &
bash "$inst/scripts/vr-session.sh" start --wait 10 >/dev/null
check "bridge running with phone" "bash '$inst/scripts/vr-session.sh' status | grep 'source=127.0.0.1' >/dev/null"
check "SteamVR launched after the phone" "grep -q 'steam://rungameid/250820' '$H/steam.log'"
check "session log says phone connected" "grep -q 'phone connected' '$H/.local/state/sunshinevrbridge/session.log'"
bash "$inst/scripts/vr-session.sh" stop >/dev/null
check "bridge stopped" "bash '$inst/scripts/vr-session.sh' status | grep 'bridge: not running' >/dev/null"
wait

bash "$inst/scripts/setup.sh" --uninstall --no-service-restart >/dev/null
check "uninstalled" "[ ! -e '$inst' ]"
check "driver unregistered" "! grep -q sunshinevr '$H/.config/openvr/openvrpaths.vrpath'"
check "other driver kept" "grep -q /other/vrto3d '$H/.config/openvr/openvrpaths.vrpath'"
check "forcedDriver removed" "! grep -q forcedDriver '$H/.steam/steam/config/steamvr.vrsettings'"
check "app removed" "! grep -q 'VR (SteamVR)' '$apps' '$flat'"
exit $fail
