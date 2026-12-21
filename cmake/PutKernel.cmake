# The folder that KernelPackage.cmake made, onto a disk image as /boot/kernels. Other kernels that are there
# stay: Drake's menu has them too.
#   cmake -DDTOOLS=... -DIMAGE=... -DPARTITION=2 -DKERNELS=.../kernel -P PutKernel.cmake
function(dfs RESULT)
	execute_process(COMMAND ${DTOOLS} dfs ${IMAGE} ${PARTITION} ${ARGN} RESULT_VARIABLE FAILED OUTPUT_QUIET ERROR_QUIET)
	set(${RESULT} ${FAILED} PARENT_SCOPE)
endfunction()
dfs(FIRST_TIME stat /boot/kernels)
dfs(FAILED mkdir -p /boot)
dfs(FAILED put -r ${KERNELS} /boot/kernels)
if(FAILED)
	message(FATAL_ERROR "The kernel couldn't be written to ${IMAGE}")
endif()
# Where this build put it before there was /boot/kernels. (A kernel0 that comes later is somebody's own.)
if(FIRST_TIME)
	dfs(IGNORED rm /boot/kernel0)
endif()
