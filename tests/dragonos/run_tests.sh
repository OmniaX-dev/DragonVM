#!/bin/bash
# DragonOS itself, booted: what only the running system can show (pipes between processes, #!
# scripts, wingsh's pipelines, aliases, $(...), globs: shell.w; its language: lang.w; their output
# compared with shell.expected and lang.expected).
# A copy of the build's disk gets the test programs in /home/test and a wingsh config.w that runs
# them; dvm runs it headless (SDL's offscreen driver) until the programs say they're done, and their
# output is read off the disk. Run from anywhere: tests/dragonos/run_tests.sh
# (DRAGONOS_TEST_BIN=<dir>: the build directory, if it isn't bin. It needs dvm, dsc, dtools, and the
# guest software: the ds_env target. KEEP=1: its folder stays, for a look at dvm.log and the disk.)
cd "$(dirname "$0")"
HERE="$PWD"
BIN="$(cd "${DRAGONOS_TEST_BIN:-../../bin}" && pwd)"
OUT="$(mktemp -d)"
DVM=""
trap '[ -n "$DVM" ] && kill "$DVM" 2> /dev/null; [ -z "$KEEP" ] && rm -rf "$OUT"' EXIT
pass=0; fail=0

"$BIN/dsc" "$HERE/pipes.ds" -L "$BIN/ds-out/release/lib" --dynamic -O -o "$OUT/pipes.drx" > "$OUT/dsc.log" 2>&1 || { cat "$OUT/dsc.log"; echo "FAIL: dsc"; exit 1; }

# The machine: the build's BIOS and disk (copies), no network, serial, clipboard or effects
mkdir -p "$OUT/dragon"
cp "$BIN/dragon/bios.bin" "$BIN/dragon/cmos.dr" "$BIN/dragon/disk.drd" "$OUT/dragon/"
cat > "$OUT/test.dvm" <<END
{ "bios": "dragon/bios.bin", "cmos": "dragon/cmos.dr",
  "cpu": { "extensions": ["extmov", "extalu", "extfpu"], "clock": { "rate": 5800000, "fixed": true }, "model": "dragon2", "cores": 4 },
  "memory": { "size_kb": 65536 }, "disks": [ { "file": "dragon/disk.drd" } ],
  "display": { "columns": 110, "rows": 30, "effects": { "crt": false, "bloom": false } },
  "serial": { "backend": "none" }, "network": { "mode": "off" }, "clipboard": { "shared": false } }
END
cp "$BIN/font.bmp" "$BIN/icon.png" "$OUT/" 2> /dev/null
[ -d "$BIN/res" ] && cp -r "$BIN/res" "$OUT/"

# The files: the program, its scripts, Drake without its menu's wait, and what wingsh runs
dfs() { "$BIN/dtools" dfs "$OUT/dragon/disk.drd" 2 "$@" > /dev/null; }
printf '#!/home/test/pipes.drx args\n' > "$OUT/s1.w"				# one argument
printf '#!  /home/test/pipes.drx   \r\nrest\n' > "$OUT/s2.w"		# none (spaces, a \r)
printf '#!/home/test/s1.w\n' > "$OUT/s3.w"							# a script as the interpreter
printf '#!/home/test/pipes.drx %0200d\n' 0 > "$OUT/s4.w"			# a line over 128 bytes
printf '#!\n' > "$OUT/s5.w"											# no interpreter
printf '#!/home/test/not-there\n' > "$OUT/s6.w"
printf 'TIMEOUT=0\n' > "$OUT/config.cfg"
# (pipes.drx last: it says when everything is done)
printf 'cd /home/test\nwingsh shell.w > shell.txt 2>&1\nwingsh lang.w one two > lang.txt 2>&1\n/home/test/pipes.drx > /home/test/pipes.txt\n' > "$OUT/config.w"
dfs mkdir -p /home/test
dfs mkdir -p /home/config/wingsh
for f in pipes.drx s1.w s2.w s3.w s4.w s5.w s6.w; do dfs put "$OUT/$f" "/home/test/$f"; done
dfs put "$HERE/shell.w" /home/test/shell.w
dfs put "$HERE/lang.w" /home/test/lang.w
dfs put "$OUT/config.cfg" /boot/drake/config.cfg
dfs put "$OUT/config.w" /home/config/wingsh/config.w

# Boot, until the programs are done (at most a minute)
(cd "$OUT" && SDL_VIDEODRIVER=offscreen exec "$BIN/dvm" test.dvm > "$OUT/dvm.log" 2>&1) &
DVM=$!
for i in $(seq 1 120); do
	grep -q "DRAGONOS-TEST-DONE" "$OUT/dvm.log" 2> /dev/null && break
	kill -0 "$DVM" 2> /dev/null || break
	sleep 0.5
done
sleep 0.5											# (the last writes reach the disk)
kill "$DVM" 2> /dev/null; wait "$DVM" 2> /dev/null; DVM=""
grep -q "DRAGONOS-TEST-DONE" "$OUT/dvm.log" || { echo "FAIL: the tests didn't finish"; tail -20 "$OUT/dvm.log"; }

# Each "ok" line passes, each "FAIL" line fails
"$BIN/dtools" dfs "$OUT/dragon/disk.drd" 2 cat /home/test/pipes.txt > "$OUT/pipes.txt" 2> /dev/null
while IFS= read -r line; do
	case "$line" in
		"ok   "*) pass=$((pass + 1)) ;;
		"FAIL "*) echo "$line"; fail=$((fail + 1)) ;;
	esac
done < "$OUT/pipes.txt"
grep -q "^failures: 0" "$OUT/pipes.txt" || { echo "FAIL: pipes.ds didn't end well:"; tail -5 "$OUT/pipes.txt"; fail=$((fail + 1)); }

# shell.w and lang.w: line by line as their .expected has it
for t in shell lang; do
	"$BIN/dtools" dfs "$OUT/dragon/disk.drd" 2 cat /home/test/$t.txt > "$OUT/$t.txt" 2> /dev/null
	if diff -u "$HERE/$t.expected" "$OUT/$t.txt" > "$OUT/$t.diff"; then
		pass=$((pass + 1))
	else
		echo "FAIL: $t.w's output (- expected, + what came):"; cat "$OUT/$t.diff"; fail=$((fail + 1))
	fi
done

echo "dragonos: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
