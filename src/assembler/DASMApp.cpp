#include "Assembler.hpp"
#include <ostd/math/Random.hpp>
#include <ostd/io/FileSystem.hpp>
#include <ostd/utils/Hash.hpp>

namespace dragon
{
	namespace code
	{
		i32 Assembler::Application::loadArguments(int argc, char** argv)
		{
			if (argc < 2)
			{
				out.fg(ostd::ConsoleColors::Red).p("Error: too few arguments.").nl();
				out.fg(ostd::ConsoleColors::Red).p("Use the --help option for more info.").reset().nl();
				return RETURN_VAL_TOO_FEW_ARGUMENTS;
			}
			else
			{
				args.source_file_path = argv[1];
				if (args.source_file_path == "--help")
				{
					print_application_help();
					return RETURN_VAL_CLOSE_PROGRAM;
				}
				args.disassembly_file_path = "";
				bool disable_extmov = false;
				bool disable_extalu = false;
				bool disable_extfpu = false;
				String arch = "dragon2";
				args.verbose_level = -1;
				for (i32 i = 2; i < argc; i++)
				{
					String edit(argv[i]);
					if (edit == "-o")
					{
						if (i == argc - 1)
							return RETURN_VAL_MISSING_PARAM;
						i++;
						args.dest_file_path = argv[i];
					}
					else if (edit == "-I" || edit == "--include-path")
					{
						if (i == argc - 1)
							return RETURN_VAL_MISSING_PARAM;
						i++;
						String _include = argv[i];
						_include.trim();
						if (!_include.endsWith("/"))
							_include.add("/");
						if (!ostd::FileSystem::directoryExists(_include))
							return RETURN_VAL_INVALID_PARAM;
						args.include_directories.push_back(_include);
					}
					else if (edit == "--save-disassembly")
					{
						if (i == argc - 1)
							return RETURN_VAL_MISSING_PARAM;
						i++;
						args.disassembly_file_path = argv[i];
						args.save_disassembly = true;
					}
					else if (edit == "--save-final-stage")
					{
						if (i == argc - 1)
							return RETURN_VAL_MISSING_PARAM;
						i++;
						String final_path = argv[i];
						if (!ostd::FileSystem::ensureFile(final_path))
							return RETURN_VAL_INVALID_PARAM;
						args.final_stage_path = final_path;
					}
					else if (edit == "--help")
					{
						print_application_help();
						return RETURN_VAL_CLOSE_PROGRAM;
					}
					else if (edit == "-D" || edit == "--debug")
						args.debug_mode = true;
					else if (edit == "--disable-extmov")
						disable_extmov = true;
					else if (edit == "--disable-extalu")
						disable_extalu = true;
					else if (edit == "--disable-extfpu")
						disable_extfpu = true;
					else if (edit == "--arch")
					{
						if (i == argc - 1)
							return RETURN_VAL_MISSING_PARAM;
						i++;
						arch = argv[i];
						if (arch != "dragon1" && arch != "dragon2")
						{
							std::cout << "--arch: must be dragon1 or dragon2 (not " << arch << ")\n";
							return RETURN_VAL_INVALID_PARAM;
						}
					}
					else if (edit == "--verbose")
						args.verbose_level = 1;
					else if (edit == "--verbose-2")
						args.verbose_level = 2;
					else if (edit == "--verbose-full")
						args.verbose_level = 0;
					else if (edit == "--disable-exports")
						args.save_exports = false;
				}
				if (args.debug_mode)
				{
					if (args.verbose_level == -1)
						args.verbose_level = 1;
					args.save_disassembly = true;
				}
				if (!disable_extalu)
					args.cpu_extensions.push_back("extalu");
				if (!disable_extmov)
					args.cpu_extensions.push_back("extmov");
				if (!disable_extfpu)
					args.cpu_extensions.push_back("extfpu");
				if (arch == "dragon2")
					args.cpu_extensions.push_back("extsys");
				if (args.save_disassembly && args.disassembly_file_path == "")
					args.disassembly_file_path = "disassembly/" + ostd::Hash::md5(args.dest_file_path) + ".dds";
			}
			return RETURN_VAL_EXIT_SUCCESS;
		}

		void Assembler::Application::print_application_help(void)
		{
			i32 commandLength = 46;

			out.nl().fg(ostd::ConsoleColors::Yellow).p("List of available parameters:").reset().nl();
			String tmpCommand = "--save-disassembly <destination-directory>";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Saves debug information in the destination directory. (Enabled by default in debug mode.)").reset().nl();
			tmpCommand = "--save-final-stage <destination-file>";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Saves the final full stripped code to the specified file.").reset().nl();
			tmpCommand = "--verbose";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Shows more information about the assembled program.").reset().nl();
			tmpCommand = "--verbose-2";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Shows more information about the assembled program. (Structures/Symbols)").reset().nl();
			tmpCommand = "--verbose-full";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Enables all levels of verbose.").reset().nl();
			tmpCommand = "-o <destination-binary-file>";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Used to specify the output binary file.").reset().nl();
			tmpCommand = "--disable-exports";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Used to disable any specified exports in the code.").reset().nl();
			tmpCommand = "--disable-extmov";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Disables mnemonics for the <extmov> CPU extension.").reset().nl();
			tmpCommand = "--disable-extalu";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Disables mnemonics for the <extalu> CPU extension.").reset().nl();
			tmpCommand = "--disable-extfpu";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Disables mnemonics for the <extfpu> CPU extension (floating point).").reset().nl();
			tmpCommand = "--arch <dragon1|dragon2>";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("The CPU the code is for (default dragon2: its extsys mnemonics, cas, xchg, wfi, ...).").reset().nl();
			tmpCommand = "--debug, -D";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Used to enable debug mode.").reset().nl();
			tmpCommand = "--include-path, -I <include-directory-path>";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Used specify an include directory path (absolute or relative to the <dasm> executable location).").reset().nl();
			tmpCommand = "--help";
			tmpCommand.addRightPadding(commandLength);
			out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Displays this help message.").reset().nl();

			out.nl().fg(ostd::ConsoleColors::Magenta).p("Usage: ./dasm <source> -o <destination> [...options...]").reset().nl();
			out.nl();
		}
	}
}
