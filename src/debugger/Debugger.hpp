#pragma once

#include <ostd/io/IOHandlers.hpp>
#include <chrono>
#include <set>
#include <map>
#include <unordered_map>
#include "../assembler/Assembler.hpp"
#include "../hardware/VirtualCPU.hpp"
#include "../hardware/VirtualIODevices.hpp"
#include "History.hpp"
#include "DisassemblyLoader.hpp"

namespace dragon
{
	namespace hw { class VirtualDisplay; }
	using debugger::History;
	typedef std::vector<dragon::code::Assembler::tDisassemblyLine> DisassemblyList;

	// ============================================================================
	// Debugger — the machine under control: running, stepping (into / over / out,
	// forwards and backwards in time), breakpoints, tracked data, the call trace
	// and the console commands (the old TUI debugger's, plus new ones).
	//
	// The machine runs in slices (update(), from the window's loop), at the
	// configured clock speed or as fast as possible. Every cycle is recorded in the
	// History (see History.hpp), so the machine can be stepped back, run backwards
	// to a breakpoint, or moved to any recorded cycle; stepping forwards over
	// recorded cycles replays them (the future is kept until the machine executes
	// something different, or something is edited).
	//
	// One cycle (step_machine()): the CPU executes one instruction, the display
	// handles its video signal (and redraws every cyclesPerRedraw cycles), the disk
	// controller does its step; then the cycle is recorded and the stop conditions
	// are checked (breakpoints, debug_break, halt, errors, tracked data changes,
	// step over / out targets).
	//
	// No widgets here: the window (DebuggerWindow) shows the state, and the views
	// are printed by Debugger::Display (the old TUI printers) into any
	// ostd::OutputHandlerBase, e.g. a RichTextOutputHandler.
	// ============================================================================
	class Debugger
	{
		public: struct tCommandLineArgs
		{
			inline tCommandLineArgs(void) {  }
			String machine_config_path = "";
			bool verbose_load = false;
			bool force_load = false;
			bool step_exec = true;
			bool track_step_diff = true;
			bool auto_start_debug = false;
			bool hide_virtual_display = false;
			bool track_call_stack = true;
			bool auto_track_all_data_symbols = true;
			bool max_speed = false;
			u64 history_limit_mb = History::DefaultMemoryLimit / (1024 * 1024);
			String force_load_file = "";
			u32 force_load_mem_offset = 0x00;
			// Console commands run at the start, ';' separated (each one once the machine stopped).
			String exec_commands = "";
		};
		// A tracked value: shown in the tracker (previous and current value), and
		// optionally a watchpoint (the machine stops when it changes).
		public: struct tTrackedData
		{
			u32 address { 0 };
			u32 size { 1 };
			String label { "" };
			bool breakOnChange { false };
		};
		// One call / return / interrupt, with the history position it happened at (the
		// trace is cut when the history is rewritten) and the call depth after it.
		public: struct tCallInfo
		{
			String info;
			u32 addr { 0 };
			u32 inst_addr { 0 };
			bool interrupts_disabled { false };
			u64 position { 0 };
			i32 depth { 0 };
		};
		// What the diff view compares: the machine before and after the last step.
		public: struct tMachineInfo
		{
			u64 cycle { 0 };
			u32 instructionAddress { 0 };
			String opCode { "" };
			u8 footprint[16] { 0 };
			u8 footprintSize { 0 };
			u32 stackFrameSize { 0 };
			bool debugBreak { false };
			i32 interruptHandlerCount { 0 };
			bool supervisor { false };
			i32 subroutineCounter { 0 };
			bool inSubroutine { false };
			bool halted { false };
			bool parked { false };		// (several cores: not started yet)
			bool waiting { false };		// (wfi)
			i32 registers[data::Registers::Last] { 0 };
			stdvec<u8> trackedValues;
		};
		// A breakpoint. debug_break instructions (found in the disassembly, or when the CPU
		// executes one) are breakpoints too: the machine stops before executing them, and
		// they can be disabled (then the CPU's own debug break is ignored as well).
		public: struct tBreakPoint
		{
			bool enabled { true };
			bool debugBreak { false };
			bool fromSpec { false };	// one of a tSpecBreakPoint's addresses (it comes and goes with it)
		};
		// A breakpoint written as a source line or a sub name (BreakSpec): resolved again
		// whenever the programs in memory change, so it also works for DRX programs not loaded
		// yet (pending) and wherever they are loaded. Its addresses are in `breakpoints` too.
		public: struct tSpecBreakPoint
		{
			String spec { "" };			// as written: "drake/entry.ds:37", "dr::fs::FileSystem::info"
			bool enabled { true };
			bool isSub { false };
			stdvec<u32> addresses;		// in the loaded programs (none: pending)
			String where { "" };		// what it resolved to ("drake/entry.ds:37", with the line used)
			stdvec<String> pending;		// DRX programs not loaded that have it
			String error { "" };		// not found anymore (the programs changed)
		};
		// Where an instruction comes from (programs compiled / assembled with source lines).
		public: struct tSourceLocation
		{
			i32 file { -1 };			// index in tDebuggerData::sources; -1: unknown
			i32 line { 0 };
			u8 inlineDepth { 0 };		// inside how many inlined subs
			bool statement { false };	// the first instruction of the line
			inline bool isValid(void) const { return file >= 0; }
			inline bool sameLine(const tSourceLocation& other) const { return file == other.file && line == other.line && inlineDepth == other.inlineDepth; }
		};
		public: enum class eMode { Paused = 0, Running, StepOver, StepOut, RunTo, ReverseRunning, StepLine };
		public: enum class eView { Disassembly = 0, Registers, Memory, Stack, CallTrace, Tracker, Breakpoints, History, Console };
		public: struct tDebuggerData
		{
			inline tDebuggerData(void) {  }
			tCommandLineArgs args;
			DisassemblyList code;
			DisassemblyList labels;
			DisassemblyList data;
			stdvec<tTrackedData> tracked;
			// The source files of the programs (code[].srcFile are indices in it).
			stdvec<tSourceFile> sources;
			// Instruction address -> index in `code`, for the instructions with a source line.
			std::unordered_map<u32, size_t> sourceLines;
			i32 labelLineLength { 40 };
			String disassemblyDirectory { "disassembly" };
			std::map<u32, tBreakPoint> breakpoints;
			stdvec<tSpecBreakPoint> specBreakpoints;
			// Bumped whenever the tracked list changes (the views sync with it).
			u64 trackedVersion { 0 };
		};
		// A stack frame, found by following the saved frame pointers from FP.
		public: struct tStackFrame
		{
			u32 fp { 0 };
			u32 frameSize { 0 };
			u32 savedFP { 0 };
			u32 savedIP { 0 };
			u32 argCount { 0 };
		};
		public: class Utils
		{
			public:
				// Innermost first.
				static stdvec<tStackFrame> getStackFrames(void);
				static String findSymbol(const DisassemblyList& labels, u32 address, u32* outSize = nullptr);
				static u32 findSymbol(const DisassemblyList& labels, const String& symbol, u32* outSize = nullptr);
				// The label at or before the address ("$label+0x4"); "" if none.
				static String findNearestSymbol(const DisassemblyList& labels, u32 address);
				static bool isValidLabelNameChar(char c);
				static ostd::OutputHandlerBase& printFullLine(ostd::OutputHandlerBase& out, char c, const ostd::ConsoleColors::tConsoleColor& foreground, i32 width);
				static ostd::OutputHandlerBase& printFullLine(ostd::OutputHandlerBase& out, char c, const ostd::ConsoleColors::tConsoleColor& foreground, const ostd::ConsoleColors::tConsoleColor& background, i32 width);
				// Name and size of the instruction at an address, decoded from memory (extension
				// instructions included).
				static String decodeInstruction(u32 address, u8* outSize = nullptr);
				// "0x1234", "1234", "$symbol" (data or label) -> address. False if invalid.
				static bool parseAddress(const Debugger& dbg, const String& text, u32& outAddress, u32* outSize = nullptr);
				static bool parseValue(const String& text, i64& outValue);
				// An f32 (its bits) as text, with enough digits to read back exactly (%.9g).
				static String floatText(u32 bits);
		};
		// The old TUI's screens, printed into any output handler.
		public: class Display
		{
			public:
				static void colorizeInstructionBody(ostd::OutputHandlerBase& out, const String& instBody, const DisassemblyList& labelList);
				static const std::unordered_map<std::string, u32>& label_addresses(const DisassemblyList& labelList);
				static void colorCodeInstructions(ostd::OutputHandlerBase& out, const String& inst, const DisassemblyList& labelList);
				// `indent`: the columns before the address (-1: the gutter and LabelIndent).
				// `labels`: the program's own (nullptr: every program's).
				static void printDisassemblyLine(ostd::OutputHandlerBase& out, const Debugger& dbg, const code::Assembler::tDisassemblyLine& line, i32 indent = -1, const DisassemblyList* labels = nullptr);
				// A label line, between the instructions (which are LabelIndent columns further right).
				static void printDisassemblyLabel(ostd::OutputHandlerBase& out, const String& label);
				inline static constexpr i32 LabelIndent { 8 };
				static void printDiff(ostd::OutputHandlerBase& out, const Debugger& dbg);
				static void printTrackedAddresses(ostd::OutputHandlerBase& out, const Debugger& dbg, i32 width);
				static void printStack(ostd::OutputHandlerBase& out, const Debugger& dbg, u32 nrows, i32 width);
				static void printStackFrames(ostd::OutputHandlerBase& out, const Debugger& dbg, i32 width);
				static void printCallStack(ostd::OutputHandlerBase& out, const Debugger& dbg, i32 width);
				static void printBreakpoints(ostd::OutputHandlerBase& out, const Debugger& dbg);
				static void printHistory(ostd::OutputHandlerBase& out, const Debugger& dbg, i32 rows);
				static void printHelp(ostd::OutputHandlerBase& out);
				static void printApplicationHelp(ostd::OutputHandlerBase& out);
		};
		public: using StateCallback = std::function<void(void)>;
		public: using ViewCallback = std::function<void(eView view, i64 argument)>;

