#!/bin/sh
# Makes this package's fonts again (dtools font: other/info/dragon.html#vm-gpu/glyphrun) from Hack's
# Regular face (Hack 3.003, sourcefoundry.org/hack), in DragonOS's screen's characters (--cp437: a
# console's, with its box drawing drawn to fill the cells), for the terminal. E.g.
#     ./make.sh /usr/share/fonts/TTF/Hack-Regular.ttf ../../../../bin/dtools
set -e
TTF=${1:?the Hack-Regular.ttf file}
DTOOLS=${2:-dtools}
cd "$(dirname "$0")/fonts"
for size in 11 13 15; do
	"$DTOOLS" font "$TTF" $size hack-$size.dft --cp437
done
