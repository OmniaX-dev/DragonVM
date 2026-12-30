#!/bin/sh
# Makes this package's fonts again (dtools font: other/info/dragon.html#vm-gpu/glyphrun) from Hack's
# Regular face (Hack 3.003, sourcefoundry.org/hack), in DragonOS's screen's characters (--cp437: a
# console's, with its box drawing drawn to fill the cells), for the terminal. The symbols of code page
# 437 that Hack doesn't have (the faces, the suits, the male and female signs, the eighth notes, the
# sun) come from DejaVu Sans Mono (dejavu-fonts.github.io), which Hack is derived from, under the same
# Bitstream Vera license (LICENSE.txt). E.g.
#     ./make.sh /usr/share/fonts/TTF/Hack-Regular.ttf ../../../../bin/dtools /usr/share/fonts/TTF/DejaVuSansMono.ttf
set -e
TTF=${1:?the Hack-Regular.ttf file}
DTOOLS=${2:-dtools}
FALLBACK=${3:-/usr/share/fonts/TTF/DejaVuSansMono.ttf}
[ -f "$FALLBACK" ] || { echo "make.sh: $FALLBACK: no such file (DejaVuSansMono.ttf, the third argument)" >&2; exit 1; }
cd "$(dirname "$0")/fonts"
for size in 11 13 15; do
	"$DTOOLS" font "$TTF" $size hack-$size.dft --cp437 --fallback "$FALLBACK"
done
