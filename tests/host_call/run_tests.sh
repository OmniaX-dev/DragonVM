#!/bin/bash
# The host call device (src/hardware/HostCall.cpp) with the host's dsc as its service, and dsc's
# --host-call mode (src/tools/HostCallClient.cpp). Run from anywhere: tests/host_call/run_tests.sh
# (HOSTCALL_TEST_BIN=<dir>: the build directory, if it isn't bin.)
cd "$(dirname "$0")"
HERE="$PWD"
BIN="$(cd "${HOSTCALL_TEST_BIN:-../../bin}" && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
pass=0; fail=0
check() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); else echo "FAIL $1: $2, expected $3"; fail=$((fail + 1)); fi; }

"$BIN/dsc" "$HERE/device.ds" -L "$BIN/ds/libs/libcore/lib" -L "$BIN/ds/machine/dragon-sdk/lib" -o "$OUT/device.drx" > "$OUT/log" 2>&1 || { cat "$OUT/log"; exit 1; }

machine() {		# machine <file> [the host_call section]
	cat > "$1" <<END
{ "bios": "$BIN/dragon/bios.bin", "cmos": "$BIN/dragon/cmos.dr", "cpu": { "extensions": ["extmov", "extalu", "extfpu"] },
  "disks": [ { "file": "$BIN/dragon/disk.drd" } ] ${2:+, $2} }
END
}
machine "$OUT/on.dvm" '"host_call": { "services": ["dsc"] }'
machine "$OUT/off.dvm"
machine "$OUT/other.dvm" '"host_call": { "services": ["not-a-program-here"] }'
# run <kind>: what main returned
run() { (cd "$BIN" && timeout 60 ./drun "$OUT/$1.dvm" "$OUT/device.drx" --max-cycles 20000000000 -- "$1" 2>&1) | sed -n 's/.*RV = 0x[0-9A-F]* (\(.*\))/\1/p'; }

check "the device, with dsc" "$(run on)" 0
check "no host_call" "$(run off)" 0
check "a service that isn't there" "$(run other)" 0
check "no dsc left running" "$(pgrep -f -- "$BIN/dsc --host-call" | wc -l)" 0

# dsc --host-call, without a machine: its file requests go nowhere, so it ends.
check "dsc --host-call alone" "$("$BIN/dsc" --host-call / m.ds < /dev/null > /dev/null 2>&1; echo $?)" 1
# dtools --host-call (libimg's service): only image and image-info; any other tool is refused.
check "dtools --host-call: another tool" "$(cd "$OUT" && "$BIN/dtools" --host-call / new-vdisk 1024 x.drd < /dev/null > /dev/null 2>&1; echo $?; [ -e x.drd ] && echo made)" 31
check "dtools --host-call image alone" "$("$BIN/dtools" --host-call / image a.png b.qoi < /dev/null > /dev/null 2>&1; echo $?)" 1

echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
