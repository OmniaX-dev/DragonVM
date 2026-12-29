#!/bin/bash
# dtools repo (src/tools/ToolsRepo.cpp, Arcane.cpp): a repository made, changed and broken in every
# way, and one read by a guest program through the network card (read_repo.ds). Run from anywhere:
# tests/arcane/run_tests.sh   (ARCANE_TEST_BIN=<dir>: the build directory, if it isn't bin.)
cd "$(dirname "$0")"
HERE="$PWD"
BIN="$(cd "${ARCANE_TEST_BIN:-../../bin}" && pwd)"
CONFIG="$BIN/config/testMachine.dvm"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
cd "$OUT"
pass=0; fail=0
ok() { pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }

# t <name> <exit code> <expected text> <dtools repo arguments ...>
t() {
	local name="$1" code="$2" text="$3" log got; shift 3
	log="$("$BIN/dtools" repo "$@" 2>&1)"; got=$?
	if [ $got -eq "$code" ] && grep -qF -- "$text" <<< "$log"; then ok; else bad "$name: exit $got, expected $code and: $text"; echo "$log" | head -8; fi
}
# d <name> <expected error> <a description>: one that must be refused
d() { printf '%s\n' "$3" > bad.txt; t "$1" 30 "$2" add repo bad.txt --key key.pem; }
field() { sed -n "/^package: $1\$/,/^\$/p" repo/arc/index | sed -n "s/^$2: //p"; }

# What to pack: a library, a program that uses it, and some files.
LIBS="$BIN/ds/libs/libcore/lib"
printf 'sub add(var a: i32, var b: i32) -> i32 { return a + b; }\n' > adder.ds
printf '#import("adder")\nsub main() -> i32 { return add(2, 3); }\n' > hello.ds
"$BIN/dsc" --lib --shared adder.ds -o adder.dlib -O > dsc.log 2>&1 && "$BIN/dsc" hello.ds -o hello.drx --dynamic -O -L . >> dsc.log 2>&1 || { cat dsc.log; echo "FAIL: dsc"; exit 1; }
mkdir -p data/sub data/.git; echo one > data/b.txt; echo two > data/sub/a.txt; echo no > data/.git/x; printf '' > data/empty
cat > adder.txt <<'X'
# a comment
package: adder
version: 1.0.0-1
summary: Adds numbers
install: adder.drl -> /lib/

package: basics
kind: group
summary: What everyone needs
members: hello, adder
X
cat > hello.txt <<'X'
package: hello
version: 1.2.0-1
summary: Says hello: twice
depends: adder >= 1.0, adder < 2
install: hello.drx -> /bin/hello
install: data -> /share/hello

package: hello
version: 1.2.0-1
kind: source
summary: Says hello: twice
build-depends: adder
build: dsc hello.ds -o hello.drx --dynamic -O
result: hello.drx -> /bin/hello
install: hello.ds -> src/hello.ds
X

# A new repository
t "no arguments" 29 "repo <command>"
t "unknown command" 30 "unknown command" make repo
t "new without a key" 30 "needs --key" new repo
t "new, the key inside" 30 "can't be in the repository's folder" new repo --key repo/arc/key.pem
[ -e repo ] && bad "something was written" || ok
t "new" 0 "Signed." new repo --key key.pem --name "Test packages"
[ "$(stat -c %a key.pem)" = 600 ] && ok || bad "the key's permissions"
t "new again" 30 "already is a repository" new repo --key key.pem
t "a second one, the same key" 0 "Signed." new other --key key.pem
t "not a repository" 30 "isn't a repository" check nowhere
t "check the new one" 0 "The repository is good." check repo

