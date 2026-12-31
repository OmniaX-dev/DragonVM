#!/bin/bash
# The machine file's reader (src/runtime/ConfigLoader.cpp): each case is a file and a text that drun
# must print with it. Run from anywhere: tests/config/run_tests.sh   (CONFIG_TEST_BIN=<dir>: the
# build directory, if it isn't bin.)
cd "$(dirname "$0")"
BIN="$(cd "${CONFIG_TEST_BIN:-../../bin}" && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
mkdir "$OUT/config"; ln -s "$BIN/dragon" "$OUT/dragon"
pass=0; fail=0

# test <name> <starts: yes / no> <expected text ("": no messages)> <the file>
test_file() {
	printf '%s' "$4" > "$OUT/config/m.dvm"
	local log starts=yes
	log="$(cd "$BIN" && ./drun "$OUT/config/m.dvm" --max-cycles 1000 2>&1)"
	grep -qF "cannot start the machine" <<< "$log" && starts=no
	if [ "$starts" != "$2" ] || ! grep -qF -- "$3" <<< "$log" || { [ -z "$3" ] && grep -qF "m.dvm:" <<< "$log"; }; then
		echo "FAIL $1: starts: $starts, expected $2 and: $3"; echo "$log" | head -5; fail=$((fail + 1))
	else
		pass=$((pass + 1))
	fi
}

BASE='"bios": "../dragon/bios.bin", "cmos": "../dragon/cmos.dr", "cpu": { "extensions": ["extmov", "extalu", "extfpu"] }'
DISK='"disks": [ { "file": "../dragon/disk.drd" } ]'
bad() { test_file "$1" no "$2" "{ $BASE, $DISK, $3 }"; }

