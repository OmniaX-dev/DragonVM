#!/bin/sh
# Makes this package's fonts again (dtools font: other/info/dragon.html#vm-gpu/glyphrun) from Inter's
# collection (Inter 4.1, rsms.me/inter: face 0 Regular, 12 SemiBold), e.g.
#     ./make.sh /usr/share/fonts/inter/Inter.ttc ../../../../bin/dtools
set -e
TTC=${1:?the Inter.ttc file}
DTOOLS=${2:-dtools}
cd "$(dirname "$0")/fonts"
for size in 11 13 15 20; do
	"$DTOOLS" font "$TTC" $size inter-$size.dft --face 0
done
for size in 13 15; do
	"$DTOOLS" font "$TTC" $size inter-semibold-$size.dft --face 12
done
