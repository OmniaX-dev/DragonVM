# ============================================================================
# The DScript projects, as build targets that
# only recompile what changed:
#
#   ds_env                  the libraries, the BIOS, Drake, the kernel and DragonOS's user
#                           programs (no assembler flags)
#   ds_env_debug            the same with -Wa,-D (dasm's debug mode)
#   ds_env_debug_verbose    -Wa,-D,--verbose-full
#
# e.g. make -C bin ds_env_debug (./build run / dbg / dbgv / gdb use them).
#
# The sources are read from extra/ds (bin/ds is a copy that ./build refreshes,
# with new timestamps, on every build). Each mode compiles into its own folder,
# bin/ds-out/<mode>/, so switching modes doesn't recompile either. A program is
# compiled again when one of its sources, a library it links or dsc changes; a
# library when one of its sources, a library it imports or dsc changes.
#
# extra/ds is organized as:
#   machine/        what runs on the bare machine: bios, drake (the boot loader), dragon-sdk
#   libs/           the libraries DragonOS programs use: libcore, libstd, dcurses, lumen, libgfx, libimg, libblaze, libterm, dcurses-blaze, libgui
#   dragon-os/      the kernel
#   user_programs/  DragonOS's programs (one folder each, see below)
#   fonts/, icons/  data packages: font-inter, font-hack, font-firacode; blaze-icons (the apps' icons, /share/icons),
#                   symbolic-icons (one-color icons for buttons and menus, /share/icons/symbolic)
#
# The libraries (each in extra/ds/<group>/<name>/src, built into <name>.dlib):
#   libcore      freestanding utilities (std::itoa, std::BitField32, std::VaList, the calendar, ...):
#                no system calls, no __assert_fail; everything links it
#   dragon-sdk   the hardware and the BIOS services, for supervisor-mode programs (the BIOS,
#                Drake, the kernels); imports libcore
#   libstd       the userland runtime of DragonOS programs (system calls, __assert_fail);
#                imports libcore
#
# Every time a target runs (cheap, no compiling), the mode's results go where
# the runtime and the debugger look for them:
#   - the libraries: bin/ds/<group>/<name>/lib and extra/ds/<group>/<name>/lib
#   - the BIOS: bin/dragon/bios.bin
#   - Drake: bin/dragon/drake.bin (a DRX, as /boot/drake/drake.drx on partition 2 of bin/dragon/disk.drd, which
#     partition 1's /init/boot.cfg names)
#   - DragonOS: bin/dragon/dragon-os.bin (on partition 2 as /boot/kernels/<version>)
#   - the shared libraries of DragonOS programs (dsc --lib --shared: libcore.drl, libstd.drl, see
#     other/info/dragon.html#os-dynlink): next to the .dlib files, and on DragonOS's partition (2) as
#     /lib/<name>.drl; their disassembly in bin/disassembly (ddb places it where they are loaded).
#     Their .dlib without the disassembly (lib/guest/<name>.dlib) as /lib/<name>.dlib, for DragonOS's dsc
#   - DragonOS's user programs (linking libstd and libcore dynamically: dsc --dynamic, a DRX2 that
#     uses /lib/libstd.drl and /lib/libcore.drl, loaded once and shared by every process; the
#     kernel's loader is dragon-os/sched/dynlink.ds): every folder of extra/ds/user_programs with a
#     main.ds is one, named after the folder. Each is compiled to bin/dragon/<folder>.drx and put on
#     DragonOS's partition (2) as /bin/<folder>, except dinit, which goes to /boot/dinit (the first
#     process the kernel starts). A new program is a new folder: the glob below is checked on every
#     build (CONFIGURE_DEPENDS), so cmake picks it up by itself. (Removing a folder doesn't remove
#     the program from the disk image.)
#   - the disassembly: bin/disassembly, each file named after the md5 of its output path,
#     so the debugger sees one copy of each program
#
# --source-root: the asserts name their files from extra/ds (user_programs/snake/main.ds), so the
# programs are the same wherever the project is. The disassembly keeps the full paths, for ddb.
# ============================================================================

option(DS_UPDATE_EXTRA_LIBS "ds_env*: copy the built libraries to extra/ds/<group>/<name>/lib too (libcore, dragon-sdk, libstd, dcurses, lumen, libgfx, libimg, libblaze, libterm, dcurses-blaze, libgui)" ON)

set(DS_SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../extra/ds)
get_filename_component(DS_SOURCE_DIR ${DS_SOURCE_DIR} ABSOLUTE)
set(DS_RUN_DIR ${CMAKE_BINARY_DIR})

