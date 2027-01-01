#!/bin/sh
# Makes this package's fonts again (dtools font: other/info/dragon.html#vm-gpu/fonts) from Fira Code 6.002
# with the Nerd Fonts patches (3.5.1, nerdfonts.com): the Retina weight of "FiraCode Nerd Font" for text
# (firacode-<size>: a program's text, as Inter's, at quarters of a pixel and kerned) and of "FiraCode Nerd
# Font Mono" in DragonOS's screen's characters (--cp437: a console's, the box drawing drawn to fill the
# cells) for the terminal (firacode-mono-<size>). The symbols of code page 437 that Fira Code doesn't have
# come from DejaVu Sans Mono (dejavu-fonts.github.io), as Hack's do. E.g.
#     ./make.sh FiraCodeNerdFont-Retina.ttf FiraCodeNerdFontMono-Retina.ttf ../../../../bin/dtools /usr/share/fonts/TTF/DejaVuSansMono.ttf
set -e
TEXT=${1:?the FiraCodeNerdFont-Retina.ttf file}
MONO=${2:?the FiraCodeNerdFontMono-Retina.ttf file}
DTOOLS=${3:-dtools}
FALLBACK=${4:-/usr/share/fonts/TTF/DejaVuSansMono.ttf}
[ -f "$FALLBACK" ] || { echo "make.sh: $FALLBACK: no such file (DejaVuSansMono.ttf, the fourth argument)" >&2; exit 1; }
cd "$(dirname "$0")/fonts"
for size in 11 12 13 14 15 16 18 20 24; do
	"$DTOOLS" font "$TEXT" $size firacode-$size.dft
done
for size in 11 12 13 14 15 16 18 20; do
	"$DTOOLS" font "$MONO" $size firacode-mono-$size.dft --cp437 --fallback "$FALLBACK"
done
