#!/bin/bash
# The shared folder device (src/hardware/SharedFolder.cpp), and machines with more than one disk or a
# read-only one. Run from anywhere: tests/shared_folder/run_tests.sh   (SHARED_TEST_BIN=<dir>: the build
# directory, if it isn't bin.)
cd "$(dirname "$0")"
HERE="$PWD"
BIN="$(cd "${SHARED_TEST_BIN:-../../bin}" && pwd)"
CONFIG="$BIN/config/testMachine.dvm"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
pass=0; fail=0
check() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); else echo "FAIL $1: $2, expected $3"; fail=$((fail + 1)); fi; }

for t in device disks; do
	"$BIN/dsc" "$HERE/$t.ds" -L "$BIN/ds/libs/libcore/lib" -L "$BIN/ds/machine/dragon-sdk/lib" -o "$OUT/$t.drx" > "$OUT/log" 2>&1 || { cat "$OUT/log"; exit 1; }
done

make_folder() {
	rm -rf "$OUT/shared" "$OUT/outside"
	mkdir -p "$OUT/shared/sub" "$OUT/outside"
	cd "$OUT/shared"
	echo "from the host" > a.txt; chmod 644 a.txt; touch -d @1000000000 a.txt
	echo deep > sub/deep.txt; echo secret > ../outside/secret.txt
	truncate -s 3G big.bin; mkfifo pipe
	ln -s a.txt good.txt; ln -s ../outside/secret.txt leak.txt; ln -s ../outside out; ln -s ../outside/made dangling; ln -s sub inside
	touch "$(printf 'n%.0s' {1..57})"
	cd "$OUT"
}
# run <machine> <program> <drun options ...>: what main returned
run() { local m="$1" p="$2"; shift 2; (cd "$BIN" && ./drun "$m" "$OUT/$p.drx" --max-cycles 100000000 "$@" 2>&1) | sed -n 's/.*RV = 0x[0-9A-F]* (\(.*\))/\1/p'; }

make_folder; check "writable" "$(run "$CONFIG" device --share "$OUT/shared" -- rw)" 0
check "nothing got out" "$(ls "$OUT/outside"; cat "$OUT/outside/secret.txt")" "secret.txt
secret"
check "written" "$(cat "$OUT/shared/second.txt")" "hello"
make_folder; before="$(ls -lR --time-style=full-iso "$OUT/shared" "$OUT/outside")"
check "read only" "$(run "$CONFIG" device --share-read-only "$OUT/shared" -- ro)" 0
check "nothing changed" "$(ls -lR --time-style=full-iso "$OUT/shared" "$OUT/outside")" "$before"
check "no folder" "$(run "$CONFIG" device -- none)" 0
check "a folder that isn't there" "$(run "$CONFIG" device --share "$OUT/nowhere" -- none)" 0

dt() { "$BIN/dtools" "$@" > "$OUT/log" 2>&1 || { echo "dtools $*:"; cat "$OUT/log"; exit 1; }; }
dt new-vdisk "$OUT/one.drd" 8388608
dt new-dpt "$OUT/one.drd" -p 1048576 -l Empty -p 4194304 -l Files
dt dfs "$OUT/one.drd" 2 mkfs
dt dfs "$OUT/one.drd" 2 put "$OUT/shared/a.txt" /a.txt
cp "$OUT/one.drd" "$OUT/two.drd"; chmod 444 "$OUT/two.drd"; before="$(sha1sum < "$OUT/two.drd")"
cat > "$OUT/m.dvm" <<END
{ "bios": "$BIN/dragon/bios.bin", "cmos": "$BIN/dragon/cmos.dr", "cpu": { "extensions": ["extmov", "extalu", "extfpu"] },
  "disks": [ { "file": "$BIN/dragon/disk.drd" }, { "file": "$OUT/one.drd" }, { "file": "$OUT/two.drd", "read_only": true } ] }
END
check "disks" "$(run "$OUT/m.dvm" disks --boot)" 0
check "the read-only disk's file" "$(sha1sum < "$OUT/two.drd")" "$before"
check "the other disk" "$("$BIN/dtools" dfs "$OUT/one.drd" 2 fsck | grep -c clean)" 1

echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
