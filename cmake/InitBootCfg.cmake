# A disk image's /init/boot.cfg: the BIOS starts the Drake of the system in partition SYSTEM. The partitions
# get uids first if they have none (a table from before DPT 0.4).
#   cmake -DDTOOLS=... -DIMAGE=... -DINIT=1 -DSYSTEM=2 -DNAME=DragonOS -DWORK=<a folder> -P InitBootCfg.cmake
execute_process(COMMAND ${DTOOLS} part-uid ${IMAGE} ${SYSTEM} OUTPUT_VARIABLE UID OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE FAILED)
if(FAILED OR UID STREQUAL "")
	message(FATAL_ERROR "${IMAGE}: partition ${SYSTEM} has no uid")
endif()
file(WRITE ${WORK}/boot.cfg "# The boot loaders the BIOS can start (from the one in CMOS BootEntry on). Made by the build:\n# @loader [ \"name\", the partition's uid, the path of a DRX on it ]\n@loader [ \"${NAME}\", ${UID}, /boot/drake/drake.drx ]\n")
execute_process(COMMAND ${DTOOLS} dfs ${IMAGE} ${INIT} mkdir -p /init OUTPUT_QUIET ERROR_QUIET)
execute_process(COMMAND ${DTOOLS} dfs ${IMAGE} ${INIT} put ${WORK}/boot.cfg /init/boot.cfg RESULT_VARIABLE FAILED OUTPUT_QUIET)
if(FAILED)
	message(FATAL_ERROR "${IMAGE}: /init/boot.cfg couldn't be written")
endif()