# Adding
t "add a program before its library" 0 "which isn't in this repository" add repo hello.txt
t "check: not signed" 30 "arc/index.sig isn't the signature" check repo
t "add the library and a group" 0 "Added basics (group)" add repo adder.txt --key key.pem
t "check" 0 "The repository is good." check repo
t "check: entries" 0 "4 entries" check repo
t "the same again" 0 "Added hello 1.2.0-1" add repo hello.txt --key key.pem
[ "$(sed -n 1p repo/arc/index)" = "arcane-index 1" ] && grep -q '^name: Test packages$' repo/arc/index && grep -q '^serial: 4$' repo/arc/index && ok || bad "the index's start"
[ "$(stat -c %s repo/arc/key.pub repo/arc/index.sig | tr '\n' ' ')" = "32 64 " ] && ok || bad "the key and the signature"
[ -n "$(field adder provides)" ] && [ "$(field hello abi | head -1)" = "$(field adder provides)" ] && ok || bad "abi and provides: $(field hello abi) / $(field adder provides)"
F=repo/packages/hello/hello-1.2.0-1.dvm32.arc
[ "$(field hello sha256 | head -1)" = "$(sha256sum $F | cut -d' ' -f1)" ] && [ "$(field hello size | head -1)" = "$(stat -c %s $F)" ] && ok || bad "size and sha256"
t "show" 0 "0755 " show $F
t "show: a folder's files" 0 "/share/hello/sub/a.txt" show $F
t "show: the source" 0 "src/hello.ds" show repo/packages/hello/hello-1.2.0-1.src.arc
"$BIN/dtools" repo show $F | grep -q '\.git' && bad ".git was packed" || ok

# Published versions don't change; a new build is another one
echo changed > data/b.txt
t "changed, the same version" 30 "is already published" add repo hello.txt --key key.pem
sed 's/1\.2\.0-1/1.2.0-2/' hello.txt > hello2.txt
t "a new build" 0 "hello-1.2.0-2.dvm32.arc" add repo hello2.txt --key key.pem
sed 's/1\.2\.0-1/1.10.0-1/' hello.txt > hello3.txt
t "a new version" 0 "Added hello 1.10.0-1 (source)" add repo hello3.txt --key key.pem
[ "$(field hello version | uniq | tr '\n' ' ')" = "1.2.0-1 1.2.0-2 1.10.0-1 " ] && ok || bad "the versions' order"
# A command after the install, and a setting outside /etc: in the index, as they were written
printf 'package: hook\nversion: 1.0.0-1\nsummary: H\ndepends: adder\nafter: hello -q\nconfig: /share/hook/a.cfg, /share/hook/b.cfg\ninstall: hello.drx -> /bin/hook\n' > hook.txt
t "after and config" 0 "Added hook 1.0.0-1" add repo hook.txt --key key.pem
[ "$(field hook after)" = "hello -q" ] && [ "$(field hook config)" = "/share/hook/a.cfg, /share/hook/b.cfg" ] && ok || bad "after and config in the index"
# A build for the dragon2 CPU beside the one for any CPU (dvm32): the same version, two files
sed 's/^summary: H$/summary: H\narch: dragon2/' hook.txt > hook2.txt
t "arch: dragon2" 0 "hook-1.0.0-1.dragon2.arc" add repo hook2.txt --key key.pem
[ "$(field hook arch | tr '\n' ' ')" = "dragon2 dvm32 " ] && [ -e repo/packages/hook/hook-1.0.0-1.dvm32.arc ] && [ -e repo/packages/hook/hook-1.0.0-1.dragon2.arc ] && ok || bad "the two builds: $(field hook arch | tr '\n' ' ')"
sed 's/^summary: H$/summary: H2/' hook2.txt > hook3.txt
t "arch: dragon2, changed" 30 "is already published" add repo hook3.txt --key key.pem
t "check: two arches" 0 "The repository is good." check repo
# mode: a file's permissions (setuid root), in the binary package's .arc and in a source package's index entry
printf 'package: suid\nversion: 1.0.0-1\nsummary: S\ninstall: hello.drx -> /bin/suid\nmode: /bin/suid 4755\n' > suid.txt
t "mode: setuid" 0 "Added suid 1.0.0-1" add repo suid.txt --key key.pem
t "mode: in the .arc" 0 "4755 " show repo/packages/suid/suid-1.0.0-1.dvm32.arc
printf 'package: suid\nversion: 1.0.1-1\nkind: source\nsummary: S\nbuild: dsc hello.ds -o x.drx\nresult: x.drx -> /bin/suid\nmode: /bin/suid 4755\ninstall: hello.ds\n' > suid-src.txt
t "mode: a source package" 0 "Added suid 1.0.1-1 (source)" add repo suid-src.txt --key key.pem
[ "$(field suid mode)" = "/bin/suid 4755" ] && ok || bad "mode in the source package's entry: $(field suid mode)"

