#!/bin/bash
# The host call device (src/hardware/HostCall.cpp) with the host's dsc as its service, and dsc's
# --host-call mode (src/tools/HostCallClient.cpp); flashing the BIOS (dtools bios-flash, the runtime). Run from anywhere: tests/host_call/run_tests.sh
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
# dtools --host-call (libimg's and flash's service): only image, image-info and bios-flash; any other tool is refused.
check "dtools --host-call: another tool" "$(cd "$OUT" && "$BIN/dtools" --host-call / new-vdisk 1024 x.drd < /dev/null > /dev/null 2>&1; echo $?; [ -e x.drd ] && echo made)" 31
check "dtools --host-call image alone" "$("$BIN/dtools" --host-call / image a.png b.qoi < /dev/null > /dev/null 2>&1; echo $?)" 1

# ---- Flashing the BIOS (src/tools/BiosFlash.cpp): dtools bios-flash stages it, the runtime flashes it ----
# A machine with a copy of the ROM; flashed.drx returns the CMOS's BiosFlash (1: flashed, 2: without the screen).
F="$OUT/flash"; mkdir -p "$F"
cp "$BIN/dragon/bios.bin" "$F/bios.bin"; cp "$BIN/dragon/cmos.dr" "$F/cmos.dr"
printf '{ "bios": "bios.bin", "cmos": "cmos.dr", "cpu": { "extensions": ["extmov", "extalu", "extfpu"] }, "disks": [ { "file": "%s" } ] }\n' "$BIN/dragon/disk.drd" > "$F/m.dvm"
printf '#import("dragon-sdk")\nsub main() -> i32 { return cast<i32>(*cast<u8*>(dr::CMOSRegisters.BiosFlash)); }\n' > "$F/flashed.ds"
"$BIN/dsc" "$F/flashed.ds" -L "$BIN/ds/libs/libcore/lib" -L "$BIN/ds/machine/dragon-sdk/lib" -o "$F/flashed.drx" > "$OUT/log" 2>&1 || { cat "$OUT/log"; exit 1; }
printf 'sub main() -> i32 { return 1; }\n' > "$F/ram.ds"
"$BIN/dsc" "$F/ram.ds" --raw -o "$F/ram.bin" > "$OUT/log" 2>&1 || { cat "$OUT/log"; exit 1; }
IMAGE="$BIN/ds-out/release/bios/bios.bin"			# (the BIOS package's: without the padding)
start() { (cd "$BIN" && timeout 60 ./drun "$F/m.dvm" "$F/flashed.drx" --max-cycles 100000000 2> "$F/err" | cat; cat "$F/err") | sed -n 's/.*RV = 0x[0-9A-F]* (\(.*\))/\1/p'; }
flash() { "$BIN/dtools" bios-flash "$@" > "$F/out" 2>&1; echo $?; }
staged() { [ -e "$F/bios.bin.new" ] || [ -e "$F/bios.bin.flash" ] && echo staged || echo none; }

check "bios-flash without --rom" "$(flash "$IMAGE")" 31
check "bios-flash: a DRX" "$(flash "$F/flashed.drx" --rom "$F/bios.bin"; grep -c "a program (a DRX)" "$F/out")" "31
1"
check "bios-flash: a program for the RAM" "$(flash "$F/ram.bin" --rom "$F/bios.bin"; grep -c "outside of it" "$F/out")" "31
1"
head -c 16777217 /dev/zero > "$F/big"; : > "$F/empty"
check "bios-flash: over 16 MiB" "$(flash "$F/big" --rom "$F/bios.bin")" 31
check "bios-flash: empty" "$(flash "$F/empty" --rom "$F/bios.bin")" 31
check "bios-flash: nothing staged by those" "$(staged)" none
check "bios-flash --status: none" "$(flash --status --rom "$F/bios.bin")" 1
cp "$F/bios.bin" "$F/before.bin"
check "bios-flash: staged" "$(flash "$IMAGE" --rom "$F/bios.bin" --backup "$F/backup.bin"; staged)" "0
staged"
check "bios-flash --status: staged" "$(flash --status --quiet --rom "$F/bios.bin"; cat "$F/out")" 0
check "bios-flash: padded to 16 MiB" "$(stat -c %s "$F/bios.bin.new")" 16777216
check "bios-flash --backup: the ROM without its padding" "$(head -c "$(stat -c %s "$F/backup.bin")" "$F/before.bin" | cmp - "$F/backup.bin" && tail -c +$(( $(stat -c %s "$F/backup.bin") + 1 )) "$F/before.bin" | tr -d '\377' | wc -c)" 0
check "the start flashes it" "$(start; grep -c "The BIOS was flashed" "$F/err")" "1
1"
check "flashed: the image, padded" "$(head -c "$(stat -c %s "$IMAGE")" "$F/bios.bin" | cmp - "$IMAGE" && stat -c %s "$F/bios.bin")" 16777216
check "flashed: the old one kept" "$(cmp "$F/before.bin" "$F/bios.bin.old" && staged)" none
check "once: the next start doesn't" "$(start)" 0
check "--no-screen" "$(flash "$IMAGE" --rom "$F/bios.bin" --no-screen > /dev/null; start)" 2
check "--cancel" "$(flash "$IMAGE" --rom "$F/bios.bin" > /dev/null; flash --cancel --rom "$F/bios.bin"; staged; start)" "0
none
0"
cp "$F/bios.bin" "$F/before.bin"
printf 'broken' > "$F/bios.bin.new"; : > "$F/bios.bin.flash"
check "a broken image isn't flashed" "$(start; grep -c "wasn't flashed" "$F/err"; cmp "$F/before.bin" "$F/bios.bin" && staged)" "0
1
none"
# As a service (dtools --host-call): the ROM is only the one dvm names (bios::EnvironmentVariable), never the guest's.
check "--host-call bios-flash: not allowed" "$(DRAGON_BIOS_FLASH= "$BIN/dtools" --host-call / bios-flash --status < /dev/null > /dev/null 2>&1; echo $?)" 31
check "--host-call bios-flash: no --rom from the guest" "$(DRAGON_BIOS_FLASH="$F/bios.bin" "$BIN/dtools" --host-call / bios-flash --status --rom "$F/other.bin" < /dev/null > /dev/null 2>&1; echo $?)" 31
check "--host-call bios-flash --status: the named ROM" "$(flash "$IMAGE" --rom "$F/bios.bin" > /dev/null; DRAGON_BIOS_FLASH="$F/bios.bin" "$BIN/dtools" --host-call / bios-flash --status --quiet < /dev/null > /dev/null 2>&1; echo $?)" 0
check "--host-call bios-flash --cancel" "$(DRAGON_BIOS_FLASH="$F/bios.bin" "$BIN/dtools" --host-call / bios-flash --cancel < /dev/null > /dev/null 2>&1; echo $?; staged)" "0
none"

echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
