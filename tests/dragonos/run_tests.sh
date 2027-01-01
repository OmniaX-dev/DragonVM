#!/bin/bash
# DragonOS itself, booted: what only the running system can show (pipes between processes, #!
# scripts, threads, the pixel mode, libimg, users and permissions: pipes.ds, threads.ds, pixels.ds, images.ds, users.ds; shared memory, channels and poll: ipc.ds; the desktop (blaze, libblaze): blazetest.ds; dcurses' backends and TerminalView: dcurses.ds; libgui's theme files, areas and widgets: gui.ds; wingsh's pipelines, aliases, $(...), globs: shell.w; its
# language: lang.w; users, sudo, su, passwd and the user tool: accounts.w; flash: flash.w; man and the pages, open and the file types:
# man.w; their output compared with shell.expected, lang.expected, accounts.expected, flash.expected and
# man.expected).
# A copy of the build's disk gets the test programs in /home/test (dragon's: the build's user, logged in
# at the start) and a wingsh config.w in dragon's home that runs them (users.ds through sudo: as root); dvm runs it headless (SDL's offscreen driver) until the programs say they're done, and their
# output is read off the disk; the cores run at the same time, each on a host thread. Then threads.ds
# once more on the 4 cores taking turns (cpu.parallel false: as in ddb and drun), and on a dragon1
# (one core, the atomics through the kernel), where pixels.ds also checks a machine without a GPU, and images.ds one without the dtools service. Run from anywhere: tests/dragonos/run_tests.sh
# (DRAGONOS_TEST_BIN=<dir>: the build directory, if it isn't bin. It needs dvm, dsc, dtools, and the
# guest software: the ds_env target. KEEP=1: its folder stays, for a look at dvm.log and the disk.)
cd "$(dirname "$0")"
HERE="$PWD"
BIN="$(cd "${DRAGONOS_TEST_BIN:-../../bin}" && pwd)"
OUT="$(mktemp -d)"
DVM=""
trap '[ -n "$DVM" ] && kill "$DVM" 2> /dev/null; [ -z "$KEEP" ] && rm -rf "$OUT"' EXIT
pass=0; fail=0

for p in pipes threads pixels images users ipc blazetest dcurses gui; do
	"$BIN/dsc" "$HERE/$p.ds" -L "$BIN/ds-out/release/lib" --dynamic -O -o "$OUT/$p.drx" > "$OUT/dsc.log" 2>&1 || { cat "$OUT/dsc.log"; echo "FAIL: dsc $p.ds"; exit 1; }
done