# Descriptions that are wrong
P=$'package: x\nversion: 1.0.0-1\nsummary: X\n'
d "a name" "isn't a valid name" $'package: Bad Name\nversion: 1.0.0-1\nsummary: X\ninstall: hello.drx -> /bin/x'
d "a name that is a path" "isn't a valid name" $'package: ../x\nversion: 1.0.0-1\nsummary: X\ninstall: hello.drx -> /bin/x'
d "a version" "must be major.minor.patch-build" $'package: x\nversion: 1.0\nsummary: X\ninstall: hello.drx -> /bin/x'
d "a version with a 0" "must be major.minor.patch-build" $'package: x\nversion: 1.00.0-1\nsummary: X\ninstall: hello.drx -> /bin/x'
d "no summary" "summary: is missing" $'package: x\nversion: 1.0.0-1\ninstall: hello.drx -> /bin/x'
d "nothing to install" "install: is missing" "$P"
d "an unknown field" "line 4: sumary: unknown field" "${P}sumary: Y"
d "a field twice" "is written twice" "${P}summary: Y"
d "not a field" 'line 4: expected "name: value"' "${P}hello"
d "not ASCII" "only plain ASCII" $'package: x\nsummary: caf\xc3\xa9'
d "a dependency" "depends: 'a => 1' must be" "${P}depends: a => 1"$'\ninstall: hello.drx -> /bin/x'
d "no target" "must be as" "${P}install: hello.drx"
d "a relative target" "must start with '/'" "${P}install: hello.drx -> bin/x"
d "out of the root" '".."' "${P}install: hello.drx -> /bin/../../x"
d "Arcane's files" "packages can't put files in /arc" "${P}install: hello.drx -> /arc/repos"
d "a target twice" "is written twice" "${P}install: hello.drx -> /bin/x"$'\ninstall: hello.ds -> /bin/x'
d "a missing file" "unable to read" "${P}install: nothing -> /bin/x"
d "a mode for no file" "the package has no /bin/y" "${P}install: hello.drx -> /bin/x"$'\nmode: /bin/y 4755'
d "a mode that isn't octal" "must be as \"/bin/sudo 4755\"" "${P}install: hello.drx -> /bin/x"$'\nmode: /bin/x 4759'
d "a mode without a path" "must be as \"/bin/sudo 4755\"" "${P}install: hello.drx -> /bin/x"$'\nmode: 4755'
d "a mode too big" "must be as \"/bin/sudo 4755\"" "${P}install: hello.drx -> /bin/x"$'\nmode: /bin/x 17777'
S="${P}kind: source"$'\nbuild: dsc hello.ds -o x.drx\nresult: x.drx -> /bin/x\n'
d "an absolute source" "don't start with '/'" "${S}install: hello.ds -> /hello.ds"
d "a source package without build" "build: is missing" "${P}kind: source"$'\nresult: x.drx -> /bin/x\ninstall: hello.ds'
d "a source package without result" "result: is missing" "${P}kind: source"$'\nbuild: dsc hello.ds\ninstall: hello.ds'
d "a result without its place" "must be as \"snake.drx -> /bin/snake\"" "${S}result: y.drx"$'\ninstall: hello.ds'
d "a result to a relative place" "must start with '/'" "${S}result: y.drx -> bin/y"$'\ninstall: hello.ds'
d "an option" "option: 'Wrap yes' must be as" "${S}option: Wrap yes"$'\ninstall: hello.ds'
d "an option twice" "option: wrap is written twice" "${S}option: wrap off A"$'\noption: wrap on B\ninstall: hello.ds'
d "an optional without its option" "optional: midi isn't one of the options" "${S}optional: adder for midi"$'\ninstall: hello.ds'
d "an optional without for" "must be as \"libmidi >= 0.2 for midi\"" "${S}option: midi off M"$'\noptional: adder\ninstall: hello.ds'
d "option in a binary" "option: isn't for a binary package" "${P}option: wrap off W"$'\ninstall: hello.drx -> /bin/x'
d "source: yes" "source: can only be no" "${P}source: yes"$'\ninstall: hello.drx -> /bin/x'
d "linking: dynamic" "linking: can only be static" "${P}linking: dynamic"$'\ninstall: hello.drx -> /bin/x'
d "\$SOURCES without its )" "\$SOURCES( without its )" "${P}kind: source"$'\nbuild: dsc --lib $SOURCES(src\nresult: x.dlib -> /lib/x.dlib\ninstall: hello.ds'
d "build in a binary" "build: isn't for a binary package" "${P}build: make"$'\ninstall: hello.drx -> /bin/x'
d "a group with a version" "version: isn't for a group" "${P}kind: group"$'\nmembers: hello'
d "after in a group" "after: isn't for a group" $'package: x\nkind: group\nsummary: X\nmembers: hello\nafter: drake -u'
d "a setting that isn't a path" "config: 'x.cfg' must be a path" "${P}config: x.cfg"$'\ninstall: hello.drx -> /bin/x'
d "an unknown arch" "arch: must be dvm32 (any dragon CPU) or dragon2" "${P}arch: x86"$'\ninstall: hello.drx -> /bin/x'
d "arch in a source package" "arch: isn't for a source package" "${S}arch: dragon2"$'\ninstall: hello.ds -> hello.ds'
d "a group named as a package" "is already the name of a package" $'package: hello\nkind: group\nsummary: X\nmembers: adder'
d "the second one is wrong" "line 6: " "${P}install: hello.drx -> /bin/x"$'\n\npackage: y'
ln -s /etc/passwd data/link
t "a link" 30 "is a link" add repo hello.txt
rm data/link
[ -e repo/packages/x ] && bad "a refused package was written" || ok
t "still good" 0 "The repository is good." check repo