test_file "the stock machine" yes "" "$(cat ../../extra/config/testMachine.dvm)"
test_file "the smallest" yes "" "{ $BASE, $DISK }"
test_file "comments" yes "" "// one
{ $BASE, /* two */ $DISK }"
test_file "unknown name" yes "cpuu: unknown name, ignored" "{ $BASE, $DISK, \"cpuu\": 1 }"
test_file "unknown name inside" yes "display.effects.blom: unknown name" "{ $BASE, $DISK, \"display\": { \"effects\": { \"blom\": true } } }"
test_file "no disks" no "disks: at least one is needed" "{ $BASE }"
test_file "no bios: the program's" yes "" "{ \"cmos\": \"../dragon/cmos.dr\", \"cpu\": { \"extensions\": [\"extmov\", \"extalu\"] }, $DISK }"
test_file "no cmos" no "cmos: is missing" "{ $DISK }"
test_file "a file that isn't there" no "/config/nope.bin (paths start from the machine file's folder)" "{ \"bios\": \"nope.bin\", \"cmos\": \"../dragon/cmos.dr\", $DISK }"
test_file "a disk that isn't there" no "disks[0].file: there is no such file: /nope.drd" "{ $BASE, \"disks\": [ { \"file\": \"/nope.drd\" } ] }"
test_file "old format" no "this is the old format" "# a machine
Disks = dragon/disk.drd"
test_file "empty" no "not valid JSON" ""
test_file "broken JSON" no "line 1, column" "{ $BASE,, }"
test_file "not an object" no "the machine file: must be an object" "[1]"
bad "twice" '"cmos" is written twice' '"cmos": "x"'
bad "not an object inside" 'memory: must be an object' '"memory": 5'
bad "RAM too small" 'memory.size_kb: is 16384, must be from 20480' '"memory": { "size_kb": 16384 }'
bad "huge number" 'memory.size_kb: is 18446744073709551615' '"memory": { "size_kb": 18446744073709551615 }'
bad "not whole" 'disk_interface.block_size: must be a whole number' '"disk_interface": { "block_size": 1.5 }'
bad "boolean" 'display.effects.crt: must be true or false' '"display": { "effects": { "crt": "yes" } }'
bad "color" 'display.single_color.foreground: must be a color' '"display": { "single_color": { "foreground": "#00990" } }'
bad "too few columns" 'display.columns: is 40' '"display": { "columns": 40 }'
bad "too many rows" 'display.rows: is 101' '"display": { "rows": 101 }'
bad "palette" 'display.palette: is 2' '"display": { "palette": 2 }'
bad "cursor" 'display.cursor: must be "both", "guest" or "host"' '"display": { "cursor": "mine" }'
test_file "cursor: the guest's" yes "" "{ $BASE, $DISK, \"display\": { \"cursor\": \"guest\" } }"
test_file "cursor: the host's" yes "" "{ $BASE, $DISK, \"display\": { \"cursor\": \"host\" } }"
test_file "gpu" yes "" "{ $BASE, $DISK, \"display\": { \"gpu\": { \"enabled\": true, \"width\": 800, \"height\": 600, \"thread\": false, \"shader_threads\": 4 } } }"
test_file "no gpu" yes "" "{ $BASE, $DISK, \"display\": { \"gpu\": { \"enabled\": false } } }"
test_file "gpu 16:9" yes "" "{ $BASE, $DISK, \"display\": { \"gpu\": { \"width\": 1366, \"height\": 768 } } }"
test_file "gpu largest" yes "" "{ $BASE, $DISK, \"display\": { \"gpu\": { \"width\": 1920, \"height\": 1080 } } }"
bad "gpu width" 'display.gpu.width: is 1921' '"display": { "gpu": { "width": 1921 } }'
bad "gpu height" 'display.gpu.height: is 1081' '"display": { "gpu": { "height": 1081 } }'
bad "gpu height" 'display.gpu.height: is 8' '"display": { "gpu": { "height": 8 } }'
bad "gpu enabled" 'display.gpu.enabled: must be true or false' '"display": { "gpu": { "enabled": 1 } }'
bad "gpu shader threads" 'display.gpu.shader_threads: is 65' '"display": { "gpu": { "shader_threads": 65 } }'
test_file "gpu unknown name" yes "display.gpu.with: unknown name" "{ $BASE, $DISK, \"display\": { \"gpu\": { \"with\": 800 } } }"
bad "serial" 'serial.backend: must be' '"serial": { "backend": "usb" }'
bad "midi without device" 'serial.device: is missing' '"serial": { "backend": "midi" }'
bad "network" 'network.mode: must be' '"network": { "mode": "maybe" }'
bad "no folder" 'network.folder: is missing' '"network": { "mode": "folder" }'
bad "allow" 'network.allow[1]: must be a host name' '"network": { "mode": "on", "allow": ["a.org", "b,c"] }'
bad "empty allow" 'network.allow: is empty' '"network": { "mode": "on", "allow": [] }'
test_file "keyboard" yes "" "{ $BASE, $DISK, \"keyboard\": { \"mode\": \"macos\" } }"
bad "keyboard mode" 'keyboard.mode: must be "standard" or "macos"' '"keyboard": { "mode": "mac" }'
test_file "clipboard" yes "" "{ $BASE, $DISK, \"clipboard\": { \"shared\": true } }"
bad "clipboard shared" 'clipboard.shared: must be true or false' '"clipboard": { "shared": "host" }'
test_file "read-only disk" yes "" "{ $BASE, \"disks\": [ { \"file\": \"../dragon/disk.drd\", \"read_only\": true } ] }"
test_file "read_only" no 'read_only: must be true or false' "{ $BASE, \"disks\": [ { \"file\": \"../dragon/disk.drd\", \"read_only\": 1 } ] }"
test_file "shared folder" yes "" "{ $BASE, $DISK, \"shared_folder\": { \"path\": \"/tmp\", \"writable\": true } }"
bad "shared folder without path" 'shared_folder.path: is missing' '"shared_folder": { "writable": true }'
bad "shared folder writable" 'shared_folder.writable: must be true or false' '"shared_folder": { "path": "/tmp", "writable": "yes" }'
test_file "host call" yes "" "{ $BASE, $DISK, \"host_call\": { \"services\": [\"dsc\", \"my-tool_2\"] } }"
bad "host call path" 'host_call.services[0]: must be a program'"'"'s name (a-z, 0-9, - and _), as dsc' '"host_call": { "services": ["../dsc"] }'
bad "host call capitals" 'host_call.services[1]: must be a program'"'"'s name (a-z, 0-9, - and _), as dsc' '"host_call": { "services": ["dsc", "DSC"] }'
bad "host call not a list" 'host_call.services: must be' '"host_call": { "services": "dsc" }'
test_file "host call: flash_bios" yes "" "{ $BASE, $DISK, \"host_call\": { \"services\": [\"dtools\"], \"flash_bios\": true } }"
bad "host call: flash_bios not a bool" 'host_call.flash_bios: must be true or false' '"host_call": { "flash_bios": "yes" }'
test_file "host call: flash_bios, the program's BIOS" yes "its BIOS can't be flashed" "{ \"cmos\": \"../dragon/cmos.dr\", \"cpu\": { \"extensions\": [\"extmov\", \"extalu\"] }, $DISK, \"host_call\": { \"flash_bios\": true } }"
echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