# The machine: the build's BIOS and disk (copies), no network, serial, clipboard or effects.
# machine <model> <cores> [parallel]: its file.
mkdir -p "$OUT/dragon"
cp "$BIN/dragon/bios.bin" "$BIN/dragon/cmos.dr" "$BIN/dragon/disk.drd" "$OUT/dragon/"
# (display.gpu: $4, if given; the host's dtools as a service (libimg, flash: the BIOS copy here), unless
# HOST_CALL=off)
machine() {
	cat > "$OUT/test.dvm" <<END
{ "bios": "dragon/bios.bin", "cmos": "dragon/cmos.dr",
  "cpu": { "extensions": ["extmov", "extalu", "extfpu"], "clock": { "rate": 5800000, "fixed": true }, "model": "$1", "cores": $2, "parallel": ${3:-true} },
  "memory": { "size_kb": 65536 }, "disks": [ { "file": "dragon/disk.drd" } ],
  "display": { "columns": 110, "rows": 30, "effects": { "crt": false, "bloom": false }${4:+, \"gpu\": $4} },
  "serial": { "backend": "none" }, "network": { "mode": "off" }, "clipboard": { "shared": false }$([ "$HOST_CALL" != off ] && printf ', "host_call": { "services": ["dtools"], "flash_bios": true }') }
END
}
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
printf 'cd /home/test\nwingsh shell.w > shell.txt 2>&1\nwingsh lang.w one two > lang.txt 2>&1\n/home/test/threads.drx > /home/test/threads.txt\n/home/test/pixels.drx > /home/test/pixels.txt\n/home/test/images.drx > /home/test/images.txt\necho "" | sudo -S /home/test/users.drx > /home/test/users.txt\nwingsh accounts.w > accounts.txt 2>&1\nwingsh flash.w > flash.txt 2>&1\nwingsh man.w > man.txt 2>&1\n/home/test/ipc.drx > /home/test/ipc.txt\n/home/test/blazetest.drx > /home/test/blazetest.txt\n/home/test/dcurses.drx > /home/test/dcurses.txt\n/home/test/gui.drx > /home/test/gui.txt 2>&1\n/home/test/pipes.drx > /home/test/pipes.txt\n' > "$OUT/config.w"
CONFIG=/home/dragon/config/wingsh/config.w
dfs mkdir -p /home/test
dfs chown 1000:1000 /home/test
dfs mkdir -p /home/dragon/config/wingsh
dfs chown 1000:1000 /home/dragon/config/wingsh
for f in pipes.drx threads.drx pixels.drx images.drx users.drx ipc.drx blazetest.drx dcurses.drx gui.drx s1.w s2.w s3.w s4.w s5.w s6.w; do dfs put "$OUT/$f" "/home/test/$f"; done
for f in s1.w s2.w s3.w s4.w s5.w s6.w; do dfs chmod 755 "/home/test/$f"; done		# (run by their #!: x, as on Unix)
dfs put "$HERE/shell.w" /home/test/shell.w
dfs put "$HERE/lang.w" /home/test/lang.w
dfs put "$HERE/accounts.w" /home/test/accounts.w
dfs put "$HERE/flash.w" /home/test/flash.w
dfs put "$HERE/man.w" /home/test/man.w
dfs put "$OUT/config.cfg" /boot/drake/config.cfg
dfs put "$OUT/config.w" "$CONFIG"

# Boots, until the programs are done (at most five minutes: each password takes about a second, and man.w reads
# every package's pages)
boot() {
	(cd "$OUT" && SDL_VIDEODRIVER=offscreen exec "$BIN/dvm" test.dvm > "$OUT/dvm.log" 2>&1) &
	DVM=$!
	for i in $(seq 1 600); do
		grep -q "DRAGONOS-TEST-DONE" "$OUT/dvm.log" 2> /dev/null && break
		kill -0 "$DVM" 2> /dev/null || break
		sleep 0.5
	done
	sleep 0.5										# (the last writes reach the disk)
	kill "$DVM" 2> /dev/null; wait "$DVM" 2> /dev/null; DVM=""
	grep -q "DRAGONOS-TEST-DONE" "$OUT/dvm.log" || { echo "FAIL: the tests didn't finish ($1)"; tail -20 "$OUT/dvm.log"; fail=$((fail + 1)); }
}

# Each "ok" line of a program's output passes, each "FAIL" line fails (results <file> <name>)
results() {
	"$BIN/dtools" dfs "$OUT/dragon/disk.drd" 2 cat "/home/test/$1" > "$OUT/$1" 2> /dev/null
	while IFS= read -r line; do
		case "$line" in
			"ok   "*) pass=$((pass + 1)) ;;
			"FAIL "*) echo "$2: $line"; fail=$((fail + 1)) ;;
		esac
	done < "$OUT/$1"
	grep -q "^failures: 0" "$OUT/$1" || { echo "FAIL: $2 didn't end well:"; tail -5 "$OUT/$1"; fail=$((fail + 1)); }
}

machine dragon2 4
boot "dragon2, 4 cores"
results pipes.txt pipes.ds
results threads.txt threads.ds
results pixels.txt pixels.ds
results images.txt images.ds
results users.txt users.ds
results ipc.txt ipc.ds
results blazetest.txt blazetest.ds
results dcurses.txt dcurses.ds
results gui.txt gui.ds

# shell.w, lang.w, accounts.w, flash.w and man.w: line by line as their .expected has it
for t in shell lang accounts flash man; do
	"$BIN/dtools" dfs "$OUT/dragon/disk.drd" 2 cat /home/test/$t.txt > "$OUT/$t.txt" 2> /dev/null
	if diff -u "$HERE/$t.expected" "$OUT/$t.txt" > "$OUT/$t.diff"; then
		pass=$((pass + 1))
	else
		echo "FAIL: $t.w's output (- expected, + what came):"; cat "$OUT/$t.diff"; fail=$((fail + 1))
	fi
done

# flash.w cancelled what it staged: the machine's BIOS (the copy here) stays as it is
if [ ! -e "$OUT/dragon/bios.bin.flash" ] && [ ! -e "$OUT/dragon/bios.bin.new" ] && cmp -s "$BIN/dragon/bios.bin" "$OUT/dragon/bios.bin"; then
	pass=$((pass + 1))
else
	echo "FAIL: flash.w left a BIOS staged, or the BIOS changed"; fail=$((fail + 1))
fi

# threads.ds on the cores taking turns, then on a dragon1: then the machine stops
printf 'cd /home/test\n/home/test/threads.drx > /home/test/threads4.txt\n/home/test/threads.drx done\n' > "$OUT/config.w"
dfs put "$OUT/config.w" "$CONFIG"
machine dragon2 4 false
boot "dragon2, 4 cores in turn"
results threads4.txt "threads.ds (cores in turn)"

printf 'cd /home/test\n/home/test/threads.drx > /home/test/threads1.txt\n/home/test/pixels.drx nogpu > /home/test/nogpu.txt\n/home/test/images.drx nohost > /home/test/nohost.txt\n/home/test/threads.drx done\n' > "$OUT/config.w"
dfs put "$OUT/config.w" "$CONFIG"
HOST_CALL=off machine dragon1 1 true '{ "enabled": false }'
boot "dragon1, no GPU"
results threads1.txt "threads.ds (dragon1)"
results nogpu.txt "pixels.ds (no GPU)"
results nohost.txt "images.ds (no dtools service)"

echo "dragonos: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
