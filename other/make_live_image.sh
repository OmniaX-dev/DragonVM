#!/usr/bin/env bash
# make_live_image.sh
#
# Makes DragonOS's live image: a disk that starts the system by itself, from a read-only file, to try it
# out or to install it on another disk. It has what the sources here compile to: the boot loader, the
# kernel, the libraries and all user programs, and nothing of the test machine's disk.
#
# Usage: other/make_live_image.sh [--no-build] [output]
#   --no-build   uses what is already compiled in bin/ds-out/release
#   output       default: bin/dragonos-live.drd
# Normally run by ./build live. (Not while the test machine is running: compiling also updates its disk.)
#
# How it differs from an installed system: /home is in the memory (a line in /etc/fstab), and the rest
# can't be changed, because the file is write-protected. See other/info/dragon.html#os-live
#
# Must stay compatible with bash 3.2 (macOS's /bin/bash).

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${DRAGON_BIN:-$REPO_ROOT/bin}"			# (another build folder: for tests)
BUILT="$BIN/ds-out/release"
DTOOLS="$BIN/dtools"
PROGRAMS="$REPO_ROOT/extra/ds/user_programs"

die() { printf '\033[1;31merror: %s\033[0m\n' "$*" >&2; exit 1; }

BUILD=1
OUTPUT=""
for arg in "$@"; do
	case "$arg" in
		--no-build) BUILD=0 ;;
		-*) die "unknown option '$arg'" ;;
		*)
			[[ -z "$OUTPUT" ]] || die "more than one output given"
			OUTPUT="$arg"
			;;
	esac
done
OUTPUT="${OUTPUT:-$BIN/dragonos-live.drd}"


# ---- 1. Compile what changed ----------------------------------------------------------------------

if [[ $BUILD == 1 ]]; then
	[[ -f "$BIN/CMakeCache.txt" ]] || die "nothing is configured in bin/ yet: run ./build release first"
	JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu)"
	cmake --build "$BIN" --target ds_env -j "$JOBS"
fi
[[ -x "$DTOOLS" || -x "$DTOOLS.exe" ]] || die "$DTOOLS is missing: run ./build release first"
[[ -f "$BUILT/dragon-os.bin" ]] || die "DragonOS isn't compiled yet: leave out --no-build"


# ---- 2. The system's files, as they will be on the image ------------------------------------------

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
ROOT="$WORK/root"
mkdir -p "$ROOT"/{boot,bin,lib,etc,home} "$ROOT"/mnt/{host,disk}

cp "$BUILT/programs/dinit.drx" "$ROOT/boot/dinit"
cp "$BUILT/lib/libcore.drl" "$BUILT/lib/libstd.drl" "$ROOT/lib/"
# (The folders in the sources, not all of ds-out: it may still have programs that were deleted.)
for main in "$PROGRAMS"/*/main.ds; do
	name="$(basename "$(dirname "$main")")"
	[[ "$name" == dinit ]] || cp "$BUILT/programs/$name.drx" "$ROOT/bin/$name"
done
cat > "$ROOT/etc/fstab" <<'END'
# What is mounted at every start: source, directory, options (ro: read only)
# This system runs from a read-only disk, so /home is in the memory: what is in it is gone when the
# machine is closed.
ram /home
END
cat > "$ROOT/etc/welcome" <<'END'
This is DragonOS's live system: nothing you do here is kept when the machine is closed.
To put DragonOS on a disk, type: install

END


# ---- 3. The image ---------------------------------------------------------------------------------

# dtools says something for every step: only shown if one fails.
disk() { "$DTOOLS" "$@" > "$WORK/log" 2>&1 || { cat "$WORK/log" >&2; die "dtools $1 ${2:-} failed"; }; }

IMAGE="$WORK/live.drd"
MIB=1048576
BOOT_SIZE=$MIB
# The system: its files, a quarter more for the file system's own needs, in whole MiB.
BYTES=$(cat "$BUILT/dragon-os.bin" $(find "$ROOT" -type f) | wc -c)
SYSTEM_SIZE=$(( ((BYTES + BYTES / 4) / MIB + 1) * MIB ))

disk new-vdisk "$IMAGE" $((4096 + BOOT_SIZE + SYSTEM_SIZE))
disk new-dpt "$IMAGE" -p $BOOT_SIZE -l "DragonOS Live Boot" -f init -p $SYSTEM_SIZE -l "DragonOS Live" -f boot
disk dfs "$IMAGE" 1 mkfs --label "Live Boot"
disk dfs "$IMAGE" 1 mkdir /init
disk dfs "$IMAGE" 1 put "$BUILT/drake.bin" /init/boot.img
disk dfs "$IMAGE" 2 mkfs --label "DragonOS Live"
for dir in boot bin lib etc home mnt; do
	disk dfs "$IMAGE" 2 put -r "$ROOT/$dir" "/$dir"
done
disk dfs "$IMAGE" 2 install-kernel "$BUILT/dragon-os.bin"
disk dfs "$IMAGE" 1 fsck
disk dfs "$IMAGE" 2 fsck

# In place only now that it is complete. (Write-protected: machines then use it as a read-only disk.)
chmod 444 "$IMAGE"
mkdir -p "$(dirname "$OUTPUT")"
mv -f "$IMAGE" "$OUTPUT"
echo "$OUTPUT ($(( (4096 + BOOT_SIZE + SYSTEM_SIZE) / 1024 )) KiB)"
