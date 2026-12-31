#!/bin/bash
#
# Publishes DragonOS's packages: compiles the libraries and the user programs, packs them into an
# Arcane repository on this computer, and deploys it to Cloudflare (wrangler.jsonc says where).
#
#   ./update_repo.sh               everything
#   ./update_repo.sh --local       stops before the deploy, to look at the result first
#   ./update_repo.sh --no-build    packs what is already compiled in bin/ds-out/release
#   ./update_repo.sh --new         starts an empty repository, if there is none (see step 2)
#
# (Not while a VM is running: compiling also updates bin/dragon/disk.drd, its disk.)
#
# To publish a change: raise "version:" in the package.txt next to the source, then run this.
# The repository's format: other/info/dragon.html#arc-repo
#
# On a new computer, the first time:
#   ./build release                sets up bin/
#   wrangler login                 logs in to Cloudflare
#   the private key                a copy of it, where KEY (below) says
# The repository itself comes from the website.

# Stop at the first command that fails (-e), also inside a pipe (pipefail), and when a variable
# that doesn't exist is used (-u). So nothing is uploaded unless every step before it worked.
set -euo pipefail


# ---- Settings -------------------------------------------------------------------------------------

# The folder this script is in, so that it can be started from anywhere.
PROJ_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Where everybody gets the packages from: the "pattern" in wrangler.jsonc, which is what really decides
# it. Here it's only for reading what is published now.
# (${X:-value}: the environment variable X, or the value when X isn't set.)
URL="${ARC_URL:-https://repo.dragonvm.org}"

# The repository that a new DragonOS knows from the start, with its key.
DEFAULT_REPOS="$PROJ_DIR/extra/ds/user_programs/arc/repos.txt"

# The repository on this computer, the folder that wrangler.jsonc deploys. This is the original, and
# the website is a copy of it. The index also lists the older versions, so it isn't made again each
# time. It isn't in bin/ because "./build release" deletes that.
REPO="$PROJ_DIR/dragon-repo"

# The private key that signs the index. Whoever has it can publish packages as you, and without it
# you can't update the repository anymore (arc only trusts the key it knows): KEEP A COPY of it.
# It is never uploaded.
KEY="${ARC_KEY:-$HOME/.config/arcane/dragon-repo.pem}"

# The user programs that don't become packages. (None: dinit is one too, so that arc can update it.)
SKIP=""

# The compiled files. "release" is what ds_env makes; the debug builds have their own folders, so
# they can't end up in a package by mistake.
BUILT="$PROJ_DIR/bin/ds-out/release"
DTOOLS="$PROJ_DIR/bin/dtools"


# ---- Helpers --------------------------------------------------------------------------------------

step() { printf '\n\033[0;32m%s\033[0m\n' "$*"; }
die() { printf '\033[0;31m%s\033[0m\n' "$*" >&2; exit 1; }

BUILD=yes
DEPLOY=yes
NEW=no
for option in "$@"; do
	case "$option" in
		--no-build) BUILD=no ;;
		--local) DEPLOY=no ;;
		--new) NEW=yes ;;
		*) die "Unknown option $option (there are --local, --no-build and --new)" ;;
	esac
done
# (Better now than after all the work.)
[[ $DEPLOY == no ]] || command -v wrangler > /dev/null || die "wrangler isn't installed: use --local, or install it"

# download <path> <file>: something that is published. False when it isn't there, or nobody answers.
# (-f: an error page isn't taken for the file. -s -S: no progress bar, but errors are shown.)
download() { curl -fsS --retry 2 --max-time 60 --create-dirs -o "$2" "$URL/$1"; }
# The number that goes up with each change of the index, or 0 without an index.
serial_of() { local n; n="$(sed -n '/^$/q; s/^serial: //p' "$1" 2> /dev/null || true)"; echo "${n:-0}"; }

# Everything temporary goes here. trap ... EXIT: deleted when the script ends, however it ends.
TEMP="$(mktemp -d)"
trap 'rm -rf "$TEMP"' EXIT


# ---- 1. Compile -----------------------------------------------------------------------------------

# ds_env is the target "./build run" uses too: it compiles only what changed. Not ./build itself,
# because that also starts update_remote.sh.
if [[ $BUILD == yes ]]; then
	step "Compiling..."
	[[ -f "$PROJ_DIR/bin/CMakeCache.txt" ]] || die "bin/ isn't set up yet: run ./build release first"
	# (The number of processors: nproc on Linux, sysctl on macOS.)
	JOBS="$(nproc 2> /dev/null || sysctl -n hw.ncpu)"
	cmake --build "$PROJ_DIR/bin" --target ds_env -j "$JOBS"
fi
[[ -x "$DTOOLS" ]] || die "$DTOOLS is missing: run ./build first"


# ---- 2. The repository on this computer -----------------------------------------------------------

