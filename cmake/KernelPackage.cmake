# The kernel package's files, in the folder OUT: kernels/ is /boot/kernels, with the file <version> and
# "default" with that name, and cmdline is /etc/cmdline.
#   cmake -DKERNEL=dragon-os.bin -DSOURCE=extra/ds/dragon-os -DOUT=.../kernel -P KernelPackage.cmake
file(STRINGS ${SOURCE}/core/version.ds LINE REGEX "KERNEL_RELEASE: string = ")
string(REGEX MATCH "DragonOS ([0-9]+\\.[0-9]+\\.[0-9]+)\"" FOUND "${LINE}")
set(VERSION "${CMAKE_MATCH_1}")
if(NOT FOUND)
	message(FATAL_ERROR "${SOURCE}/core/version.ds: KERNEL_RELEASE must be like \"DragonOS 0.1.0\"")
endif()
file(STRINGS ${SOURCE}/package.txt PACKAGED REGEX "^version: ")
string(REGEX REPLACE "^version: (.*)-[0-9]+$" "\\1" PACKAGED "${PACKAGED}")
if(NOT PACKAGED STREQUAL VERSION)
	message(FATAL_ERROR "The kernel's version is ${VERSION} in core/version.ds, and ${PACKAGED} in package.txt: they must be the same")
endif()
file(REMOVE_RECURSE ${OUT})
file(MAKE_DIRECTORY ${OUT}/kernels)
configure_file(${KERNEL} ${OUT}/kernels/${VERSION} COPYONLY)
file(WRITE ${OUT}/kernels/default "${VERSION}\n")
configure_file(${SOURCE}/cmdline ${OUT}/cmdline COPYONLY)
