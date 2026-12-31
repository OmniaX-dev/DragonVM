#!/bin/bash
# Source packages rebuild the binaries, byte for byte: a repository of every package of the build, with
# its source package (dtools repo add --sources, as update_repo.sh makes it), then each source package
# unpacked and built with its own build: lines and the host's dsc, as arc builds it in DragonOS
# ($ARCH = dragon1). Each result must be the file that the binary package puts in the same place.
# Run after the build (ds_env):  tests/arcane/rebuild.sh   (ARCANE_TEST_BIN=<dir>: the build directory)
cd "$(dirname "$0")"
SOURCES="$(cd ../../extra/ds && pwd)"
BIN="$(cd "${ARCANE_TEST_BIN:-../../bin}" && pwd)"
BUILT="$BIN/ds-out/release"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

descriptions=("$SOURCES"/libs/*/package.txt "$SOURCES"/machine/*/package.txt "$SOURCES"/dragon-os/package.txt "$SOURCES"/docs/*/package.txt "$SOURCES"/fonts/*/package.txt "$SOURCES"/icons/*/package.txt "$SOURCES"/user_programs/*/package.txt)
"$BIN/dtools" repo new "$OUT/repo" --key "$OUT/key.pem" > /dev/null || { echo "FAIL: repo new"; exit 1; }
"$BIN/dtools" repo add "$OUT/repo" "${descriptions[@]}" --from "$BUILT" --sources "$SOURCES" > "$OUT/add.log" 2>&1 || { cat "$OUT/add.log"; echo "FAIL: repo add"; exit 1; }

# Two .dlib files (src/tools/DLIB.hpp) with the same everything, but their sources' paths only from
# extra/ds on.
cat > "$OUT/same_dlib.py" <<'X'
import sys
def read(path):
    data = open(path, "rb").read()
    pos = 4
    def u32():
        nonlocal pos
        pos += 4
        return int.from_bytes(data[pos - 4:pos], "big")
    def raw():
        nonlocal pos
        n = u32()
        pos += n
        return data[pos - n:pos]
    image = raw()
    relocations = [u32() for _ in range(u32())]
    imports = [(u32(), raw()) for _ in range(u32())]
    exports = [(raw(), u32()) for _ in range(u32())]
    init = u32()
    dependencies = [raw() for _ in range(u32())]
    interface = raw()
    lines = []
    for _ in range(u32()):
        line, file, source_line, column = u32(), raw().decode(), u32(), u32()
        lines.append((line, file.split("extra/ds/", 1)[-1], source_line, column))
    return (image, relocations, imports, exports, init, dependencies, interface, lines, data[pos:])
a, b = read(sys.argv[1]), read(sys.argv[2])
names = ["image", "relocations", "imports", "exports", "init", "dependencies", "interface", "lines", "the rest"]
different = [n for n, x, y in zip(names, a, b) if x != y]
print("different: " + ", ".join(different) if different else "the same")
sys.exit(1 if different else 0)
X

# One package: its sources built in $OUT/<name>/src, its binary in $OUT/<name>/bin. Prints "ok <name>"
# or what was wrong.
rebuild() {
	local source="$1" name dir binary from to line
	name="$(basename "$(dirname "$source")")"
	dir="$OUT/$name"
	binary="$(ls "$(dirname "$source")"/*.dvm32.arc "$(dirname "$source")"/*.dragon2.arc 2> /dev/null | head -1)"
	mkdir -p "$dir"
	"$BIN/dtools" repo extract "$source" "$dir/src" > /dev/null || { echo "FAIL $name: extract"; return; }
	"$BIN/dtools" repo extract "$binary" "$dir/bin" > /dev/null || { echo "FAIL $name: extract the binary"; return; }
	"$BIN/dtools" repo show "$source" > "$dir/manifest"
	local build_dir
	build_dir="$(sed -n 's/^build-dir: //p' "$dir/manifest")"
	while IFS= read -r line; do
		line="${line//\$ARCH/dragon1}"
		read -ra words <<< "$line"
		[ "${words[0]}" = dsc ] || { echo "FAIL $name: build: only dsc is known here: $line"; return; }
		(cd "$dir/src/$build_dir" && "$BIN/dsc" "${words[@]:1}" -L "$BUILT/lib") > "$dir/build.log" 2>&1 || { echo "FAIL $name: $line"; head -5 "$dir/build.log"; return; }
	done < <(sed -n 's/^build: //p' "$dir/manifest")
	local bad=0
	while IFS= read -r line; do
		from="${line%% -> *}"; to="${line#* -> }"
		if [[ "$from" == *.dlib ]]; then
			# (A .dlib names its sources from where it was written, for the editor: the build's from
			# bin/ds-out/release/lib. Everything else must be the same.)
			python3 "$OUT/same_dlib.py" "$dir/src/$build_dir/$from" "$dir/bin$to" > "$dir/diff.log" 2>&1 \
				|| { echo "FAIL $name: $from isn't $to of the binary package"; head -3 "$dir/diff.log"; bad=1; }
		elif ! diff -rq "$dir/src/$build_dir/$from" "$dir/bin$to" > "$dir/diff.log" 2>&1; then
			echo "FAIL $name: $from isn't $to of the binary package"; head -3 "$dir/diff.log"; bad=1
		fi
	done < <(sed -n 's/^result: //p' "$dir/manifest")
	[ $bad = 0 ] && echo "ok $name"
}
export -f rebuild
export OUT BIN BUILT

# (Each one by itself: as many at once as there are CPUs.)
ls "$OUT"/repo/packages/*/*.src.arc | xargs -P "$(nproc)" -I{} bash -c 'rebuild "$@"' _ {} > "$OUT/results"
grep -v '^ok ' "$OUT/results"
pass=$(grep -c '^ok ' "$OUT/results")
fail=$(grep -c '^FAIL ' "$OUT/results")
echo "$pass rebuilt the same, $fail failed"
[ "$fail" = 0 ]