		public:
			// ================================== SETUP ==================================
			i32 loadArguments(int argc, char** argv);
			// Loads the machine (DragonRuntime) and the disassembly; the display must be in a window.
			i32 initRuntime(hw::VirtualDisplay& display);
			inline tDebuggerData& data(void) { return m_data; }
			inline const tDebuggerData& data(void) const { return m_data; }
			// Command output, messages, errors.
			inline void setConsole(ostd::OutputHandlerBase& console) { m_console = &console; }
			inline ostd::OutputHandlerBase& console(void) { return *m_console; }
			// Called when the machine stops (or its state changed while paused: an edit, a seek...).
			inline void setStateChangedCallback(StateCallback callback) { m_onStateChanged = std::move(callback); }
			// The commands that show a view ("stack", "x 0x1234", ...).
			inline void setViewCallback(ViewCallback callback) { m_onShowView = std::move(callback); }
			inline void setQuitCallback(StateCallback callback) { m_onQuit = std::move(callback); }
			// The disassembly tables in use changed (a DRX program loaded / unloaded, a reset):
			// DisassemblyLoader::getVersion() moves on, and the views rebuild theirs. Call it from
			// the window's loop (it notices resets).
			void syncTables(void);

			// =============================== RUN CONTROL ===============================
			// Runs a slice of the machine if it's running (call it from the window's loop).
			void update(void);
			void resume(void);
			void pause(const String& reason = "");
			void stepInto(u32 count = 1);
			void stepOver(void);
			void stepOut(void);
			void runTo(u32 address);
			// Runs until another source line: `into` stops in called subs too (with source lines),
			// otherwise calls, interrupts and inlined subs run whole. Without a source line at the
			// IP, steps one instruction (into / over).
			void stepLine(bool into);
			void stepBack(u32 count = 1);
			void reverseContinue(void);
			// Moves to a recorded history position.
			void seek(u64 position);
			inline bool isRunning(void) const { return m_mode != eMode::Paused; }
			inline eMode getMode(void) const { return m_mode; }
			inline const String& getStopReason(void) const { return m_stopReason; }
			inline u64 getCycle(void) const { return m_cycle; }
			inline i32 getCallDepth(void) const { return m_callDepth; }
			inline bool isMaxSpeed(void) const { return m_maxSpeed; }
			inline void setMaxSpeed(bool max) { m_maxSpeed = max; m_lastSliceTime = Clock::now(); m_cycleBudget = 0; }
			inline f64 getClockRate(void) const { return m_clockRate; }
			// Cycles per second actually executed (measured while running).
			inline f64 getMeasuredSpeed(void) const { return m_measuredSpeed; }

