#pragma once

#include "Lexer.hpp"
#include "Index.hpp"
#include "../tools/DLIB.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace dscript
{
	// Runs the directives on the tokens of a file (and of the files it includes):
	//   #include("path")          path relative to the including file, then the include dirs (also
	//                             without quotes); <path> (the old form): the include dirs only
	//   #define(NAME = tokens)    #define(NAME)    #undef(NAME)
	//   #define(NAME(a, b) = tokens)   with parameters: NAME(x, y) is replaced by the tokens,
	//                             a and b by the (expanded) x and y
	//   #if(expr) #ifdef(NAME) #ifndef(NAME) #elif(expr) #else #endif
	//   #import("name")           a compiled library (name.dlib, see DLIB.hpp): next to the file,
	//                             then in the library dirs (-L) (also without quotes); <name> (the
	//                             old form): the library dirs only. Its declarations are put there
	//                             (once), its dependencies first. #import("name", static / dynamic):
	//                             how the program links it (other/info/dragon.html#os-dynlink).
	//   #multiple                 (first thing in the file) the file can be included many times;
	//                             every other file is included only once
	//   #once                     accepted, does nothing (it is the default)
	//   #error(message) #warning(message)
	// Defined names are replaced by their tokens (recursively, but never inside their own
	// expansion) everywhere else. A name with parameters is only replaced when it's followed
	// by '('. In #if expressions, defined(NAME) tests a name; undefined names are 0.
	class Preprocessor
	{
		public:
			Preprocessor(const std::vector<std::string>& includeDirs);
			void define(const std::string& name, const std::string& value);
			std::vector<Token> processFile(const std::string& path);
			// Several files, in order, as one program (a file already included is skipped).
			std::vector<Token> processFiles(const std::vector<std::string>& paths);

			// For the language server: the text of files open in the editor (by canonical path),
			// used instead of what is on the disk; the #includes go in the index.
			static void setOverlay(const std::map<std::string, std::string>* files);
			// For dsls --host-call: where libraries' sources may be put (DragonOS's /share/src: arc --dev),
			// a folder per library (its .dlib's name), as its source package has them. Tried first.
			static void setSourceRoot(const std::string& dir);
			// The sources of the imported libraries' declarations: where each was looked for, the
			// library's name, and whether it is there.
			struct LibrarySource { std::string library; bool found { false }; };
			const std::map<std::string, LibrarySource>& librarySources(void) const { return m_librarySources; }
			void setIndex(Index* index) { m_index = index; }
			// Every file read (canonical paths).
			const std::set<std::string>& files(void) const { return m_files; }
			inline bool isDefined(const std::string& name) const { return m_defines.count(name) > 0; }
			// Compiled libraries (#import): where they are searched, and the ones imported (the
			// dependencies before the libraries that need them).
			// mode: what #import("name", static / dynamic) asked for ("" if nothing: the default,
			// or a library only imported by other libraries); deps: the libraries it imports
			// (indices in imports()).
			struct ImportedLibrary { std::string path; dragon::dlib::Library library; std::string mode; std::vector<size_t> deps; };
			void setLibraryDirs(const std::vector<std::string>& dirs) { m_libraryDirs = dirs; }
			const std::vector<ImportedLibrary>& imports(void) const { return m_imports; }
			// For each of them, the libraries it imports, directly or not (indices in imports()).
			std::vector<std::vector<size_t>> libraryDeps(void) const
			{
				std::vector<std::vector<size_t>> out(m_imports.size());
				for (size_t i = 0; i < m_imports.size(); i++)
				{
					std::vector<size_t> todo = m_imports[i].deps;
					while (!todo.empty())
					{
						const size_t d = todo.back();
						todo.pop_back();
						if (d >= m_imports.size() || std::find(out[i].begin(), out[i].end(), d) != out[i].end())
							continue;
						out[i].push_back(d);
						todo.insert(todo.end(), m_imports[d].deps.begin(), m_imports[d].deps.end());
					}
				}
				return out;
			}
			// The #import(...)s of the sources themselves, as written (a library's dependencies).
			const std::vector<std::string>& importArguments(void) const { return m_importArguments; }

		private:
			struct Define
			{
				std::vector<Token> body;
				std::vector<std::string> params;
				bool function { false };	// has parameters (maybe none: NAME())
				SourcePos pos;				// the #define
				std::string text;			// for the language server's hover
			};
			struct Conditional
			{
				bool parentActive;
				bool active;		// this branch is being emitted
				bool taken;			// a branch of this #if was already taken
				bool seenElse;
				SourcePos pos;
			};

		private:
			void processTokens(const std::vector<Token>& tokens, const std::string& directory, std::vector<Token>& out);
			void directive(const Token& tok, const std::string& directory, std::vector<Token>& out, std::vector<Conditional>& stack);
			std::string resolveInclude(const Token& tok, std::string path, const std::string& directory);
			std::string resolveImport(const Token& tok, std::string path, const std::string& directory);
			// Imports the library at path (if it isn't yet): its declarations go to out.
			// The library's index in m_imports (imported now, or before).
			size_t importLibrary(const Token& tok, const std::string& path, std::vector<Token>& out);
			// Replaces the defines in `in`. `usePos`: where the tokens of a define body go (the
			// outermost use; null at the top level). `hidden`: the defines being expanded.
			void expand(const std::vector<Token>& in, std::vector<Token>& out, const SourcePos* usePos, std::vector<std::string>& hidden, int depth);
			void defineFrom(const SourcePos& pos, const std::string& nameSpec, const std::string& value, const std::string& text);
			int64_t evaluate(const Token& tok, const std::string& text);
			std::string argument(const Token& tok, const std::string& rest, const std::string& name);

		private:
			std::vector<std::string> m_includeDirs;
			std::map<std::string, Define> m_defines;
			std::set<std::string> m_onceFiles;
			std::vector<std::string> m_includeStack;
			std::set<std::string> m_files;
			std::map<std::string, LibrarySource> m_librarySources;
			std::vector<std::string> m_libraryDirs;
			std::vector<ImportedLibrary> m_imports;
			std::vector<std::string> m_importStack;
			std::vector<std::string> m_importArguments;
			Index* m_index { nullptr };
	};
}
