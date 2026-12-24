# The BIOS's version (BiosVersion in machine/bios/data.ds, what it shows at boot) must be its package's.
#   cmake -DSOURCE=extra/ds/machine/bios -P BiosVersion.cmake
file(STRINGS ${SOURCE}/data.ds LINE REGEX "^const BiosVersion = ")
string(REGEX MATCH "\"([0-9]+\\.[0-9]+\\.[0-9]+)\"" FOUND "${LINE}")
set(VERSION "${CMAKE_MATCH_1}")
if(NOT FOUND)
	message(FATAL_ERROR "${SOURCE}/data.ds: BiosVersion must be like \"0.1.0\"")
endif()
file(STRINGS ${SOURCE}/package.txt PACKAGED REGEX "^version: ")
string(REGEX REPLACE "^version: (.*)-[0-9]+$" "\\1" PACKAGED "${PACKAGED}")
if(NOT PACKAGED STREQUAL VERSION)
	message(FATAL_ERROR "The BIOS's version is ${VERSION} in data.ds, and ${PACKAGED} in package.txt: they must be the same")
endif()
