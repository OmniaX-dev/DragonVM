#include <ostd/utils/Defines.hpp>
#include "Tools.hpp"
#include "HostCallClient.hpp"
#include "HostCall.hpp"
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
	// dtools --host-call <cwd> <tool> <arguments>: started by dvm for a guest program (libimg, flash). Only the
	// tools whose files go through files:: (Tools::isHostCallTool): their files are the guest's, and so
	// is what they print. Nothing else of dtools can be reached from the guest.
	if (argc >= 3 && std::string(argv[1]) == "--host-call")
	{
		dragon::hostcall::Client::start(argv[2]);
		std::cout.rdbuf(std::cerr.rdbuf());			// (stray text: the guest's stderr, never in the data)
		dragon::Tools::binaryOut = [](const std::string& bytes) { dragon::hostcall::Client::print(dragon::hostcall::Kinds::Out, bytes); };
		std::vector<char*> args { argv[0] };
		for (int i = 3; i < argc; i++)
			args.push_back(argv[i]);
		int r = dragon::Tools::ErrorInvalidArgs;
		if (args.size() >= 2 && dragon::Tools::isHostCallTool(args[1]))
			r = dragon::Tools::execute((int)args.size(), args.data());
		else
			std::cerr << "dtools: a guest program may only call image, image-info and bios-flash\n";
		dragon::hostcall::Client::flush();
		return r;
	}
	return dragon::Tools::execute(argc, argv);
}
