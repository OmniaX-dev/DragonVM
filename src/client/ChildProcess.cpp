#include "ChildProcess.hpp"
#include "../runtime/AppPaths.hpp"
#include "../tools/SDLInclude.hpp"

namespace dragon
{
	ChildProcess::~ChildProcess(void)
	{
		SDL_DestroyProcess(m_process);		// (it doesn't end it)
	}

	bool ChildProcess::start(const String& program, const stdvec<String>& arguments, const String& log, String& outError)
	{
		String path = AppPaths::resource(program);
		#ifdef _WIN32
			path.add(".exe");
		#endif
		stdvec<const char*> args { path.c_str() };
		for (const auto& argument : arguments)
			args.push_back(argument.c_str());
		args.push_back(nullptr);

		SDL_IOStream* file = (log == "" ? nullptr : SDL_IOFromFile(log.c_str(), "wb"));
		const SDL_PropertiesID properties = SDL_CreateProperties();
		SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
		SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
		if (file != nullptr)
		{
			SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
			SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, file);
		}
		else
			SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, log == "" ? SDL_PROCESS_STDIO_APP : SDL_PROCESS_STDIO_NULL);
		SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
		SDL_DestroyProcess(m_process);
		m_process = SDL_CreateProcessWithProperties(properties);
		m_ended = (m_process == nullptr);
		if (m_process == nullptr)
			outError = String("Unable to start ").add(path).add(": ").add(SDL_GetError());
		SDL_DestroyProperties(properties);
		if (file != nullptr)
			SDL_CloseIO(file);
		return m_process != nullptr;
	}

	bool ChildProcess::isRunning(void)
	{
		if (m_process == nullptr || m_ended)
			return false;
		int code = 0;
		m_ended = SDL_WaitProcess(m_process, false, &code);
		if (m_ended)
			m_exitCode = code;
		return !m_ended;
	}

	String ChildProcess::read(void)
	{
		SDL_IOStream* output = (m_process == nullptr ? nullptr : SDL_GetProcessOutput(m_process));
		std::string text;
		char buffer[4096];
		while (output != nullptr)
		{
			const size_t size = SDL_ReadIO(output, buffer, sizeof(buffer));
			if (size == 0)
				break;
			text.append(buffer, size);
		}
		return text;
	}

	void ChildProcess::stop(void)
	{
		if (m_process != nullptr && !m_ended)
			SDL_KillProcess(m_process, false);
	}
}