# Missing here (a new computer, or a deleted folder)? Then it comes back from the website. Starting an
# empty one by mistake would lose the older versions, and its serial would start from 1 again: to arc,
# that looks like somebody is passing off an old index as the current one. So that only happens with
# --new, and only if nothing is published.
if [[ ! -f "$REPO/arc/index" ]]; then
	[[ ! -e "$REPO" ]] || die "$REPO is there, but it isn't a repository (it has no arc/index). Move it away first"
	step "No repository here: looking at $URL..."
	GET="$TEMP/repository"
	if download arc/index "$GET/arc/index"; then
		[[ -f "$KEY" ]] || die "There is a published repository, but its private key isn't in $KEY: put your copy there"
		download arc/index.sig "$GET/arc/index.sig"
		download arc/key.pub "$GET/arc/key.pub"
		# The index names all the files.
		sed -n 's/^file: //p' "$GET/arc/index" | while read -r file; do
			echo "  $file"
			download "$file" "$GET/$file" || exit 1
		done
		# Checked before we add to it: otherwise we would sign whatever somebody put there.
		"$DTOOLS" repo check "$GET"
		# Signed correctly, but by whom? "sign" refuses any key that isn't the repository's own.
		"$DTOOLS" repo sign "$GET" --key "$KEY"
		mv "$GET" "$REPO"
	elif [[ $NEW == yes ]]; then
		# "new" makes the private key too, if there isn't one. Its folder is only for you (700).
		step "Making a new one"
		mkdir -p -m 700 "$(dirname "$KEY")"
		"$DTOOLS" repo new "$REPO" --key "$KEY" --name "DragonOS"
	else
		die "Nothing came from there. If nothing was ever published, start a new repository with --new"
	fi
fi

# Machines only accept the key they know. If this one isn't in what a new DragonOS gets, it could
# never install anything. (od: the key's 32 bytes as 64 hexadecimal digits.)
PUBLIC_KEY="$(od -An -v -tx1 "$REPO/arc/key.pub" | tr -d ' \n')"
grep -qx "key: $PUBLIC_KEY" "$DEFAULT_REPOS" || die "$DEFAULT_REPOS has another key than $REPO. It should be: key: $PUBLIC_KEY"


# ---- 3. Pack --------------------------------------------------------------------------------------

# Each library and program, the SDK, the kernel and the fonts, has its description, package.txt, next to
# its source. A new program, library or font is picked up by itself: it only needs a package.txt.
step "Packing..."
descriptions=("$PROJ_DIR"/extra/ds/libs/*/package.txt "$PROJ_DIR"/extra/ds/machine/*/package.txt "$PROJ_DIR"/extra/ds/dragon-os/package.txt "$PROJ_DIR"/extra/ds/docs/*/package.txt "$PROJ_DIR"/extra/ds/fonts/*/package.txt "$PROJ_DIR"/extra/ds/icons/*/package.txt)
for main in "$PROJ_DIR"/extra/ds/user_programs/*/main.ds; do
	folder="$(dirname "$main")"
	name="$(basename "$folder")"
	# (The spaces around both: "snake" must not match "snake2".)
	[[ " $SKIP " == *" $name "* ]] && continue
	descriptions+=("$folder/package.txt")
done

# All of them in one call: it's all or nothing, with a mistake in one the repository stays as it was.
for description in "${descriptions[@]}"; do
	[[ -f "$description" ]] || die "$description is missing: write one (snake's is an example), or add the program to SKIP"
done

# Makes a .arc file for each, writes them in the index, and signs it. --from is where the "install:"
# paths start. A package that hasn't changed stays the same file. One that has changed, with the same
# version, is refused ("is already published"): raise its version in package.txt.
# --sources: each one's source package too (the source.txt next to it, or one made from its package.txt;
# "source: no" in it: none), with its sources from extra/ds.
"$DTOOLS" repo add "$REPO" "${descriptions[@]}" --from "$BUILT" --sources "$PROJ_DIR/extra/ds" --key "$KEY"

# The signature, every file's hash, the dependencies: what arc will check, before anyone can see it.
step "Checking..."
"$DTOOLS" repo check "$REPO"

# How long browsers and Cloudflare may keep what they got. Cloudflare reads this file, and doesn't
# publish it. The packages never change. The index does, so it has to be asked for every time.
cat > "$REPO/_headers" <<'END'
/arc/*
  Cache-Control: no-cache
/packages/*
  Cache-Control: public, max-age=31536000, immutable
END

if [[ $DEPLOY == no ]]; then
	step "Not deployed. The repository is in $REPO"
	exit 0
fi


# ---- 4. Deploy ------------------------------------------------------------------------------------

# A deploy makes the website the same as the folder: what isn't in the folder is gone from the
# website too. If somebody published from another computer in the meantime, our copy is the older
# one, and its packages would disappear. The serial tells.
if download arc/index "$TEMP/published" 2> /dev/null; then
	PUBLISHED="$(serial_of "$TEMP/published")"
	OURS="$(serial_of "$REPO/arc/index")"
	(( OURS >= PUBLISHED )) || die "$URL has a newer index ($PUBLISHED) than $REPO ($OURS). Move that folder away, and run this again: it gets the published one"
fi

# wrangler reads wrangler.jsonc in the current folder, so it has to be started from here. It only sends
# the files that Cloudflare doesn't have, and switches to the new version when all of them are there:
# nobody ever sees a new index with the old signature. (A file can have 25 MiB at most.)
step "Deploying..."
cd "$PROJ_DIR"
wrangler deploy

step "Published: $URL"