file(GLOB_RECURSE DS_LIBCORE_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/libcore/src/*.ds)
file(GLOB_RECURSE DS_SDK_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/machine/dragon-sdk/src/*.ds)
file(GLOB_RECURSE DS_LIBSTD_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/libstd/src/*.ds)
file(GLOB_RECURSE DS_DCURSES_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/dcurses/src/*.ds)
file(GLOB DS_DCURSES_THEMES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/dcurses/themes/*.theme)
file(GLOB_RECURSE DS_LUMEN_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/lumen/src/*.ds)
file(GLOB DS_LUMEN_LANGUAGES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/lumen/languages/*.lang)
file(GLOB DS_LUMEN_SCHEMES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/lumen/schemes/*.colors)
file(GLOB_RECURSE DS_LIBGFX_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/libgfx/src/*.ds)
file(GLOB_RECURSE DS_LIBIMG_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/libimg/src/*.ds)
file(GLOB_RECURSE DS_LIBBLAZE_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/libblaze/src/*.ds)
file(GLOB_RECURSE DS_LIBTERM_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/libterm/src/*.ds)
file(GLOB_RECURSE DS_DCBLAZE_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/dcurses-blaze/src/*.ds)
file(GLOB_RECURSE DS_LIBGUI_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/libs/libgui/src/*.ds)
# (libphoenix: Phoenix's editor, which the phoenix package ships; phoenix-neo uses it too.)
file(GLOB_RECURSE DS_LIBPHOENIX_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/user_programs/phoenix/src/*.ds)
file(GLOB_RECURSE DS_BIOS_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/machine/bios/*.ds)
file(GLOB_RECURSE DS_DRAKE_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/machine/drake/*.ds)
file(GLOB_RECURSE DS_DRAGON_OS_SOURCES CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/dragon-os/*.ds)

# The test machine's disk gets this user (cmake/DiskUser.cmake), logged in at the start, if it has none by that name.
set(DS_DISK_USER "dragon" CACHE STRING "The user that the build puts on bin/dragon/disk.drd")

# The user programs: the folders of user_programs with a main.ds (DS_USER_PROGRAMS, their names),
# and each one's sources (DS_USER_PROGRAM_SOURCES_<name>: every .ds in its folder, and in
# user_programs/common, which has what several of them include, for the rebuilds).
file(GLOB DS_USER_PROGRAM_MAINS CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/user_programs/*/main.ds)
set(DS_USER_PROGRAMS "")
foreach(MAIN ${DS_USER_PROGRAM_MAINS})
	get_filename_component(DIR ${MAIN} DIRECTORY)
	get_filename_component(NAME ${DIR} NAME)
	list(APPEND DS_USER_PROGRAMS ${NAME})
	file(GLOB_RECURSE DS_USER_PROGRAM_SOURCES_${NAME} CONFIGURE_DEPENDS ${DIR}/*.ds ${DS_SOURCE_DIR}/user_programs/common/*.ds)
endforeach()
list(SORT DS_USER_PROGRAMS)
if(NOT "dinit" IN_LIST DS_USER_PROGRAMS)
	message(WARNING "DScript: no user_programs/dinit/main.ds: DragonOS has no first process to start")
endif()

# The disassembly file names (the md5 of each output path, as dsc names them).
string(MD5 DS_BIOS_DDS "dragon/bios.bin")
string(MD5 DS_DRAKE_DDS "dragon/drake.bin")
string(MD5 DS_DRAGON_OS_DDS "dragon/dragon-os.bin")
string(MD5 DS_LIBCORE_DRL_DDS "lib/libcore.drl")
string(MD5 DS_LIBSTD_DRL_DDS "lib/libstd.drl")
string(MD5 DS_DCURSES_DRL_DDS "lib/dcurses.drl")
string(MD5 DS_LUMEN_DRL_DDS "lib/lumen.drl")
string(MD5 DS_LIBGFX_DRL_DDS "lib/libgfx.drl")
string(MD5 DS_LIBIMG_DRL_DDS "lib/libimg.drl")
string(MD5 DS_LIBBLAZE_DRL_DDS "lib/libblaze.drl")
string(MD5 DS_LIBTERM_DRL_DDS "lib/libterm.drl")
string(MD5 DS_DCBLAZE_DRL_DDS "lib/dcurses-blaze.drl")
string(MD5 DS_LIBGUI_DRL_DDS "lib/libgui.drl")
string(MD5 DS_LIBPHOENIX_DRL_DDS "lib/libphoenix.drl")

# The CPU a package is for: its package.txt's "arch:" (dvm32 when there is none). dvm32 runs on every
# dragon CPU, so its code is compiled with --arch dragon1 (dsc refuses the dragon2-only instructions);
# dragon2 only on a dragon2 (other/info/dragon.html#arc-make). OUT_VAR: dsc's --arch option.
function(ds_arch_of PACKAGE_TXT OUT_VAR)
	set(ARCH dvm32)
	if(EXISTS ${PACKAGE_TXT})
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PACKAGE_TXT})	# (a changed arch: configures again)
		file(STRINGS ${PACKAGE_TXT} LINES REGEX "^arch:")
		if(LINES)
			list(GET LINES 0 LINE)
			string(REGEX REPLACE "^arch:[ \t]*" "" ARCH "${LINE}")
			string(STRIP "${ARCH}" ARCH)
		endif()
	endif()
	if(ARCH STREQUAL "dragon2")
		set(${OUT_VAR} --arch dragon2 PARENT_SCOPE)
	elseif(ARCH STREQUAL "dvm32")
		set(${OUT_VAR} --arch dragon1 PARENT_SCOPE)
	else()
		message(FATAL_ERROR "${PACKAGE_TXT}: arch: must be dvm32 or dragon2, not '${ARCH}'")
	endif()
endfunction()

# ds_add_env(<target> <mode folder> <assembler flags (comma separated, may be empty)>)
function(ds_add_env TARGET MODE ASM_FLAGS)
	set(OUT ${DS_RUN_DIR}/ds-out/${MODE})
	set(DSC $<TARGET_FILE:${COMPILER_TARGET}>)
	set(DTOOLS $<TARGET_FILE:${TOOLS_TARGET}>)
	set(WA "-Wa,${ASM_FLAGS}")
	set(LIBCORE ${OUT}/lib/libcore.dlib)
	set(SDK ${OUT}/lib/dragon-sdk.dlib)
	set(LIBSTD ${OUT}/lib/libstd.dlib)
	set(LIBCORE_DRL ${OUT}/lib/libcore.drl)
	set(LIBSTD_DRL ${OUT}/lib/libstd.drl)
	set(DCURSES ${OUT}/lib/dcurses.dlib)
	set(DCURSES_DRL ${OUT}/lib/dcurses.drl)
	set(LUMEN ${OUT}/lib/lumen.dlib)
	set(LUMEN_DRL ${OUT}/lib/lumen.drl)
	set(LIBGFX ${OUT}/lib/libgfx.dlib)
	set(LIBGFX_DRL ${OUT}/lib/libgfx.drl)
	set(LIBIMG ${OUT}/lib/libimg.dlib)
	set(LIBIMG_DRL ${OUT}/lib/libimg.drl)
	set(LIBBLAZE ${OUT}/lib/libblaze.dlib)
	set(LIBBLAZE_DRL ${OUT}/lib/libblaze.drl)
	set(LIBTERM ${OUT}/lib/libterm.dlib)
	set(LIBTERM_DRL ${OUT}/lib/libterm.drl)
	set(DCBLAZE ${OUT}/lib/dcurses-blaze.dlib)
	set(DCBLAZE_DRL ${OUT}/lib/dcurses-blaze.drl)
	set(LIBGUI ${OUT}/lib/libgui.dlib)
	set(LIBGUI_DRL ${OUT}/lib/libgui.drl)
	set(LIBPHOENIX ${OUT}/lib/libphoenix.dlib)
	set(LIBPHOENIX_DRL ${OUT}/lib/libphoenix.drl)
	# What a supervisor-mode program (the BIOS, Drake, the kernels) links.
	set(SYSTEM_LIBS ${LIBCORE} ${SDK})
	# What a DragonOS user program links (dynamically: it compiles against the .dlib, the kernel
	# loads the .drl; a library's interface (ABI) changing rebuilds the programs).
	set(USER_LIBS ${LIBCORE} ${LIBSTD} ${LIBCORE_DRL} ${LIBSTD_DRL})
	if(DS_UPDATE_EXTRA_LIBS)
		set(LIBS_EXTRA_DIR ${DS_SOURCE_DIR})
	else()
		set(LIBS_EXTRA_DIR ${DS_RUN_DIR}/ds)
	endif()

	# libcore and libstd (what DragonOS programs use) are also shared libraries: --shared writes
	# both the .dlib and the .drl (other/info/dragon.html#os-dynlink).
	add_custom_command(
		OUTPUT ${LIBCORE} ${LIBCORE_DRL} ${OUT}/disassembly/${DS_LIBCORE_DRL_DDS}.dds
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/lib ${OUT}/disassembly
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBCORE_SOURCES} -o ${LIBCORE} -O --save-disassembly ${OUT}/disassembly/${DS_LIBCORE_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBCORE_SOURCES} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libcore"
		VERBATIM)

	# dr::smp has dragon2's instructions; whoever calls them looks at the CPU first (dr::smp::is_multicore_cpu).
	add_custom_command(
		OUTPUT ${SDK}
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib ${DS_SDK_SOURCES} -o ${SDK} -L ${OUT}/lib -O --arch dragon2 ${WA}
		DEPENDS ${DS_SDK_SOURCES} ${LIBCORE} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): dragon-sdk"
		VERBATIM)

	add_custom_command(
		OUTPUT ${LIBSTD} ${LIBSTD_DRL} ${OUT}/disassembly/${DS_LIBSTD_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBSTD_SOURCES} -o ${LIBSTD} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LIBSTD_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBSTD_SOURCES} ${LIBCORE} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libstd"
		VERBATIM)

	# What DragonOS's dsc compiles with (each library's package puts it in /lib): the .dlib without
	# the debugger's disassembly, a third of its size or less.
	set(GUEST_DLIBS "")
	foreach(LIB libcore libstd dcurses lumen libgfx libimg libblaze libterm dcurses-blaze libgui libphoenix dragon-sdk)
		add_custom_command(
			OUTPUT ${OUT}/lib/guest/${LIB}.dlib
			COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/lib/guest
			COMMAND ${DTOOLS} dlib-strip ${OUT}/lib/${LIB}.dlib ${OUT}/lib/guest/${LIB}.dlib
			DEPENDS ${OUT}/lib/${LIB}.dlib ${TOOLS_TARGET}
			WORKING_DIRECTORY ${DS_RUN_DIR}
			COMMENT "DScript (${MODE}): ${LIB} for DragonOS's dsc"
			VERBATIM)
		list(APPEND GUEST_DLIBS ${OUT}/lib/guest/${LIB}.dlib)
	endforeach()

	# Only the programs that import it use it (see PROGRAM_LIBS below).
	add_custom_command(
		OUTPUT ${DCURSES} ${DCURSES_DRL} ${OUT}/disassembly/${DS_DCURSES_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_DCURSES_SOURCES} -o ${DCURSES} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_DCURSES_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_DCURSES_SOURCES} ${LIBCORE} ${LIBSTD} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): dcurses"
		VERBATIM)
	add_custom_command(
		OUTPUT ${LUMEN} ${LUMEN_DRL} ${OUT}/disassembly/${DS_LUMEN_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LUMEN_SOURCES} -o ${LUMEN} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LUMEN_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LUMEN_SOURCES} ${LIBCORE} ${LIBSTD} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): lumen"
		VERBATIM)
	add_custom_command(
		OUTPUT ${LIBGFX} ${LIBGFX_DRL} ${OUT}/disassembly/${DS_LIBGFX_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBGFX_SOURCES} -o ${LIBGFX} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LIBGFX_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBGFX_SOURCES} ${LIBCORE} ${LIBSTD} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libgfx"
		VERBATIM)
	# (libimg uses libgfx's Surface.)
	add_custom_command(
		OUTPUT ${LIBIMG} ${LIBIMG_DRL} ${OUT}/disassembly/${DS_LIBIMG_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBIMG_SOURCES} -o ${LIBIMG} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LIBIMG_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBIMG_SOURCES} ${LIBCORE} ${LIBSTD} ${LIBGFX} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libimg"
		VERBATIM)
	# (libblaze uses libgfx's Surface and Painter.)
	add_custom_command(
		OUTPUT ${LIBBLAZE} ${LIBBLAZE_DRL} ${OUT}/disassembly/${DS_LIBBLAZE_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBBLAZE_SOURCES} -o ${LIBBLAZE} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LIBBLAZE_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBBLAZE_SOURCES} ${LIBCORE} ${LIBSTD} ${LIBGFX} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libblaze"
		VERBATIM)
	# (libterm: libblaze's windows and events, libgfx's fonts and painter.)
	add_custom_command(
		OUTPUT ${LIBTERM} ${LIBTERM_DRL} ${OUT}/disassembly/${DS_LIBTERM_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBTERM_SOURCES} -o ${LIBTERM} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LIBTERM_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBTERM_SOURCES} ${LIBCORE} ${LIBSTD} ${LIBGFX} ${LIBBLAZE} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libterm"
		VERBATIM)
	# (dcurses-blaze: a dcurses App in a window, with libterm.)
	add_custom_command(
		OUTPUT ${DCBLAZE} ${DCBLAZE_DRL} ${OUT}/disassembly/${DS_DCBLAZE_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_DCBLAZE_SOURCES} -o ${DCBLAZE} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_DCBLAZE_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_DCBLAZE_SOURCES} ${LIBCORE} ${LIBSTD} ${DCURSES} ${LIBGFX} ${LIBBLAZE} ${LIBTERM} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): dcurses-blaze"
		VERBATIM)
	# (libgui: windows with widgets: libblaze's windows, libgfx's painter, libimg's pictures.)
	add_custom_command(
		OUTPUT ${LIBGUI} ${LIBGUI_DRL} ${OUT}/disassembly/${DS_LIBGUI_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBGUI_SOURCES} -o ${LIBGUI} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LIBGUI_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBGUI_SOURCES} ${LIBCORE} ${LIBSTD} ${LIBGFX} ${LIBIMG} ${LIBBLAZE} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libgui"
		VERBATIM)
	# (libphoenix: dcurses and lumen; its sources are in user_programs/phoenix/src.)
	add_custom_command(
		OUTPUT ${LIBPHOENIX} ${LIBPHOENIX_DRL} ${OUT}/disassembly/${DS_LIBPHOENIX_DRL_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} --lib --shared ${DS_LIBPHOENIX_SOURCES} -o ${LIBPHOENIX} -L ${OUT}/lib -O --save-disassembly ${OUT}/disassembly/${DS_LIBPHOENIX_DRL_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_LIBPHOENIX_SOURCES} ${LIBCORE} ${LIBSTD} ${DCURSES} ${LUMEN} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): libphoenix"
		VERBATIM)


	add_custom_command(
		OUTPUT ${OUT}/bios.bin
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} ${DS_SOURCE_DIR}/machine/bios/entry.ds -L ${OUT}/lib -o ${OUT}/bios.bin
	 																								-O --verbose --save-disassembly ${OUT}/disassembly/${DS_BIOS_DDS}.dds
																									--raw --load 0x0 --fixed 16777216,0xFF --rom --arch dragon1 ${WA}
		DEPENDS ${DS_BIOS_SOURCES} ${SYSTEM_LIBS} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): BIOS"
		VERBATIM)

	# The BIOS package's image (machine/bios/package.txt): the same without the padding to 16 MiB.
	add_custom_command(
		OUTPUT ${OUT}/bios/bios.bin
		COMMAND ${CMAKE_COMMAND} -DSOURCE=${DS_SOURCE_DIR}/machine/bios -P ${CMAKE_SOURCE_DIR}/cmake/BiosVersion.cmake
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/bios
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} ${DS_SOURCE_DIR}/machine/bios/entry.ds -L ${OUT}/lib -o ${OUT}/bios/bios.bin
																									-O --raw --load 0x0 --rom --arch dragon1 ${WA}
		DEPENDS ${DS_BIOS_SOURCES} ${SYSTEM_LIBS} ${COMPILER_TARGET} ${DS_SOURCE_DIR}/machine/bios/package.txt
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): the BIOS package's image"
		VERBATIM)

	add_custom_command(
		OUTPUT ${OUT}/drake.bin ${OUT}/disassembly/${DS_DRAKE_DDS}.dds
		# A DRX: its disassembly is at offset 0, with its id; ddb moves it to where the BIOS loads it.
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} ${DS_SOURCE_DIR}/machine/drake/entry.ds -L ${OUT}/lib -o ${OUT}/drake.bin
																									 -O --verbose --save-disassembly ${OUT}/disassembly/${DS_DRAKE_DDS}.dds --arch dragon1 ${WA}
		DEPENDS ${DS_DRAKE_SOURCES} ${SYSTEM_LIBS} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): Drake"
		VERBATIM)

	ds_arch_of(${DS_SOURCE_DIR}/dragon-os/package.txt KERNEL_ARCH)
	add_custom_command(
		OUTPUT ${OUT}/dragon-os.bin ${OUT}/disassembly/${DS_DRAGON_OS_DDS}.dds
		COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} ${DS_SOURCE_DIR}/dragon-os/main.ds -L ${OUT}/lib -o ${OUT}/dragon-os.bin
																																	  --verbose --save-disassembly ${OUT}/disassembly/${DS_DRAGON_OS_DDS}.dds ${KERNEL_ARCH} ${WA}
		DEPENDS ${DS_DRAGON_OS_SOURCES} ${SYSTEM_LIBS} ${COMPILER_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): DragonOS"
		VERBATIM)

	# The user programs: one command each (compiled when its sources, a library it links or dsc
	# change), and the steps that put it in place (USER_PROGRAM_STEPS, run by the target below:
	# bin/dragon/<name>.drx, its disassembly, and the disk image).
	set(USER_PROGRAM_DRXS "")
	set(USER_PROGRAM_STEPS "")
	set(PACKAGES ${DS_SOURCE_DIR}/libs/libcore/package.txt ${DS_SOURCE_DIR}/libs/libstd/package.txt ${DS_SOURCE_DIR}/libs/dcurses/package.txt ${DS_SOURCE_DIR}/libs/lumen/package.txt ${DS_SOURCE_DIR}/libs/libgfx/package.txt ${DS_SOURCE_DIR}/libs/libimg/package.txt ${DS_SOURCE_DIR}/libs/libblaze/package.txt ${DS_SOURCE_DIR}/libs/libterm/package.txt ${DS_SOURCE_DIR}/libs/dcurses-blaze/package.txt ${DS_SOURCE_DIR}/libs/libgui/package.txt ${DS_SOURCE_DIR}/machine/dragon-sdk/package.txt ${DS_SOURCE_DIR}/machine/bios/package.txt ${DS_SOURCE_DIR}/dragon-os/package.txt ${DS_SOURCE_DIR}/docs/dscript-doc/package.txt ${DS_SOURCE_DIR}/fonts/inter/package.txt ${DS_SOURCE_DIR}/fonts/hack/package.txt ${DS_SOURCE_DIR}/fonts/firacode/package.txt ${DS_SOURCE_DIR}/icons/blaze-icons/package.txt ${DS_SOURCE_DIR}/icons/symbolic-icons/package.txt)
	foreach(NAME ${DS_USER_PROGRAMS})
		set(DRX ${OUT}/programs/${NAME}.drx)
		string(MD5 DDS "dragon/${NAME}.drx")				# (the disassembly's name: the md5 of where it ends up)
		if(NAME STREQUAL "dinit")
			set(DISK_PATH /boot/dinit)
		else()
			set(DISK_PATH /bin/${NAME})
		endif()
		# "linking: static" in its package.txt (arc and dinit: they start whatever is in /lib, so they can
		# finish an update that the machine's end interrupted). dtools's source packages read it too.
		set(LINKING --dynamic)
		if(EXISTS ${DS_SOURCE_DIR}/user_programs/${NAME}/package.txt)
			file(STRINGS ${DS_SOURCE_DIR}/user_programs/${NAME}/package.txt STATIC_LINE REGEX "^linking:[ \t]*static")
			if(STATIC_LINE)
				set(LINKING "")
			endif()
		endif()
		ds_arch_of(${DS_SOURCE_DIR}/user_programs/${NAME}/package.txt PROGRAM_ARCH)
		# (A program that has something of the SDK in it is made again with it: disk, DFS.)
		set(PROGRAM_LIBS ${USER_LIBS})
		foreach(SOURCE ${DS_USER_PROGRAM_SOURCES_${NAME}})
			file(STRINGS ${SOURCE} USES_SDK REGEX "^#import\\(\"dragon-sdk\"")
			if(USES_SDK)
				list(APPEND PROGRAM_LIBS ${SDK})
			endif()
			file(STRINGS ${SOURCE} USES_DCURSES REGEX "^#import\\(\"dcurses\"")
			if(USES_DCURSES)
				list(APPEND PROGRAM_LIBS ${DCURSES} ${DCURSES_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_LUMEN REGEX "^#import\\(\"lumen\"")
			if(USES_LUMEN)
				list(APPEND PROGRAM_LIBS ${LUMEN} ${LUMEN_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_LIBGFX REGEX "^#import\\(\"libgfx\"")
			if(USES_LIBGFX)
				list(APPEND PROGRAM_LIBS ${LIBGFX} ${LIBGFX_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_LIBIMG REGEX "^#import\\(\"libimg\"")
			if(USES_LIBIMG)
				list(APPEND PROGRAM_LIBS ${LIBGFX} ${LIBGFX_DRL} ${LIBIMG} ${LIBIMG_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_LIBBLAZE REGEX "^#import\\(\"libblaze\"")
			if(USES_LIBBLAZE)
				list(APPEND PROGRAM_LIBS ${LIBGFX} ${LIBGFX_DRL} ${LIBBLAZE} ${LIBBLAZE_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_LIBTERM REGEX "^#import\\(\"libterm\"")
			if(USES_LIBTERM)
				list(APPEND PROGRAM_LIBS ${LIBGFX} ${LIBGFX_DRL} ${LIBBLAZE} ${LIBBLAZE_DRL} ${LIBTERM} ${LIBTERM_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_LIBPHOENIX REGEX "^#import\\(\"libphoenix\"")
			if(USES_LIBPHOENIX)
				list(APPEND PROGRAM_LIBS ${DCURSES} ${DCURSES_DRL} ${LUMEN} ${LUMEN_DRL} ${LIBPHOENIX} ${LIBPHOENIX_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_DCBLAZE REGEX "^#import\\(\"dcurses-blaze\"")
			if(USES_DCBLAZE)
				list(APPEND PROGRAM_LIBS ${DCURSES} ${DCURSES_DRL} ${LIBGFX} ${LIBGFX_DRL} ${LIBBLAZE} ${LIBBLAZE_DRL} ${LIBTERM} ${LIBTERM_DRL} ${DCBLAZE} ${DCBLAZE_DRL})
			endif()
			file(STRINGS ${SOURCE} USES_LIBGUI REGEX "^#import\\(\"libgui\"")
			if(USES_LIBGUI)
				list(APPEND PROGRAM_LIBS ${LIBGFX} ${LIBGFX_DRL} ${LIBIMG} ${LIBIMG_DRL} ${LIBBLAZE} ${LIBBLAZE_DRL} ${LIBGUI} ${LIBGUI_DRL})
			endif()
		endforeach()
		add_custom_command(
			OUTPUT ${DRX} ${OUT}/disassembly/${DDS}.dds
			COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/programs ${OUT}/disassembly
			COMMAND ${DSC} --source-root ${DS_SOURCE_DIR} ${DS_SOURCE_DIR}/user_programs/${NAME}/main.ds -L ${OUT}/lib ${LINKING} -o ${DRX}
																									-O --verbose --save-disassembly ${OUT}/disassembly/${DDS}.dds ${PROGRAM_ARCH} ${WA}
			DEPENDS ${DS_USER_PROGRAM_SOURCES_${NAME}} ${PROGRAM_LIBS} ${COMPILER_TARGET}
			WORKING_DIRECTORY ${DS_RUN_DIR}
			COMMENT "DScript (${MODE}): DragonOS program ${NAME} (${DISK_PATH})"
			VERBATIM)
		list(APPEND USER_PROGRAM_DRXS ${DRX})
		if(EXISTS ${DS_SOURCE_DIR}/user_programs/${NAME}/package.txt)
			list(APPEND PACKAGES ${DS_SOURCE_DIR}/user_programs/${NAME}/package.txt)
		endif()
		list(APPEND USER_PROGRAM_STEPS
			COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DRX} ${DS_RUN_DIR}/dragon/${NAME}.drx
			COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OUT}/disassembly/${DDS}.dds ${DS_RUN_DIR}/disassembly/
			COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put dragon/${NAME}.drx ${DISK_PATH})
		# Its package's "mode: /bin/sudo 4755" lines (setuid root), as arc would install it.
		if(EXISTS ${DS_SOURCE_DIR}/user_programs/${NAME}/package.txt)
			file(STRINGS ${DS_SOURCE_DIR}/user_programs/${NAME}/package.txt MODE_LINES REGEX "^mode:")
			foreach(MODE_LINE ${MODE_LINES})
				string(REGEX MATCH "^mode:[ \t]*([^ \t]+)[ \t]+([0-7]+)" FOUND "${MODE_LINE}")
				list(APPEND USER_PROGRAM_STEPS COMMAND ${DTOOLS} dfs dragon/disk.drd 2 chmod ${CMAKE_MATCH_2} ${CMAKE_MATCH_1})
			endforeach()
		endif()
	endforeach()

	# The man pages: each package's man/ folder (next to its package.txt), checked together (every link leads
	# somewhere: dtools man-check), then indexed into man/<package> for its package (install: man/<package> ->
	# /share/man/<package>) and the disk. The format: user_programs/man/man/man-format.man.
	set(MAN_FOLDERS "")
	set(MAN_PAGES "")
	# Each package's pages (its man/ folder) get their index there, next to them, when a page changed: the folder,
	# index and all, is what the package installs (install: <package>/man -> /share/man/<package>), so that its
	# source package has it as it is (dtools repo add copies it from the package's folder).
	set(MAN_STEPS COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/man)
	foreach(PACKAGE_TXT ${PACKAGES})
		get_filename_component(PACKAGE_DIR ${PACKAGE_TXT} DIRECTORY)
		if(IS_DIRECTORY ${PACKAGE_DIR}/man)
			file(STRINGS ${PACKAGE_TXT} PACKAGE_LINE REGEX "^package:")
			string(REGEX REPLACE "^package:[ \t]*" "" PACKAGE_NAME "${PACKAGE_LINE}")
			string(STRIP "${PACKAGE_NAME}" PACKAGE_NAME)
			file(GLOB PACKAGE_PAGES CONFIGURE_DEPENDS ${PACKAGE_DIR}/man/*.man)
			list(APPEND MAN_PAGES ${PACKAGE_PAGES})
			list(APPEND MAN_FOLDERS ${PACKAGE_DIR}/man)
			list(APPEND MAN_STEPS
				COMMAND ${DTOOLS} man-index ${PACKAGE_DIR}/man
				COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/${PACKAGE_NAME}/man
				COMMAND ${CMAKE_COMMAND} -E copy_directory ${PACKAGE_DIR}/man ${OUT}/${PACKAGE_NAME}/man
				COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/${PACKAGE_NAME}/man /share/man/${PACKAGE_NAME})
		endif()
	endforeach()
	# The graphical programs' app entries and icons: a package's app/ folder (next to its package.txt) has
	# <id>.app files (for blaze's dock and search: /share/apps) and <name>.qoi icons (/share/icons), copied to
	# <package>/app for the package (install: <package>/app/<file> -> ...) and put on the disk. The format:
	# user_programs/blaze/man/blaze-apps.man.
	file(GLOB HACK_FONTS CONFIGURE_DEPENDS ${DS_SOURCE_DIR}/fonts/hack/fonts/*.dft)
	set(HACK_FONT_STEPS "")
	foreach(FONT_FILE ${HACK_FONTS})
		get_filename_component(FONT_NAME ${FONT_FILE} NAME)
		list(APPEND HACK_FONT_STEPS COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/font-hack/fonts/${FONT_NAME} /share/fonts/${FONT_NAME})
	endforeach()
	set(APP_STEPS COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/apps COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/icons)
	foreach(PACKAGE_TXT ${PACKAGES})
		get_filename_component(PACKAGE_DIR ${PACKAGE_TXT} DIRECTORY)
		if(IS_DIRECTORY ${PACKAGE_DIR}/app)
			file(STRINGS ${PACKAGE_TXT} PACKAGE_LINE REGEX "^package:")
			string(REGEX REPLACE "^package:[ \t]*" "" PACKAGE_NAME "${PACKAGE_LINE}")
			string(STRIP "${PACKAGE_NAME}" PACKAGE_NAME)
			file(GLOB PACKAGE_APPS CONFIGURE_DEPENDS ${PACKAGE_DIR}/app/*.app)
			file(GLOB PACKAGE_ICONS CONFIGURE_DEPENDS ${PACKAGE_DIR}/app/*.qoi)
			list(APPEND APP_STEPS
				COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/${PACKAGE_NAME}/app
				COMMAND ${CMAKE_COMMAND} -E copy_directory ${PACKAGE_DIR}/app ${OUT}/${PACKAGE_NAME}/app)
			foreach(APP_FILE ${PACKAGE_APPS})
				get_filename_component(APP_NAME ${APP_FILE} NAME)
				list(APPEND APP_STEPS COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/${PACKAGE_NAME}/app/${APP_NAME} /share/apps/${APP_NAME})
			endforeach()
			foreach(ICON_FILE ${PACKAGE_ICONS})
				get_filename_component(ICON_NAME ${ICON_FILE} NAME)
				list(APPEND APP_STEPS COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/${PACKAGE_NAME}/app/${ICON_NAME} /share/icons/${ICON_NAME})
			endforeach()
		endif()
		# Files a package puts in /share: its share/ folder, copied to <package>/share (install:
		# <package>/share/<path> -> /share/<path>) and put on the disk a file at a time (folders of several
		# packages: Unicorn's context menu actions in /share/unicorn/actions).
		if(IS_DIRECTORY ${PACKAGE_DIR}/share)
			file(STRINGS ${PACKAGE_TXT} PACKAGE_LINE REGEX "^package:")
			string(REGEX REPLACE "^package:[ \t]*" "" PACKAGE_NAME "${PACKAGE_LINE}")
			string(STRIP "${PACKAGE_NAME}" PACKAGE_NAME)
			file(GLOB_RECURSE PACKAGE_SHARE CONFIGURE_DEPENDS RELATIVE ${PACKAGE_DIR}/share ${PACKAGE_DIR}/share/*)
			list(APPEND APP_STEPS
				COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/${PACKAGE_NAME}/share
				COMMAND ${CMAKE_COMMAND} -E copy_directory ${PACKAGE_DIR}/share ${OUT}/${PACKAGE_NAME}/share)
			foreach(SHARE_FILE ${PACKAGE_SHARE})
				get_filename_component(SHARE_DIR ${SHARE_FILE} DIRECTORY)
				list(APPEND APP_STEPS
					COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/${SHARE_DIR}
					COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/${PACKAGE_NAME}/share/${SHARE_FILE} /share/${SHARE_FILE})
			endforeach()
		endif()
		# A program's settings: its etc/ folder, copied to <package>/etc (install: <package>/etc/<file> ->
		# /etc/<file>), and put on the disk when it has none yet (what was changed there stays, as arc keeps it).
		if(IS_DIRECTORY ${PACKAGE_DIR}/etc AND NOT PACKAGE_DIR STREQUAL "${DS_SOURCE_DIR}/dragon-os")
			file(STRINGS ${PACKAGE_TXT} PACKAGE_LINE REGEX "^package:")
			string(REGEX REPLACE "^package:[ \t]*" "" PACKAGE_NAME "${PACKAGE_LINE}")
			string(STRIP "${PACKAGE_NAME}" PACKAGE_NAME)
			file(GLOB PACKAGE_ETC CONFIGURE_DEPENDS ${PACKAGE_DIR}/etc/*)
			list(APPEND APP_STEPS
				COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/${PACKAGE_NAME}/etc
				COMMAND ${CMAKE_COMMAND} -E copy_directory ${PACKAGE_DIR}/etc ${OUT}/${PACKAGE_NAME}/etc)
			foreach(ETC_FILE ${PACKAGE_ETC})
				get_filename_component(ETC_NAME ${ETC_FILE} NAME)
				list(APPEND APP_STEPS COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2
					-DFILE=${OUT}/${PACKAGE_NAME}/etc/${ETC_NAME} -DTARGET=/etc/${ETC_NAME} -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake)
			endforeach()
		endif()
	endforeach()
	# --cover: every public name of the libraries has its page or entry (a library's package has them in its man/;
	# libcore's and libstd's are in docs/dscript-doc, with the language's).
	if(MAN_FOLDERS)
		list(PREPEND MAN_STEPS COMMAND ${DTOOLS} man-check ${MAN_FOLDERS} --cover ${LIBCORE} --cover ${LIBSTD} --cover ${SDK}
			--cover ${DCURSES} --cover ${LUMEN} --cover ${LIBGFX} --cover ${LIBIMG} --cover ${LIBBLAZE} --cover ${LIBTERM} --cover ${DCBLAZE} --cover ${LIBGUI} --cover ${LIBPHOENIX})
	endif()

	# Always: the results where the runtime and the debugger look for them.
	add_custom_target(${TARGET}
		COMMAND ${CMAKE_COMMAND} -E make_directory ${DS_RUN_DIR}/ds/libs/libcore/lib ${DS_RUN_DIR}/ds/machine/dragon-sdk/lib ${DS_RUN_DIR}/ds/libs/libstd/lib ${DS_RUN_DIR}/ds/libs/dcurses/lib ${DS_RUN_DIR}/ds/libs/lumen/lib ${DS_RUN_DIR}/ds/libs/libgfx/lib ${DS_RUN_DIR}/ds/libs/libimg/lib ${DS_RUN_DIR}/ds/libs/libblaze/lib ${DS_RUN_DIR}/ds/libs/libterm/lib ${DS_RUN_DIR}/ds/libs/dcurses-blaze/lib ${DS_RUN_DIR}/ds/libs/libgui/lib ${DS_RUN_DIR}/ds/user_programs/phoenix/lib
																									${LIBS_EXTRA_DIR}/libs/libcore/lib ${LIBS_EXTRA_DIR}/machine/dragon-sdk/lib ${LIBS_EXTRA_DIR}/libs/libstd/lib ${LIBS_EXTRA_DIR}/libs/dcurses/lib ${LIBS_EXTRA_DIR}/libs/lumen/lib ${LIBS_EXTRA_DIR}/libs/libgfx/lib ${LIBS_EXTRA_DIR}/libs/libimg/lib ${LIBS_EXTRA_DIR}/libs/libblaze/lib ${LIBS_EXTRA_DIR}/libs/libterm/lib ${LIBS_EXTRA_DIR}/libs/dcurses-blaze/lib ${LIBS_EXTRA_DIR}/libs/libgui/lib ${LIBS_EXTRA_DIR}/user_programs/phoenix/lib
																									${DS_RUN_DIR}/dragon ${DS_RUN_DIR}/disassembly
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBCORE} ${DS_RUN_DIR}/ds/libs/libcore/lib/libcore.dlib
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDK} ${DS_RUN_DIR}/ds/machine/dragon-sdk/lib/dragon-sdk.dlib
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBSTD} ${DS_RUN_DIR}/ds/libs/libstd/lib/libstd.dlib
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBCORE} ${LIBS_EXTRA_DIR}/libs/libcore/lib/libcore.dlib 
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDK} ${LIBS_EXTRA_DIR}/machine/dragon-sdk/lib/dragon-sdk.dlib
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBSTD} ${LIBS_EXTRA_DIR}/libs/libstd/lib/libstd.dlib
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBCORE_DRL} ${DS_RUN_DIR}/ds/libs/libcore/lib/libcore.drl
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBSTD_DRL} ${DS_RUN_DIR}/ds/libs/libstd/lib/libstd.drl
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBCORE_DRL} ${LIBS_EXTRA_DIR}/libs/libcore/lib/libcore.drl
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBSTD_DRL} ${LIBS_EXTRA_DIR}/libs/libstd/lib/libstd.drl
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DCURSES} ${DCURSES_DRL} ${DS_RUN_DIR}/ds/libs/dcurses/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DCURSES} ${DCURSES_DRL} ${LIBS_EXTRA_DIR}/libs/dcurses/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LUMEN} ${LUMEN_DRL} ${DS_RUN_DIR}/ds/libs/lumen/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LUMEN} ${LUMEN_DRL} ${LIBS_EXTRA_DIR}/libs/lumen/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBGFX} ${LIBGFX_DRL} ${DS_RUN_DIR}/ds/libs/libgfx/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBGFX} ${LIBGFX_DRL} ${LIBS_EXTRA_DIR}/libs/libgfx/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBIMG} ${LIBIMG_DRL} ${DS_RUN_DIR}/ds/libs/libimg/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBIMG} ${LIBIMG_DRL} ${LIBS_EXTRA_DIR}/libs/libimg/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBBLAZE} ${LIBBLAZE_DRL} ${DS_RUN_DIR}/ds/libs/libblaze/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBBLAZE} ${LIBBLAZE_DRL} ${LIBS_EXTRA_DIR}/libs/libblaze/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBTERM} ${LIBTERM_DRL} ${DS_RUN_DIR}/ds/libs/libterm/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBTERM} ${LIBTERM_DRL} ${LIBS_EXTRA_DIR}/libs/libterm/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DCBLAZE} ${DCBLAZE_DRL} ${DS_RUN_DIR}/ds/libs/dcurses-blaze/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DCBLAZE} ${DCBLAZE_DRL} ${LIBS_EXTRA_DIR}/libs/dcurses-blaze/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBGUI} ${LIBGUI_DRL} ${DS_RUN_DIR}/ds/libs/libgui/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBGUI} ${LIBGUI_DRL} ${LIBS_EXTRA_DIR}/libs/libgui/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBPHOENIX} ${LIBPHOENIX_DRL} ${DS_RUN_DIR}/ds/user_programs/phoenix/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LIBPHOENIX} ${LIBPHOENIX_DRL} ${LIBS_EXTRA_DIR}/user_programs/phoenix/lib/
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OUT}/bios.bin ${DS_RUN_DIR}/dragon/bios.bin
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OUT}/drake.bin ${DS_RUN_DIR}/dragon/drake.bin
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OUT}/dragon-os.bin ${DS_RUN_DIR}/dragon/dragon-os.bin
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OUT}/disassembly/${DS_BIOS_DDS}.dds
																									${OUT}/disassembly/${DS_DRAKE_DDS}.dds
																									${OUT}/disassembly/${DS_DRAGON_OS_DDS}.dds
																									${OUT}/disassembly/${DS_LIBCORE_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LIBSTD_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_DCURSES_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LUMEN_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LIBGFX_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LIBIMG_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LIBBLAZE_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LIBTERM_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_DCBLAZE_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LIBGUI_DRL_DDS}.dds
																									${OUT}/disassembly/${DS_LIBPHOENIX_DRL_DDS}.dds
																									${DS_RUN_DIR}/disassembly/
		# Drake's package files (drake/), and Drake on the system's partition, which the init partition names.
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/drake
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OUT}/drake.bin ${OUT}/drake/drake.drx
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DS_SOURCE_DIR}/machine/drake/config.cfg ${OUT}/drake/config.cfg
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /boot/drake
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/drake/drake.drx /boot/drake/drake.drx
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DFILE=${OUT}/drake/config.cfg -DTARGET=/boot/drake/config.cfg -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DINIT=1 -DSYSTEM=2 -DNAME=DragonOS -DWORK=${OUT} -P ${CMAKE_SOURCE_DIR}/cmake/InitBootCfg.cmake
		COMMAND ${CMAKE_COMMAND} -DKERNEL=${OUT}/dragon-os.bin -DSOURCE=${DS_SOURCE_DIR}/dragon-os -DOUT=${OUT}/kernel -P ${CMAKE_SOURCE_DIR}/cmake/KernelPackage.cmake
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /lib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBCORE_DRL} /lib/libcore.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBSTD_DRL} /lib/libstd.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${DCURSES_DRL} /lib/dcurses.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libcore.dlib /lib/libcore.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libstd.dlib /lib/libstd.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/dcurses.dlib /lib/dcurses.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LUMEN_DRL} /lib/lumen.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/lumen.dlib /lib/lumen.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBGFX_DRL} /lib/libgfx.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libgfx.dlib /lib/libgfx.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBIMG_DRL} /lib/libimg.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libimg.dlib /lib/libimg.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBBLAZE_DRL} /lib/libblaze.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libblaze.dlib /lib/libblaze.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBTERM_DRL} /lib/libterm.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libterm.dlib /lib/libterm.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${DCBLAZE_DRL} /lib/dcurses-blaze.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/dcurses-blaze.dlib /lib/dcurses-blaze.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBGUI_DRL} /lib/libgui.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libgui.dlib /lib/libgui.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${LIBPHOENIX_DRL} /lib/libphoenix.drl
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/libphoenix.dlib /lib/libphoenix.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/lib/guest/dragon-sdk.dlib /lib/dragon-sdk.dlib
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /boot/firmware
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/bios/bios.bin /boot/firmware/bios.bin
		# dcurses's themes (its package takes them from here).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/dcurses
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/dcurses/themes
		COMMAND ${CMAKE_COMMAND} -E copy ${DS_DCURSES_THEMES} ${OUT}/dcurses/themes/
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/dcurses
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/dcurses/themes /share/dcurses/themes
		# lumen's languages and color schemes (its package takes them from here).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/lumen
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/lumen/languages ${OUT}/lumen/schemes
		COMMAND ${CMAKE_COMMAND} -E copy ${DS_LUMEN_LANGUAGES} ${OUT}/lumen/languages/
		COMMAND ${CMAKE_COMMAND} -E copy ${DS_LUMEN_SCHEMES} ${OUT}/lumen/schemes/
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/lumen
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/lumen/languages /share/lumen/languages
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/lumen/schemes /share/lumen/schemes
		# infofetch's logo (its package takes it from here).
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/infofetch
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DS_SOURCE_DIR}/user_programs/infofetch/logo.txt ${OUT}/infofetch/logo.txt
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/infofetch
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/infofetch/logo.txt /share/infofetch/logo.txt
		# gfxdemo's texture, a QOI file (made by dtools image; its package takes it from here).
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/gfxdemo
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DS_SOURCE_DIR}/user_programs/gfxdemo/texture.qoi ${OUT}/gfxdemo/texture.qoi
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/gfxdemo
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/gfxdemo/texture.qoi /share/gfxdemo/texture.qoi
		# guidemo's own theme file (its package takes it from here).
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/guidemo
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DS_SOURCE_DIR}/user_programs/guidemo/demo.theme ${OUT}/guidemo/demo.theme
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/guidemo
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/guidemo/demo.theme /share/guidemo/demo.theme
		# The Inter fonts (made by fonts/inter/make.sh; the font-inter package takes them from here).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/font-inter
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/font-inter
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/fonts/inter/fonts ${OUT}/font-inter/fonts
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DS_SOURCE_DIR}/fonts/inter/OFL.txt ${OUT}/font-inter/OFL.txt
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/font-inter/fonts /share/fonts
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/fonts/licenses
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/font-inter/OFL.txt /share/fonts/licenses/inter.txt
		# The Hack fonts, the terminal's (made by fonts/hack/make.sh; the font-hack package takes them from here).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/font-hack
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/font-hack
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/fonts/hack/fonts ${OUT}/font-hack/fonts
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DS_SOURCE_DIR}/fonts/hack/LICENSE.txt ${OUT}/font-hack/LICENSE.txt
		${HACK_FONT_STEPS}
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/font-hack/LICENSE.txt /share/fonts/licenses/hack.txt
		# The Fira Code fonts, text and the terminal's (made by fonts/firacode/make.sh; the font-firacode
		# package takes them from here; /etc/fonts.conf chooses them).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/font-firacode
		COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}/font-firacode
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/fonts/firacode/fonts ${OUT}/font-firacode/fonts
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DS_SOURCE_DIR}/fonts/firacode/OFL.txt ${OUT}/font-firacode/OFL.txt
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/font-firacode/fonts /share/fonts
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/font-firacode/OFL.txt /share/fonts/licenses/firacode.txt
		# The apps' icons (the blaze-icons package takes them from here: every .qoi of icons/blaze-icons/icons).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/blaze-icons/icons
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/icons/blaze-icons/icons ${OUT}/blaze-icons/icons
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/icons
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/blaze-icons/icons /share/icons
		# The symbolic icons (the symbolic-icons package takes them from here: icons/16 and icons/24, drawn by
		# its scripts/draw.py).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/symbolic-icons/icons
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/icons/symbolic-icons/icons ${OUT}/symbolic-icons/icons
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/icons/symbolic
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/symbolic-icons/icons /share/icons/symbolic
		# blaze's themes (its package takes them from here).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/blaze/themes
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/user_programs/blaze/themes ${OUT}/blaze/themes
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/blaze
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/blaze/themes /share/blaze/themes
		# blaze's settings, the system's defaults (blaze.cfg, dock.cfg; the user's in ~/config/blaze go over them).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/blaze/settings
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/user_programs/blaze/settings ${OUT}/blaze/settings
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/blaze/settings/blaze.cfg /share/blaze/blaze.cfg
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/blaze/settings/dock.cfg /share/blaze/dock.cfg
		# The terminal's settings, the system's (terminal.cfg; the user's in ~/config/terminal goes over it).
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/terminal/settings
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${DS_SOURCE_DIR}/user_programs/terminal/settings ${OUT}/terminal/settings
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /share/terminal
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put ${OUT}/terminal/settings/terminal.cfg /share/terminal/terminal.cfg
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /bin
		${USER_PROGRAM_STEPS}
		${MAN_STEPS}
		${APP_STEPS}
		# What arc (the package manager) knows about them.
		COMMAND ${CMAKE_COMMAND} -E rm -rf ${OUT}/packages
		COMMAND ${DTOOLS} repo unpack ${OUT}/packages ${PACKAGES} --from ${OUT}
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DKERNELS=${OUT}/kernel/kernels -DRECORD=${OUT}/packages/arc/installed/kernel -P ${CMAKE_SOURCE_DIR}/cmake/PutKernel.cmake
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 put -r ${OUT}/packages/arc /arc
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DFILE=${DS_SOURCE_DIR}/user_programs/arc/repos.txt -DTARGET=/arc/repos -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake
		COMMAND ${DTOOLS} dfs dragon/disk.drd 2 mkdir -p /etc
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DFILE=${OUT}/kernel/etc/cmdline -DTARGET=/etc/cmdline -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DFILE=${OUT}/kernel/etc/passwd -DTARGET=/etc/passwd -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DFILE=${OUT}/kernel/etc/group -DTARGET=/etc/group -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DFILE=${OUT}/kernel/etc/sudoers -DTARGET=/etc/sudoers -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DFILE=${OUT}/kernel/etc/login.cfg -DTARGET=/etc/login.cfg -P ${CMAKE_SOURCE_DIR}/cmake/PutIfMissing.cmake
		COMMAND ${CMAKE_COMMAND} -DDTOOLS=${DTOOLS} -DIMAGE=dragon/disk.drd -DPARTITION=2 -DUSER=${DS_DISK_USER} -DWORK=${OUT} -P ${CMAKE_SOURCE_DIR}/cmake/DiskUser.cmake
		DEPENDS ${LIBCORE} ${SDK} ${LIBSTD} ${LIBCORE_DRL} ${LIBSTD_DRL} ${DCURSES} ${DCURSES_DRL} ${LUMEN} ${LUMEN_DRL} ${LIBGFX} ${LIBGFX_DRL} ${LIBIMG} ${LIBIMG_DRL} ${LIBBLAZE} ${LIBBLAZE_DRL} ${LIBTERM} ${LIBTERM_DRL} ${DCBLAZE} ${DCBLAZE_DRL} ${LIBGUI} ${LIBGUI_DRL} ${LIBPHOENIX} ${LIBPHOENIX_DRL} ${GUEST_DLIBS} ${OUT}/bios.bin ${OUT}/bios/bios.bin ${OUT}/drake.bin ${OUT}/dragon-os.bin
																									${USER_PROGRAM_DRXS} ${TOOLS_TARGET}
		WORKING_DIRECTORY ${DS_RUN_DIR}
		COMMENT "DScript (${MODE}): BIOS, Drake, DragonOS and its programs in place"
		VERBATIM)
endfunction()

ds_add_env(ds_env release "")
ds_add_env(ds_env_debug debug "-D")
ds_add_env(ds_env_debug_verbose debug-verbose "-D,--verbose-full")