			// ================================== HISTORY ==================================
			inline History& history(void) { return m_history; }
			inline const History& history(void) const { return m_history; }
			inline bool isHistoryEnabled(void) const { return m_historyEnabled; }
			void enableHistory(bool enable);
			// Records the changes made from the outside (memory / register edits) as one entry.
			void commitEdit(void);

			// ============================ BREAKPOINTS / DATA ============================
			// Adds / removes a breakpoint (debug_break ones are enabled / disabled instead).
			// Returns whether the address has an enabled breakpoint now.
			bool toggleBreakPoint(u32 address);
			// An enabled breakpoint at the address.
			bool isBreakPoint(u32 address) const;
			// Any breakpoint (also disabled) at the address; nullptr if none.
			const tBreakPoint* getBreakPoint(u32 address) const;
			void addBreakPoint(u32 address);
			// debug_break breakpoints can't be removed (they're in the code): they're disabled.
			void removeBreakPoint(u32 address);
			void setBreakPointEnabled(u32 address, bool enabled);
			// Removes the breakpoints and disables the debug_break ones.
			void clearBreakPoints(void);
			// A breakpoint from text, as the break command and the Breakpoints tab take it: an
			// address, a $label, a source line ("drake/entry.ds:37") or a sub ("FileSystem::info";
			// a name that is no sub: the label of that name). toggle: an existing one is removed
			// instead (the break command). Says what it did in the console; false on errors.
			bool breakPointFromText(const String& text, bool toggle);
			// Source line / sub breakpoints (data().specBreakpoints): by index.
			void removeSpecBreakPoint(size_t index);
			void setSpecBreakPointEnabled(size_t index, bool enabled);
			// The spec breakpoint an address belongs to; -1 if none.
			i32 findSpecBreakPoint(u32 address) const;
			void track(u32 address, u32 size, const String& label, bool breakOnChange = false);
			bool untrack(u32 address);
			void untrackAll(void);
			// Makes a tracked item a watch (or not).
			bool setWatch(u32 address, bool breakOnChange);
			// Breakpoints on a source line ("file:line", the file name or its end): at the first
			// instruction of the line (of each copy: inlined subs), or of the next line with code.
			// Returns the addresses (empty: no code there); outLine: the line used.
			stdvec<u32> findSourceLine(const String& fileAndLine, i32* outLine = nullptr, String* outError = nullptr) const;