# Keys
"$BIN/dtools" repo new third --key key2.pem > /dev/null
t "another key" 30 "this isn't the repository's key" sign repo --key key2.pem
t "not a key" 30 "isn't an Ed25519 private key" sign repo --key hello.txt
cp key.pem repo/key.pem; t "the key in the repository" 30 "move it out" sign repo --key repo/key.pem; rm repo/key.pem

# The guest reads it
mkdir -p web; ln -s "$OUT/repo" web/repo.test
"$BIN/dsc" "$HERE/read_repo.ds" -o read.drx -O -L "$LIBS" -L "$BIN/ds/machine/dragon-sdk/lib" > dsc.log 2>&1 || { cat dsc.log; bad "dsc read_repo.ds"; }
guest() { (cd "$BIN" && ./drun "$CONFIG" "$OUT/read.drx" --net "$OUT/web" --max-cycles 20000000 2>&1); }
log="$(guest)"
grep -q "/bin/hello" <<< "$log" && grep -q "/share/hello/sub/a.txt" <<< "$log" && ok || { bad "the guest reads the repository"; echo "$log" | tail -20; }
cp repo/arc/index index.good
sed -i 's/Says hello/Says jello/' repo/arc/index
grep -q "wrong signature" <<< "$(guest)" && ok || bad "the guest takes a changed index"
t "check: a changed index" 30 "don't say the same" check repo
cp index.good repo/arc/index

# Broken repositories
cp $F arc.good
printf 'X' | dd of=$F bs=1 seek=200 conv=notrunc 2> /dev/null
t "check: a changed file" 30 "isn't the file in the index" check repo
rm $F; t "check: a missing file" 30 "hello-1.2.0-1.dvm32.arc is missing" check repo
cp arc.good $F
echo x > repo/packages/hello/extra
t "check: a file too many" 0 "packages/hello/extra isn't in the index" check repo
head -c 100 arc.good > cut.arc; t "show: cut short" 30 "cut short" show cut.arc
t "show: not one" 30 "isn't a .arc file" show hello.txt
sed -i 's/^arcane-index 1/arcane-index 2/' repo/arc/index; t "another format" 30 "another version of the format" check repo
cp index.good repo/arc/index

