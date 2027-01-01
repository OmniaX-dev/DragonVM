#Variables
#-----------------------------------------------------------------------------------------
set(PROJ_NAME DragonVM)
set(MAJOR_VER 0)
set(MINOR_VER 7)
#-----------------------------------------------------------------------------------------

#Setup
#-----------------------------------------------------------------------------------------
set(CMAKE_CXX_COMPILER "clang++")
set(CMAKE_C_COMPILER "clang")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
cmake_minimum_required(VERSION 3.18)
project(${PROJ_NAME} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
file(STRINGS "./other/build.nr" BUILD_NUMBER)
#-----------------------------------------------------------------------------------------

message("** Building ${PROJ_NAME} ${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	message(STATUS "Debug Configuration")
elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
	message(STATUS "Release Configuration")
endif()

#Sources
#-----------------------------------------------------------------------------------------
list(APPEND INCLUDE_DIRS
	${CMAKE_CURRENT_LIST_DIR}/src
)
# The windows that the debugger and the client share (disks, partitions, files, CMOS), and what they need.
list(APPEND GUI_TOOLS_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/gui/Theme.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/gui/ListView.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/gui/DiskWidgets.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/gui/KeyboardNavigation.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/gui/DiskManager.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/gui/PartitionManager.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/gui/DfsBrowser.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/gui/CMOSManager.cpp
)
list(APPEND RUNTIME_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/runtime_main.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/DragonRuntime.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/BiosFlash.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/ConfigLoader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/AppPaths.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/MachineLock.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/RuntimeWindow.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualCPU.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualRAM.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/MemoryMapper.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualIODevices.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SerialPort.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SerialBackends.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkCard.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/CryptoDevice.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/ClipboardDevice.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SharedFolder.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/HostCall.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkPolicy.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkBackends.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/Text16Console.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualHardDrive.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualDisplay.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPU.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Rasterizer.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Texture.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPUShaders.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Shader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/ShaderAsm.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/CPUExtensions.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/tools/Utils.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/GlobalData.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/LegacyOstdSerial.cpp
)
list(APPEND DEBUGGER_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/debugger_main.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/DisassemblyLoader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/History.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/Debugger.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/BreakpointSpecs.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/DebuggerDisplay.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/DisassemblyView.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/DebuggerWidgets.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/debugger/DebuggerWindow.cpp
	${GUI_TOOLS_SOURCE_FILES}

	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualCPU.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualRAM.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/MemoryMapper.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualIODevices.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SerialPort.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SerialBackends.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkCard.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/CryptoDevice.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/ClipboardDevice.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SharedFolder.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/HostCall.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkPolicy.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkBackends.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/Text16Console.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualHardDrive.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualDisplay.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPU.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Rasterizer.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Texture.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPUShaders.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Shader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/ShaderAsm.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/CPUExtensions.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/runtime/DragonRuntime.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/BiosFlash.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/ConfigLoader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/AppPaths.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/MachineLock.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/assembler/Assembler.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/AsmCode.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/IncludePreprocessor.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Files.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/DASMApp.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/tools/Utils.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/GlobalData.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/LegacyOstdSerial.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Tools.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsGfx.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsFont.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsBios.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsMan.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsDfs.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsRepo.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Arcane.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/storage/Disk.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/PartitionTable.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DPT.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/FileSystem.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DFS.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DfsVolume.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCore.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCheck.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsResize.cpp
)
# The client without its windows (also in its test).
list(APPEND CLIENT_MODEL_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/client/MachineFile.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/client/MachineLibrary.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/client/ChildProcess.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/ConfigLoader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/AppPaths.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/MachineLock.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/Disk.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualHardDrive.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/LegacyOstdSerial.cpp
)
list(APPEND CLIENT_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/client/client_main.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/client/ClientWidgets.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/client/ClientWindow.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/client/SettingsWindow.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/client/NewMachineWindow.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/client/RepositoryWindow.cpp
	${CLIENT_MODEL_SOURCE_FILES}
	${GUI_TOOLS_SOURCE_FILES}

	${CMAKE_CURRENT_LIST_DIR}/src/tools/Arcane.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/PartitionTable.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DPT.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/FileSystem.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DFS.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DfsVolume.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCore.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCheck.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsResize.cpp
)
list(APPEND ASSEMBLER_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/assembler_main.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/Assembler.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/AsmCode.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/IncludePreprocessor.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Files.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/DASMApp.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualHardDrive.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/tools/Utils.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/LegacyOstdSerial.cpp
)
list(APPEND COMPILER_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/compiler/dsc_main.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/HostCallClient.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/compiler/Lexer.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/compiler/Preprocessor.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/compiler/Parser.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/compiler/Types.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/compiler/CodeGen.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/compiler/ShaderGen.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/assembler/Assembler.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/AsmCode.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/IncludePreprocessor.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Files.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/assembler/DASMApp.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualHardDrive.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/tools/Utils.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/LegacyOstdSerial.cpp
)
list(APPEND HEADLESS_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/drun_main.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/DragonRuntime.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/BiosFlash.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/ConfigLoader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/AppPaths.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/runtime/MachineLock.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualCPU.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualRAM.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/MemoryMapper.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualIODevices.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SerialPort.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SerialBackends.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkCard.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/CryptoDevice.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/ClipboardDevice.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/SharedFolder.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/HostCall.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkPolicy.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkBackends.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/Text16Console.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualHardDrive.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualDisplay.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPU.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Rasterizer.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Texture.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPUShaders.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Shader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/ShaderAsm.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/CPUExtensions.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/tools/Utils.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/GlobalData.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/LegacyOstdSerial.cpp
)
list(APPEND TOOLS_SOURCE_FILES
	${CMAKE_CURRENT_LIST_DIR}/src/tools/tools_main.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/BiosFlash.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/HostCallClient.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Files.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Utils.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Tools.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsGfx.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsFont.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsBios.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsMan.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsDfs.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/ToolsRepo.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/Arcane.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/tools/LegacyOstdSerial.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/ShaderAsm.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/hardware/VirtualHardDrive.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/debugger/DisassemblyLoader.cpp

	${CMAKE_CURRENT_LIST_DIR}/src/storage/Disk.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/PartitionTable.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DPT.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/FileSystem.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DFS.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/DfsVolume.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCore.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCheck.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsResize.cpp
)
#-----------------------------------------------------------------------------------------

#Targets
#-----------------------------------------------------------------------------------------
set(RUNTIME_TARGET dvm)
add_executable(${RUNTIME_TARGET} ${RUNTIME_SOURCE_FILES})
if(WIN32)
	target_sources(${RUNTIME_TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/other/dvm_appIcon.rc")
endif()
target_include_directories(${RUNTIME_TARGET} PUBLIC ${INCLUDE_DIRS})


set(DEBUGGER_TARGET ddb)
add_executable(${DEBUGGER_TARGET} ${DEBUGGER_SOURCE_FILES})
if(WIN32)
	target_sources(${DEBUGGER_TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/other/ddb_appIcon.rc")
endif()
target_include_directories(${DEBUGGER_TARGET} PUBLIC ${INCLUDE_DIRS})


# dragonvm: the client (the machines' list, their settings, the disk tools).
set(CLIENT_TARGET dragonvm)
add_executable(${CLIENT_TARGET} ${CLIENT_SOURCE_FILES})
if(WIN32)
	target_sources(${CLIENT_TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/other/dvm_appIcon.rc")
endif()
target_include_directories(${CLIENT_TARGET} PUBLIC ${INCLUDE_DIRS})

# client_test: machine files, the machines' folder, the locks.
add_executable(client_test ${CMAKE_CURRENT_LIST_DIR}/tests/client/client_test.cpp ${CLIENT_MODEL_SOURCE_FILES})
target_include_directories(client_test PUBLIC ${INCLUDE_DIRS})


set(ASSEMBLER_TARGET dasm)
add_executable(${ASSEMBLER_TARGET} ${ASSEMBLER_SOURCE_FILES})
if(WIN32)
	target_sources(${ASSEMBLER_TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/other/dasm_appIcon.rc")
endif()
target_include_directories(${ASSEMBLER_TARGET} PUBLIC ${INCLUDE_DIRS})


set(TOOLS_TARGET dtools)
add_executable(${TOOLS_TARGET} ${TOOLS_SOURCE_FILES})
if(WIN32)
	target_sources(${TOOLS_TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/other/dtools_appIcon.rc")
endif()
target_include_directories(${TOOLS_TARGET} PUBLIC ${INCLUDE_DIRS})

set(COMPILER_TARGET dsc)
add_executable(${COMPILER_TARGET} ${COMPILER_SOURCE_FILES})
target_include_directories(${COMPILER_TARGET} PUBLIC ${INCLUDE_DIRS})

# dsls: the DScript language server (the compiler without the assembler).
# (Not on Windows: each check is a fork of it.)
if(NOT WIN32)
	set(LSP_TARGET dsls)
	add_executable(${LSP_TARGET}
		${CMAKE_CURRENT_LIST_DIR}/src/lsp/dsls_main.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/compiler/Lexer.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/compiler/Preprocessor.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/compiler/Parser.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/compiler/Types.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/compiler/CodeGen.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/compiler/ShaderGen.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/tools/Files.cpp
		${CMAKE_CURRENT_LIST_DIR}/src/tools/HostCallClient.cpp
	)
	target_include_directories(${LSP_TARGET} PUBLIC ${INCLUDE_DIRS})
endif()

# dfs_test: the DFS core's tests (on a disk in memory, no ostd).
add_executable(dfs_test
	${CMAKE_CURRENT_LIST_DIR}/tests/dfs/dfs_test.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCore.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCheck.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsResize.cpp
)

# gpu_test: the video card's GPU and its drawing (on memory of its own, no ostd).
add_executable(gpu_test
	${CMAKE_CURRENT_LIST_DIR}/tests/gpu/gpu_test.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPU.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Rasterizer.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Texture.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/GPUShaders.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/Shader.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/gpu/ShaderAsm.cpp
)

# net_policy_test: what the network card lets the guest reach (no ostd, no network).
add_executable(net_policy_test
	${CMAKE_CURRENT_LIST_DIR}/tests/net/net_policy_test.cpp
	${CMAKE_CURRENT_LIST_DIR}/src/hardware/NetworkPolicy.cpp
)

# The DFS core is the portable subset (it's ported to DScript): no exceptions, no RTTI.
set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/src/storage/dfs/DfsCore.cpp PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fno-rtti;-Wall;-Wextra")

set(HEADLESS_TARGET drun)
add_executable(${HEADLESS_TARGET} ${HEADLESS_SOURCE_FILES})
target_include_directories(${HEADLESS_TARGET} PUBLIC ${INCLUDE_DIRS})

target_compile_definitions(${COMPILER_TARGET} PUBLIC  BUILD_NR=${BUILD_NUMBER} MAJ_V=${MAJOR_VER} MIN_V=${MINOR_VER} VERSION_STR="${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")
target_compile_definitions(${HEADLESS_TARGET} PUBLIC  BUILD_NR=${BUILD_NUMBER} MAJ_V=${MAJOR_VER} MIN_V=${MINOR_VER} VERSION_STR="${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")
target_compile_definitions(${RUNTIME_TARGET} PUBLIC  BUILD_NR=${BUILD_NUMBER} MAJ_V=${MAJOR_VER} MIN_V=${MINOR_VER} VERSION_STR="${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")
target_compile_definitions(${DEBUGGER_TARGET} PUBLIC  BUILD_NR=${BUILD_NUMBER} MAJ_V=${MAJOR_VER} MIN_V=${MINOR_VER} VERSION_STR="${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")
target_compile_definitions(${CLIENT_TARGET} PUBLIC  BUILD_NR=${BUILD_NUMBER} MAJ_V=${MAJOR_VER} MIN_V=${MINOR_VER} VERSION_STR="${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")
target_compile_definitions(${ASSEMBLER_TARGET} PUBLIC  BUILD_NR=${BUILD_NUMBER} MAJ_V=${MAJOR_VER} MIN_V=${MINOR_VER} VERSION_STR="${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")
target_compile_definitions(${TOOLS_TARGET} PUBLIC  BUILD_NR=${BUILD_NUMBER} MAJ_V=${MAJOR_VER} MIN_V=${MINOR_VER} VERSION_STR="${MAJOR_VER}.${MINOR_VER}.${BUILD_NUMBER}")


if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	target_compile_definitions(${RUNTIME_TARGET} PUBLIC BUILD_CONFIG_DEBUG)
	target_compile_definitions(${DEBUGGER_TARGET} PUBLIC BUILD_CONFIG_DEBUG)
	target_compile_definitions(${CLIENT_TARGET} PUBLIC BUILD_CONFIG_DEBUG)
	target_compile_definitions(${ASSEMBLER_TARGET} PUBLIC BUILD_CONFIG_DEBUG)
	target_compile_definitions(${TOOLS_TARGET} PUBLIC BUILD_CONFIG_DEBUG)
	add_compile_options(-O3 -MMD -MP -Wall -ggdb)
elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
	target_compile_definitions(${RUNTIME_TARGET} PUBLIC BUILD_CONFIG_RELEASE)
	target_compile_definitions(${DEBUGGER_TARGET} PUBLIC BUILD_CONFIG_RELEASE)
	target_compile_definitions(${CLIENT_TARGET} PUBLIC BUILD_CONFIG_RELEASE)
	target_compile_definitions(${ASSEMBLER_TARGET} PUBLIC BUILD_CONFIG_RELEASE)
	target_compile_definitions(${TOOLS_TARGET} PUBLIC BUILD_CONFIG_RELEASE)
	add_compile_options(-MMD -MP -Wall)
endif()

# (No console window with them. The others are command line tools: they need it.)
if(WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Release")
	set_target_properties(${RUNTIME_TARGET} PROPERTIES
								WIN32_EXECUTABLE TRUE
				)
	set_target_properties(${DEBUGGER_TARGET} PROPERTIES
								WIN32_EXECUTABLE TRUE
				)
	set_target_properties(${CLIENT_TARGET} PROPERTIES
								WIN32_EXECUTABLE TRUE
				)
endif()
#-----------------------------------------------------------------------------------------

#Linking
#-----------------------------------------------------------------------------------------
if (WIN32)
	target_link_libraries(${RUNTIME_TARGET} mingw32)
	target_link_libraries(${ASSEMBLER_TARGET} mingw32)
	target_link_libraries(${TOOLS_TARGET} mingw32)
	target_link_libraries(${DEBUGGER_TARGET} mingw32)
	target_link_libraries(${CLIENT_TARGET} mingw32)
	target_link_libraries(client_test mingw32)
endif (WIN32)

if (APPLE)
	# Homebrew's libraries, and the Omnia framework (its ./build -i: the headers in /usr/local/include,
	# the libraries in Homebrew's lib).
	execute_process(COMMAND brew --prefix OUTPUT_VARIABLE BREW_PREFIX OUTPUT_STRIP_TRAILING_WHITESPACE)
	execute_process(COMMAND brew --prefix openssl@3 OUTPUT_VARIABLE BREW_OPENSSL OUTPUT_STRIP_TRAILING_WHITESPACE)
	if (NOT BREW_PREFIX)
		message(FATAL_ERROR "Homebrew not found: run ./build dependencies")
	endif()
	set(OPENSSL_ROOT_DIR ${BREW_OPENSSL})		# (Homebrew doesn't link it: macOS has its own)
	foreach(TARGET ${RUNTIME_TARGET} ${DEBUGGER_TARGET} ${CLIENT_TARGET} client_test ${ASSEMBLER_TARGET} ${TOOLS_TARGET} ${COMPILER_TARGET} ${LSP_TARGET} ${HEADLESS_TARGET})
		target_include_directories(${TARGET} PRIVATE /usr/local/include ${BREW_PREFIX}/include)
		target_link_directories(${TARGET} PRIVATE ${BREW_PREFIX}/lib)
	endforeach()
	set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-rpath,@loader_path -Wl,-rpath,${BREW_PREFIX}/lib")
elseif (UNIX)
	set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-rpath,'$ORIGIN',-rpath,/usr/lib"					)
	foreach(TARGET ${RUNTIME_TARGET} ${DEBUGGER_TARGET} ${CLIENT_TARGET} client_test ${ASSEMBLER_TARGET} ${TOOLS_TARGET} ${COMPILER_TARGET} ${HEADLESS_TARGET})
		target_link_libraries(${TARGET} xcb xcb-randr boost_regex)
	endforeach()
endif ()

target_link_libraries(${RUNTIME_TARGET} SDL3 SDL3_image)
target_link_libraries(${DEBUGGER_TARGET} SDL3 SDL3_image SDL3_ttf)
target_link_libraries(${CLIENT_TARGET} SDL3 SDL3_image)
target_link_libraries(client_test SDL3)

# (osnd: the serial port's MIDI input, dtools midi-devices)
target_link_libraries(${RUNTIME_TARGET} ostd ogfx osnd)
target_link_libraries(${DEBUGGER_TARGET} ostd ogfx osnd)
target_link_libraries(${CLIENT_TARGET} ostd ogfx osnd)
target_link_libraries(client_test ostd)
target_link_libraries(${ASSEMBLER_TARGET} ostd)
target_link_libraries(${TOOLS_TARGET} SDL3 SDL3_image SDL3_ttf ostd osnd)
# dtools font: FreeType and HarfBuzz, when both are there, make version 2 fonts (glyphs at fractions of
# pixels, kerning, blended in linear light); without them, version 1 (SDL_ttf alone).
find_package(Freetype QUIET)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
	pkg_check_modules(HARFBUZZ QUIET harfbuzz)
endif()
if(FREETYPE_FOUND AND HARFBUZZ_FOUND)
	target_compile_definitions(${TOOLS_TARGET} PRIVATE DTOOLS_FREETYPE=1)
	target_include_directories(${TOOLS_TARGET} PRIVATE ${FREETYPE_INCLUDE_DIRS} ${HARFBUZZ_INCLUDE_DIRS})
	target_link_directories(${TOOLS_TARGET} PRIVATE ${HARFBUZZ_LIBRARY_DIRS})
	target_link_libraries(${TOOLS_TARGET} ${FREETYPE_LIBRARIES} ${HARFBUZZ_LIBRARIES})
else()
	message(STATUS "dtools font: no FreeType or HarfBuzz: version 1 fonts only")
endif()
target_link_libraries(${COMPILER_TARGET} ostd)
target_link_libraries(${HEADLESS_TARGET} SDL3 SDL3_image ostd ogfx osnd)

# libcurl: the network card's requests.
find_package(CURL 7.85 REQUIRED)
target_link_libraries(${RUNTIME_TARGET} CURL::libcurl)
target_link_libraries(${DEBUGGER_TARGET} CURL::libcurl)
target_link_libraries(${HEADLESS_TARGET} CURL::libcurl)

# libcrypto: the crypto device (SHA-256, Ed25519), and the package repositories (dtools repo).
find_package(OpenSSL 1.1.1 REQUIRED)
target_link_libraries(${RUNTIME_TARGET} OpenSSL::Crypto)
target_link_libraries(${DEBUGGER_TARGET} OpenSSL::Crypto)
target_link_libraries(${CLIENT_TARGET} OpenSSL::Crypto)
target_link_libraries(${HEADLESS_TARGET} OpenSSL::Crypto)
target_link_libraries(${TOOLS_TARGET} OpenSSL::Crypto)
if (WIN32)
	target_link_libraries(${RUNTIME_TARGET} ws2_32)
	target_link_libraries(${DEBUGGER_TARGET} ws2_32)
	target_link_libraries(${HEADLESS_TARGET} ws2_32)
	target_link_libraries(net_policy_test ws2_32)
endif()
#-----------------------------------------------------------------------------------------

# The DScript projects (SDK, BIOS, Drake, kernel0): make ds_env / ds_env_debug / ds_env_debug_verbose
include(${CMAKE_CURRENT_LIST_DIR}/cmake/DScript.cmake)
