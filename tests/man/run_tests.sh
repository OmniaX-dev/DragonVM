#!/bin/bash
# dtools man-check and man-index (src/tools/ToolsMan.cpp): every package's pages as they are, then pages with
# one mistake each, which must be refused with their message. Run from anywhere: tests/man/run_tests.sh
# (MAN_TEST_BIN=<dir>: the build directory, if it isn't bin.)
cd "$(dirname "$0")"
BIN="$(cd "${MAN_TEST_BIN:-../../bin}" && pwd)"
DS="$(cd ../../extra/ds && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
pass=0; fail=0
ok() { pass=$((pass + 1)); }
bad() { echo "FAIL $1"; [ -n "$2" ] && echo "$2" | head -5; fail=$((fail + 1)); }

# Every package's man folder, together: no problems
folders=$(find "$DS" -name package.txt -not -path "*/lib/*" -exec dirname {} \; | while read d; do [ -d "$d/man" ] && echo "$d/man"; done)
log="$("$BIN/dtools" man-check $folders 2>&1)"
if [ $? -eq 0 ] && grep -q "no problems" <<< "$log"; then ok; else bad "the pages: $log" ""; fi

# Each folder's index is the one man-index makes (the build keeps it next to the pages: it's in the package)
for d in $folders; do
	mkdir -p "$OUT/copy" && rm -rf "$OUT/copy/"*
	cp "$d"/*.man "$OUT/copy/"
	name=$(grep -m1 '^package:' "$d/../package.txt" | awk '{print $2}')
	if "$BIN/dtools" man-index "$OUT/copy" --package "$name" > /dev/null 2>&1 && cmp -s "$OUT/copy/index" "$d/index"; then ok; else bad "$d/index isn't what man-index makes (run the build)" ""; fi
done

# man-index to another folder copies the pages too, and writes the index only when it changes
P="$OUT/p/man"; mkdir -p "$P"; printf 'package: demo\nversion: 0.1.0-1\n' > "$OUT/p/package.txt"
page() { cat > "$P/$1"; }
page demo.man <<'END'
name: demo
section: programs
summary: A page for the test
aliases: demo-alias
see: other
---

# Synopsis

synopsis: demo [-x] <file>...

# Options

-x
    The x.

@ demo::thing: A thing
    About it.

## A heading {#here}

[[other#there]], [[#-x]], [[demo::thing|the thing]].

| A | B |
|---|---|
| `a \| b` | c |
| [[demo::thing\|the thing]] | a link with its text, in a cell |
END
page other.man <<'END'
name: other
section: files
summary: Another
---

# There {#there}

[[demo]] and [[demo-alias]].
END
if "$BIN/dtools" man-index "$P" "$OUT/idx" > /dev/null 2>&1 && [ -f "$OUT/idx/demo.man" ] && [ -f "$OUT/idx/other.man" ]; then ok; else bad "man-index to a folder" ""; fi
if grep -qF "$(printf 'e\tdemo::thing\tdemo.man\t')" "$OUT/idx/index" && head -2 "$OUT/idx/index" | grep -qF "$(printf 'p\tdemo\tdemo.man')" && grep -qF "$(printf 'h\tThere\tother.man\tthere')" "$OUT/idx/index"; then ok; else bad "the index's lines" "$(cat "$OUT/idx/index")"; fi
touch -d "2001-01-01" "$OUT/idx/index"
"$BIN/dtools" man-index "$P" "$OUT/idx" > /dev/null 2>&1
if [ "$(stat -c %Y "$OUT/idx/index")" -lt 1000000000 ]; then ok; else bad "the same index was written again" ""; fi
if "$BIN/dtools" man-check "$P" > /dev/null 2>&1; then ok; else bad "the demo pages" "$("$BIN/dtools" man-check "$P" 2>&1)"; fi

# refused <case> <expected message> <the demo page's text instead>
refused() {
	local keep="$(cat "$P/demo.man")"
	printf '%s\n' "$3" > "$P/demo.man"
	local log; log="$("$BIN/dtools" man-check "$P" 2>&1)"; local code=$?
	if [ $code -ne 0 ] && grep -qF -- "$2" <<< "$log"; then ok; else bad "$1: expected \"$2\"" "$log"; fi
	printf '%s\n' "$keep" > "$P/demo.man"
}
H='name: demo
section: programs
summary: S
---'
refused "no header end" "the header doesn't end" "name: demo"
refused "a bad section" "section: one of" "name: demo
section: games
summary: S
---"
refused "no summary" "summary: missing" "name: demo
section: programs
---"
refused "a bad name" "not a name" "name: de mo
section: programs
summary: S
---"
refused "an unknown key" "the header has no" "name: demo
section: programs
summary: S
colour: red
---"
refused "not ASCII" "only ASCII" "$H
caf$(printf '\xc3\xa9')"
refused "an open code span" "doesn't end on its line" "$H
a \`code span"
refused "an open link" "isn't closed on its line" "$H
a [[link"
refused "an empty link" "an empty [[link]]" "$H
a [[]] link"
refused "a link to nothing" "no page or entry \"nowhere\"" "$H
[[nowhere]]"
refused "a link to no anchor" "other has no \"#nothere\"" "$H
[[other#nothere]]"
refused "a see: to nothing" "no page or entry \"nowhere\"" "name: demo
section: programs
summary: S
see: nowhere
---"
refused "a name twice" "is also" "name: other
section: programs
summary: S
---"
refused "an open fence" "doesn't end" "$H
\`\`\`ds
var x: i32;"
refused "a table's cells" "this row has 3 cells, the table's first 2" "$H
| a | b |
|---|---|
| 1 | 2 | 3 |"
refused "a row without its |" "a table's row ends with |" "$H
| a | b |
|---|---|
| 1 | 2"
refused "a synopsis that doesn't pair" "don't pair" "$H
synopsis: demo [-x <file>"
refused "an empty synopsis" "an empty synopsis" "$H
synopsis:"
refused "an option twice" "is described twice" "$H
-x
    One.
-x
    Two."
refused "an anchor twice" "is there twice" "$H
# One {#a}
# Two {#a}"
refused "a heading without a space" "a heading is #, ## or ###" "$H
#Heading"
refused "an entry without a name" "needs a name" "$H
@ : nothing"
refused "a heading of symbols" "without letters or digits" "$H
# ---"

# --cover <library.dlib>: each public name of the library has its page or entry (dtools dlib-interface prints them)
mkdir -p "$OUT/lib"
cat > "$OUT/lib/demo.ds" <<'END'
namespace demo {
	sub thing() -> u32 { return 1; }
	sub other() -> u32 { return 2; }
	namespace __internal { sub inside() -> u32 { return 4; } }
	struct Box {
		var field: u32;
		sub size() -> u32 { return this->field; }
		priv sub hidden() -> u32 { return 3; }
	};
}
END
if "$BIN/dsc" --lib "$OUT/lib/demo.ds" -o "$OUT/lib/demo.dlib" > "$OUT/lib/dsc.log" 2>&1; then ok; else bad "the test library" "$(cat "$OUT/lib/dsc.log")"; fi
iface="$("$BIN/dtools" dlib-interface "$OUT/lib/demo.dlib" 2>&1)"
if grep -q "sub other" <<< "$iface" && grep -q "struct Box" <<< "$iface"; then ok; else bad "dlib-interface" "$iface"; fi
log="$("$BIN/dtools" man-check "$P" --cover "$OUT/lib/demo.dlib" 2>&1)"; code=$?
if [ $code -ne 0 ] && grep -qF "demo.dlib: demo::other has no page or entry" <<< "$log" && grep -qF "demo.dlib: demo::Box::size has no page or entry" <<< "$log" \
	&& grep -qF "demo.dlib: demo::Box has no page or entry" <<< "$log" && ! grep -q "hidden\|inside\|field\|demo::thing " <<< "$log"; then ok; else bad "--cover: what has no entry" "$log"; fi
cat >> "$P/demo.man" <<'END'

@ demo::other: Another
@ demo::Box: A box
@ demo::Box::size: Its size
END
log="$("$BIN/dtools" man-check "$P" --cover "$OUT/lib/demo.dlib" 2>&1)"
if [ $? -eq 0 ] && grep -q "no problems" <<< "$log"; then ok; else bad "--cover with every entry" "$log"; fi
if ! "$BIN/dtools" man-check "$P" --cover "$OUT/lib/none.dlib" > /dev/null 2>&1; then ok; else bad "--cover of a library that isn't there" ""; fi

rm "$P/../package.txt"
if "$BIN/dtools" man-check "$P" 2>&1 | grep -qF "no package.txt next to it"; then ok; else bad "no package.txt" ""; fi

echo "man: $pass passed, $fail failed"
[ $fail -eq 0 ]
