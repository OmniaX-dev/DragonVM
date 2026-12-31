#!/usr/bin/env bash
# make_live_image.sh
#
# Makes DragonOS's live image: a disk that starts the system by itself, from a read-only file, to try it
# out or to install it on another disk. It has what the sources here compile to: the boot loader, the
# kernel, the libraries and the programs, as listed in other/live_image_packages.txt, and nothing of the
# test machine's disk.
#
# Usage: other/make_live_image.sh [--no-build] [output]
#   --no-build   uses what is already compiled in bin/ds-out/release
#   output       default: bin/dragonos-live-<kernel version>-<date>-<time>.drd, and bin/dragonos-live.drd
#                becomes a link to it, for machines that use the newest one
# Normally run by ./build live. (Not while the test machine is running: compiling also updates its disk.)
#
# How it differs from an installed system: /home and /root (root's home) are in the memory (lines in
# /etc/fstab), and the rest can't be changed, because the file is write-protected. It has no users but root,
# whom login logs in at the start (the kernel package's /etc/login.cfg). See other/info/dragon.html#os-live
#
# Must stay compatible with bash 3.2 (macOS's /bin/bash).

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${DRAGON_BIN:-$REPO_ROOT/bin}"			# (another build folder: for tests)
BUILT="$BIN/ds-out/release"
DTOOLS="$BIN/dtools"
PROGRAMS="$REPO_ROOT/extra/ds/user_programs"
LIST="${LIVE_PACKAGES:-$REPO_ROOT/other/live_image_packages.txt}"		# (another list: for tests)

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


# ---- 1. Compile what changed ----------------------------------------------------------------------

if [[ $BUILD == 1 ]]; then
	[[ -f "$BIN/CMakeCache.txt" ]] || die "nothing is configured in bin/ yet: run ./build release first"
	JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu)"
	cmake --build "$BIN" --target ds_env -j "$JOBS"
fi
[[ -x "$DTOOLS" || -x "$DTOOLS.exe" ]] || die "$DTOOLS is missing: run ./build release first"
[[ -f "$BUILT/kernel/kernels/default" ]] || die "DragonOS isn't compiled yet: leave out --no-build"
# (The compiled kernel's: with --no-build, the one in the sources may be newer.)
VERSION="$(cat "$BUILT/kernel/kernels/default")"
LATEST=""
if [[ -z "$OUTPUT" ]]; then
	OUTPUT="$BIN/dragonos-live-$VERSION-$(date +%Y%m%d-%H%M%S).drd"
	LATEST="$BIN/dragonos-live.drd"
fi


# ---- 2. The system's files, as they will be on the image ------------------------------------------

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
ROOT="$WORK/root"
mkdir -p "$ROOT"/{boot,bin,lib,etc,home,root} "$ROOT"/mnt/{host,disk}

# The libraries, the kernel and the programs, as packages: arc then knows what is installed (/arc/installed).
# Which ones: the names in the list.
[[ -f "$LIST" ]] || die "$LIST is missing"
NAMES=" $(sed 's/#.*//' "$LIST" | tr -s ' \t\r\n' ' ') "
field() { sed -n "s/^$1:[[:space:]]*//p" "$2" | tr -d '\r'; }
PACKAGES=()
FOUND=" "
for description in "$REPO_ROOT"/extra/ds/libs/*/package.txt "$REPO_ROOT"/extra/ds/machine/*/package.txt "$REPO_ROOT"/extra/ds/dragon-os/package.txt "$REPO_ROOT"/extra/ds/docs/*/package.txt "$REPO_ROOT"/extra/ds/fonts/*/package.txt "$REPO_ROOT"/extra/ds/icons/*/package.txt "$PROGRAMS"/*/package.txt; do
	name="$(field package "$description")"
	[[ "$NAMES" == *" $name "* ]] || continue
	PACKAGES+=("$description")
	FOUND+="$name "
	# ("libcore, kernel >= 0.5": the names are the first words.)
	for needed in $(field depends "$description" | tr ',' '\n' | awk '{ print $1 }'); do
		[[ "$NAMES" == *" $needed "* ]] || die "$LIST: $name depends on $needed, which isn't in the list"
	done
done
for name in $NAMES; do
	[[ "$FOUND" == *" $name "* ]] || die "$LIST: there is no package '$name' in extra/ds"
done
for name in kernel drake dinit wingsh; do
	[[ "$FOUND" == *" $name "* ]] || die "$LIST: the system doesn't start without $name"
done
"$DTOOLS" repo unpack "$ROOT" "${PACKAGES[@]}" --from "$BUILT" > "$WORK/log" || { cat "$WORK/log" >&2; die "packing failed"; }
# The repository that arc knows from the start (install copies it to the new system).
cp "$PROGRAMS/arc/repos.txt" "$ROOT/arc/repos"
cat > "$ROOT/etc/fstab" <<'END'
# What is mounted at every start: source, directory, options (ro: read only)
# This system runs from a read-only disk, so /home and root's /root are in the memory: what is in them is
# gone when the machine is closed.
ram /home
ram /root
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
BYTES=$(cat $(find "$ROOT" -type f) | wc -c)
SYSTEM_SIZE=$(( ((BYTES + BYTES / 4) / MIB + 1) * MIB ))

disk new-vdisk "$IMAGE" $((4096 + BOOT_SIZE + SYSTEM_SIZE))
disk new-dpt "$IMAGE" -p $BOOT_SIZE -l "DragonOS Live Boot" -f init -p $SYSTEM_SIZE -l "DragonOS Live" -f boot
disk dfs "$IMAGE" 1 mkfs --label "Live Boot"
disk dfs "$IMAGE" 2 mkfs --label "DragonOS Live"
for dir in $(ls "$ROOT"); do		# (all there is: a package can bring a folder of its own, like /share)
	disk dfs "$IMAGE" 2 put -r "$ROOT/$dir" "/$dir"
done
# The BIOS starts the Drake of partition 2 (the package drake put it in /boot/drake), named by the partition's
# uid. Without a menu.cfg Drake finds the systems on the disks by itself.
SYSTEM_UID="$("$DTOOLS" part-uid "$IMAGE" 2)"
printf '# The boot loaders the BIOS can start: @loader [ "name", the partition'"'"'s uid, the path of a DRX on it ]\n@loader [ "DragonOS Live", %s, /boot/drake/drake.drx ]\n' "$SYSTEM_UID" > "$WORK/boot.cfg"
# The modes that packages give their files ("mode: /bin/sudo 4755": setuid root), as arc would.
for description in "${PACKAGES[@]}"; do
	field mode "$description" | while read -r path mode; do
		disk dfs "$IMAGE" 2 chmod "$mode" "$path"
	done
done
disk dfs "$IMAGE" 1 mkdir /init
disk dfs "$IMAGE" 1 put "$WORK/boot.cfg" /init/boot.cfg
disk dfs "$IMAGE" 1 fsck
disk dfs "$IMAGE" 2 fsck

# In place only now that it is complete. (Write-protected: machines then use it as a read-only disk.)
chmod 444 "$IMAGE"
mkdir -p "$(dirname "$OUTPUT")"
mv -f "$IMAGE" "$OUTPUT"
if [[ -n "$LATEST" ]]; then
	# (Only the name: the link still works when the folder is moved. A copy where there are no links.)
	ln -sf "$(basename "$OUTPUT")" "$LATEST" 2> /dev/null || cp -f "$OUTPUT" "$LATEST"
fi
echo "$OUTPUT ($(( (4096 + BOOT_SIZE + SYSTEM_SIZE) / 1024 )) KiB)"