			// ================================ SOURCE LINES ================================
			tSourceLocation getSourceLocation(u32 address) const;
			// nullptr if the index is invalid.
			const tSourceFile* getSourceFile(i32 index) const;
			// "file.ds:42" ("" without a source line).
			String describeSourceLocation(u32 address) const;
			// Writes a register (an edit, recorded in the history).
			bool setRegister(const String& name, i64 value);
			// Writes memory (an edit, recorded in the history).
			bool writeMemory(u32 address, u64 value, u8 size);

			// ================================ MACHINE INFO ================================
			inline const tMachineInfo& getPreviousInfo(void) const { return m_previousInfo; }
			inline const tMachineInfo& getCurrentInfo(void) const { return m_currentInfo; }
			inline const std::deque<tCallInfo>& getCallTrace(void) const { return m_callTrace; }
			// Calls up to the current history position.
			size_t getVisibleCallTraceSize(void) const;
			inline hw::VirtualDisplay& getDisplay(void) const { return *m_display; }
			// The 64 KiB the CPU sees (refreshed by refreshBusImage()).
			inline const stdvec<u8>& getBusImage(void) const { return m_busImage; }
			void refreshBusImage(void);

			// ================================== COMMANDS ==================================
			// Executes a console command (see Display::printHelp()).
			void command(const String& commandLine);

