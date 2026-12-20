#!/usr/bin/env bash
# build_dependencies.sh
#
# Installs everything needed to build DragonVM: the compiler and the libraries with the system's package
# manager, then the Omnia framework (which installs its own dependencies the same way) from its sources,
# in dependencies/OmniaFramework.
#
# Usage: other/build_dependencies.sh [--skip-omnia]
#   --skip-omnia   the Omnia framework is installed already
# Normally run by ./build dependencies. Running it again updates everything.
#
# Must stay compatible with bash 3.2 (macOS's /bin/bash).

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OMNIA_URL="https://github.com/OmniaX-dev/OmniaFramework.git"
OMNIA_DIR="$REPO_ROOT/dependencies/OmniaFramework"

die() { printf '\033[1;31merror: %s\033[0m\n' "$*" >&2; exit 1; }

SKIP_OMNIA=0
for arg in "$@"; do
	case "$arg" in
		--skip-omnia) SKIP_OMNIA=1 ;;
		*) die "unknown argument '$arg'" ;;
	esac
done

detect_package_manager() {
	[[ -f /etc/os-release ]] || { echo "unsupported"; return; }
	(
		source /etc/os-release
		case "$ID" in
			arch|manjaro|endeavouros|garuda|cachyos) echo "pacman" ;;
			ubuntu|debian|linuxmint) echo "apt" ;;
			fedora) echo "dnf" ;;
			*) echo "unsupported" ;;
		esac
	)
}

# macOS: make sure Homebrew is installed and usable from this script (and future shells)
ensure_brew() {
	command -v brew >/dev/null 2>&1 && return 0

	# Homebrew's install location depends on the CPU architecture
	local brew_bin="/usr/local/bin/brew"
	[[ "$(uname -m)" == "arm64" ]] && brew_bin="/opt/homebrew/bin/brew"
	if [[ ! -x "$brew_bin" ]]; then
		echo "Homebrew not found, installing..."
		/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"
	fi
	eval "$("$brew_bin" shellenv)"

	# For future shells, only once
	local line="eval \"\$($brew_bin shellenv)\""
	if ! grep -qsF "$line" "$HOME/.zprofile"; then
		echo "$line" >> "$HOME/.zprofile"
		echo "Added Homebrew to ~/.zprofile"
	fi
}

install_omnia() {
	if [[ -d "$OMNIA_DIR/.git" ]]; then
		git -C "$OMNIA_DIR" pull --ff-only
	else
		mkdir -p "$(dirname "$OMNIA_DIR")"
		git clone "$OMNIA_URL" "$OMNIA_DIR"
	fi
	cd "$OMNIA_DIR"
	./build dependencies -v SKIP_SHADER_TOOLS=true
	./build -i release
	cd "$REPO_ROOT"
}

case "$(uname -s)" in
	MINGW64_NT*) # Windows (MSYS2, the UCRT64 shell) =====================================================================
		# (A first -Syuu may close the shell to update MSYS2 itself: open it and run this again.)
		pacman -Syuu --noconfirm
		pacman -S --noconfirm --needed base-devel git rsync mingw-w64-ucrt-x86_64-clang mingw-w64-ucrt-x86_64-gdb mingw-w64-ucrt-x86_64-cmake \
									   mingw-w64-ucrt-x86_64-make mingw-w64-ucrt-x86_64-boost mingw-w64-ucrt-x86_64-sdl3 mingw-w64-ucrt-x86_64-sdl3-image \
									   mingw-w64-ucrt-x86_64-curl mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-pkgconf
		;;
	Linux) # Linux ======================================================================================================
		case "$(detect_package_manager)" in
			pacman) # Arch Based ========================================================================================
				sudo pacman -Syu --noconfirm
				sudo pacman -S --noconfirm --needed base-devel git clang gdb cmake make boost sdl3 sdl3_image curl openssl libxcb pkgconf
				;;
			apt) # Debian Based =========================================================================================
				sudo apt update
				sudo apt install -y build-essential git clang gdb make cmake libboost-all-dev libsdl3-dev libsdl3-image-dev \
									libcurl4-openssl-dev libssl-dev libxcb1-dev libxcb-randr0-dev pkg-config
				;;
			dnf) # Fedora ===============================================================================================
				sudo dnf install -y gcc gcc-c++ git make clang gdb cmake clang-tools-extra boost boost-devel SDL3-devel SDL3_image-devel \
									libcurl-devel openssl-devel libxcb-devel pkg-config
				;;
			*)
				die "unsupported distro. Supported distros are: Arch, EndeavourOS, Garuda, CachyOS, Manjaro, Ubuntu, Mint, Debian, Fedora"
				;;
		esac
		;;
	Darwin) # macOS =====================================================================================================
		ensure_brew
		# (curl: macOS's own is enough. The debugger is lldb, from the Xcode command line tools.)
		brew install git cmake make boost sdl3 sdl3_image openssl@3 pkg-config
		;;
	*)
		die "unsupported OS: $(uname -s)"
		;;
esac

if [[ $SKIP_OMNIA -eq 1 ]]; then
	echo "Skipping the Omnia framework"
else
	install_omnia
fi
