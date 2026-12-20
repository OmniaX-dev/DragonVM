# A file onto a disk image, if there is none at that path yet: what somebody changed on the image stays.
#   cmake -DDTOOLS=... -DIMAGE=... -DPARTITION=2 -DFILE=... -DTARGET=/arc/repos -P PutIfMissing.cmake
execute_process(COMMAND ${DTOOLS} dfs ${IMAGE} ${PARTITION} stat ${TARGET} RESULT_VARIABLE MISSING OUTPUT_QUIET ERROR_QUIET)
if(MISSING)
	execute_process(COMMAND ${DTOOLS} dfs ${IMAGE} ${PARTITION} put ${FILE} ${TARGET} RESULT_VARIABLE FAILED)
	if(FAILED)
		message(FATAL_ERROR "${TARGET} couldn't be written to ${IMAGE}")
	endif()
endif()