		private:
			using Clock = std::chrono::steady_clock;

			bool step_machine(void);
			bool check_stop_conditions(u32 previousIP);
			// An enabled breakpoint the machine should stop at (a debug_break breakpoint only
			// while the instruction is really there: other programs can use the address).
			bool should_break_at(u32 ip) const;
			void register_debug_breaks(void);
			// code, labels, data, sources and sourceLines from DisassemblyLoader's tables.
			void refresh_tables(void);
			// The spec breakpoints resolved again, their addresses in `breakpoints`.
			void apply_spec_breakpoints(void);
			void print_spec_breakpoint(const tSpecBreakPoint& bp, const String& prefix);
			void on_drx(bool loaded, u32 base, u32 size, u64 id);
			void tracked_changed(void);
			void stopped(const String& reason);
			void track_call(u32 ip);
			void after_navigation(void);
			void capture_info(tMachineInfo& info) const;
			void setup_history(void);
			void exec_track_command(const String& args, bool breakOnChange);
			void exec_print_command(const String& args);
			void exec_break_command(const String& args);
			void exec_list_command(const String& args);
			void process_errors(void);
			// Offset in the history state of the byte the CPU sees at a bus address; -1 if none.
			i64 bus_state_offset(u32 address) const;
			void notify_state_changed(void);
			// debug_print's text, in the console (a line at a time; flush: the rest too).
			void debug_print(const std::string& text, bool flush = false);
			void show_view(eView view, i64 argument = -1);

		private:
			tDebuggerData m_data;
			ostd::ConsoleOutputHandler m_stdout;
			ostd::OutputHandlerBase* m_console { &m_stdout };
			hw::VirtualDisplay* m_display { nullptr };
			StateCallback m_onStateChanged { nullptr };
			ViewCallback m_onShowView { nullptr };
			StateCallback m_onQuit { nullptr };

			eMode m_mode { eMode::Paused };
			String m_stopReason { "" };
			u64 m_cycle { 0 };
			i32 m_callDepth { 0 };
			u32 m_seenResetCount { 0 };	// DragonRuntime::getResetCount() (a reset unloads the DRX programs)
			i32 m_targetDepth { 0 };
			u32 m_runToAddress { 0 };
			std::string m_debugPrintLine;
			tSourceLocation m_stepLineFrom;
			i32 m_stepLineDepth { 0 };
			bool m_stepLineInto { false };
			u32 m_stepsLeft { 0 };

			f64 m_clockRate { 2000.0 };
			bool m_maxSpeed { false };
			u64 m_cyclesPerRedraw { 66 };
			Clock::time_point m_lastSliceTime;
			f64 m_cycleBudget { 0.0 };
			f64 m_measuredSpeed { 0.0 };
			u64 m_speedCycles { 0 };
			Clock::time_point m_speedTime;

			History m_history;
			bool m_historyEnabled { true };
			std::vector<hw::VirtualCPU::tState> m_cpuStates;		// one per core (the history's "CPU", "CPU1", ...)
			hw::interface::Graphics::tState m_graphicsState;
			u8 m_diskBusy { 0 };
			stdvec<u8> m_displayState;
			std::unordered_map<const hw::IMemoryDevice*, String> m_deviceSegments;

			std::deque<tCallInfo> m_callTrace;
			tMachineInfo m_previousInfo;
			tMachineInfo m_currentInfo;
			stdvec<u8> m_busImage;

		public:
			inline static constexpr size_t MaxCallTraceSize { 200000 };
			inline static const String InputCommandQuit = "//quit//";
	};
}