# Removing
t "remove what isn't there" 30 "the index has no nothing" remove repo nothing
t "remove a version" 0 "Removed hello 1.2.0-2 (source)" remove repo hello=1.2.0-2 --delete-files --key key.pem
[ -e repo/packages/hello/hello-1.2.0-2.dvm32.arc ] && bad "its file is still there" || ok
t "remove the source" 0 "Removed hello 1.10.0-1 (source)" remove repo hello=1.10.0-1 --source --key key.pem
t "the file stays" 0 "hello-1.10.0-1.src.arc isn't in the index" check repo
t "remove all of it" 0 "Removed hello 1.2.0-1" remove repo hello --key key.pem
t "a group without its member" 0 "basics (group) needs the member hello" check repo

# Source packages made by themselves (--sources: the folder that has all of them, as extra/ds)
mkdir -p src/user_programs/greet src/user_programs/common src/libs/adder/src src/machine/boot
printf '#include(../common/util.ds)\nsub main() -> i32 { return util(); }\n' > src/user_programs/greet/main.ds
printf 'sub util() -> i32 { return 1; }\n' > src/user_programs/common/util.ds
echo hi > src/user_programs/greet/greeting.txt
printf 'package: greet\nversion: 1.0.0-1\nsummary: Greets\ndepends: adder\nconfig: /share/greet/greeting.txt\ninstall: programs/greet.drx -> /bin/greet\ninstall: greet/greeting.txt -> /share/greet/greeting.txt\n' > src/user_programs/greet/package.txt
mkdir -p built/programs built/greet; cp hello.drx built/programs/greet.drx; echo hi > built/greet/greeting.txt
t "a source package by itself" 0 "Added greet 1.0.0-1 (source)" add repo src/user_programs/greet/package.txt --from built --sources src --key key.pem
G=repo/packages/greet/greet-1.0.0-1.src.arc
[ "$(field greet build)" = "dsc user_programs/greet/main.ds -o greet.drx --dynamic -O --arch \$ARCH" ] && ok || bad "the build line: $(field greet build)"
[ "$(field greet result | head -1)" = "greet.drx -> /bin/greet" ] && field greet result | grep -qx "user_programs/greet/greeting.txt -> /share/greet/greeting.txt" && ok || bad "the results: $(field greet result)"
[ "$(field greet build-depends)" = "dsc" ] && [ "$(field greet config | uniq)" = "/share/greet/greeting.txt" ] && ok || bad "build-depends and config of the source package"
t "the sources and what they include" 0 "user_programs/common/util.ds" show $G
t "extract" 0 "" extract $G got
cmp -s got/user_programs/greet/main.ds src/user_programs/greet/main.ds && [ -f got/user_programs/common/util.ds ] && ok || bad "extract: the files"
printf 'package: lonely\nversion: 1.0.0-1\nsummary: L\ninstall: hello.drx -> /bin/lonely\n' > src/user_programs/greet/lonely.txt
t "a binary that can't be a source package" 30 "a source package can't be made from it by itself" add repo src/user_programs/greet/lonely.txt --from . --sources src --key key.pem
printf 'package: lonely\nversion: 1.0.0-1\nsource: no\nsummary: L\ninstall: hello.drx -> /bin/lonely\n' > src/user_programs/greet/lonely.txt
t "source: no" 0 "Added lonely 1.0.0-1" add repo src/user_programs/greet/lonely.txt --from . --sources src --key key.pem
[ -z "$(sed -n '/^package: lonely$/,/^$/p' repo/arc/index | grep '^kind: source')" ] && ok || bad "source: no made one"
t "outside the sources" 30 "" add repo hook.txt --from . --sources src --key key.pem
# A library: built from its src, with --strip-debug, without its lib/
cp adder.ds src/libs/adder/src/adder.ds
printf 'package: adder\nversion: 1.1.0-1\nsummary: Adds numbers\ninstall: lib/adder.drl -> /lib/adder.drl\n' > src/libs/adder/package.txt
mkdir -p built/lib; cp adder.dlib built/lib/adder.drl
t "a library's source package" 0 "Added adder 1.1.0-1 (source)" add repo src/libs/adder/package.txt --from built --sources src --key key.pem
field adder build | grep -qx 'dsc --lib --shared libs/adder/src/adder.ds -o adder.dlib -O --arch dragon1 --strip-debug' && ok || bad "the library's build: $(field adder build)"
# source.txt: what it says, and the rest from package.txt; text:, $VERSION and $RELEASE
printf 'sub main() -> i32 { return 0; }\n' > src/machine/boot/entry.ds
printf 'package: boot\nversion: 2.1.0-3\nsummary: Boots\nafter: drake -u\ninstall: boot.bin -> /boot/boot.bin\n' > src/machine/boot/package.txt
printf 'package: boot\nbuild-depends: dsc\noption: fast on  Faster\noption: midi off  Music\noptional: adder >= 1.0 for midi\ninstall: machine/boot\ntext: version.txt = $RELEASE\nbuild: dsc machine/boot/entry.ds -o boot-$VERSION.bin --raw\nresult: boot-$VERSION.bin -> /boot/boot.bin\nresult: version.txt -> /boot/version\n' > src/machine/boot/source.txt
echo x > built/boot.bin
t "source.txt" 0 "Added boot 2.1.0-3 (source)" add repo src/machine/boot/package.txt --from built --sources src --key key.pem
B=$(sed -n '/^package: boot$/,/^$/p' repo/arc/index | sed -n '/^kind: source$/,/^$/p')
grep -qx "after: drake -u" <<< "$B" && grep -qx "summary: Boots" <<< "$B" && ok || bad "source.txt: what package.txt says"
grep -qx "build: dsc machine/boot/entry.ds -o boot-2.1.0-3.bin --raw" <<< "$B" && grep -qx "result: boot-2.1.0-3.bin -> /boot/boot.bin" <<< "$B" || grep -qx 'build: dsc machine/boot/entry.ds -o boot-$VERSION.bin --raw' <<< "$B" && ok || bad "source.txt: the build line"
grep -qx "option: fast on  Faster" <<< "$B" && grep -qx "optional: adder >= 1.0 for midi" <<< "$B" && ok || bad "source.txt: the options: $B"
"$BIN/dtools" repo extract repo/packages/boot/boot-2.1.0-3.src.arc got2 > /dev/null 2>&1
[ "$(cat got2/version.txt)" = "2.1.0" ] && [ -f got2/machine/boot/source.txt ] && ok || bad "text: and the sources: $(ls -R got2 | head)"
printf 'package: boot\nkind: binary\n' > src/machine/boot/source.txt
t "source.txt of another kind" 30 "" add repo src/machine/boot/package.txt --from built --sources src --key key.pem
t "check: with source packages" 0 "entries" check repo
"$BIN/dtools" repo check repo 2>&1 | grep -q "greet\|adder-1.1\|boot" && bad "check: about the source packages" || ok

# Without a repository: packages as arc leaves them on a disk
t "unpack" 0 "2 packages in root" unpack root hello.txt adder.txt --from .
cmp -s hello.drx root/bin/hello && [ -f root/share/hello/sub/a.txt ] && ok || bad "unpack: the files"
grep -qx "reason: asked" root/arc/installed/hello && grep -qx "path: $(sha256sum hello.drx | cut -d' ' -f1) /bin/hello" root/arc/installed/hello && ok || bad "unpack: what arc knows"
grep -q "^sha256: \|^file: " root/arc/installed/hello && bad "unpack: fields about the .arc" || ok
[ -e root/arc/installed/basics ] && bad "unpack: a group" || ok
printf 'package: other\nversion: 1.0.0-1\nsummary: The same file\ninstall: hello.drx -> /bin/hello\n' > same.txt
t "unpack: a file in two packages" 30 "/bin/hello is in hello and in other" unpack root2 hello.txt same.txt --from .
[ -e root2 ] && bad "unpack: something was written" || ok
t "unpack: nothing to unpack" 30 "too few arguments" unpack root

echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
