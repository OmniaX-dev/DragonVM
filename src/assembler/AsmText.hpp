#pragma once

// The assembler's text helpers: what it does with its lines, without allocating where it can.
// They give exactly what ostd::String's functions gave the assembler before it was rewritten (its
// binaries are the same, byte for byte): e.g. isInt("") is true, and count(",") doesn't count a
// piece of only spaces between two commas, nor an empty last piece ("a," has none).

#include <ostd/data/Types.hpp>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace dragon
{
	namespace code
	{
		namespace text
		{
			inline bool isSpace(char c) { return std::isspace(cast<unsigned char>(c)) != 0; }
			inline char lower(char c) { return cast<char>(std::tolower(cast<unsigned char>(c))); }

			inline std::string_view trimmed(std::string_view s)
			{
				size_t a = 0, b = s.size();
				while (a < b && isSpace(s[a])) a++;
				while (b > a && isSpace(s[b - 1])) b--;
				return s.substr(a, b - a);
			}
			inline void trim(std::string& s)
			{
				size_t a = 0, b = s.size();
				while (a < b && isSpace(s[a])) a++;
				while (b > a && isSpace(s[b - 1])) b--;
				if (a > 0 || b < s.size())
					s = s.substr(a, b - a);
			}
			inline std::string trimmedCopy(std::string_view s) { return std::string(trimmed(s)); }
			inline std::string lowerCopy(std::string_view s)
			{
				std::string out(s);
				for (auto& c : out)
					c = lower(c);
				return out;
			}
			inline bool startsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }
			inline bool endsWith(std::string_view s, std::string_view suffix) { return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix; }
			// Starts with prefix (in small letters), small and capital letters the same.
			inline bool startsWithNoCase(std::string_view s, std::string_view prefix)
			{
				if (s.size() < prefix.size())
					return false;
				for (size_t i = 0; i < prefix.size(); i++)
				{
					if (lower(s[i]) != prefix[i])
						return false;
				}
				return true;
			}
			inline bool equalsNoCase(std::string_view s, std::string_view lowerText) { return s.size() == lowerText.size() && startsWithNoCase(s, lowerText); }
			inline bool contains(std::string_view s, char c) { return s.find(c) != std::string_view::npos; }
			inline bool contains(std::string_view s, std::string_view what) { return s.find(what) != std::string_view::npos; }
			// ostd's indexOf: -1 when it isn't there.
			inline i32 indexOf(std::string_view s, char c) { const size_t p = s.find(c); return p == std::string_view::npos ? -1 : cast<i32>(p); }
			inline i32 indexOf(std::string_view s, std::string_view what) { const size_t p = s.find(what); return p == std::string_view::npos ? -1 : cast<i32>(p); }
			// ostd's substr(start, end): end < 0 is the rest; an end before start is the rest too
			// (end - start is unsigned there).
			inline std::string_view sub(std::string_view s, u32 start, i32 end = -1)
			{
				if (start > s.size())
					start = cast<u32>(s.size());		// (ostd threw: never with the assembler's lines)
				if (end < 0)
					return s.substr(start);
				return s.substr(start, cast<u32>(cast<u32>(end) - start));
			}

			inline bool isHexDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
			// ostd's isNumeric() (isInt): a decimal number, 0x... or 0b... (with spaces around), or nothing at all.
			inline bool isInt(std::string_view s)
			{
				s = trimmed(s);
				if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
				{
					for (size_t i = 2; i < s.size(); i++)
					{
						if (!isHexDigit(s[i]))
							goto not_hex;
					}
					return true;
				}
			not_hex:
				if (s.size() > 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B'))
				{
					bool bin = true;
					for (size_t i = 2; i < s.size(); i++)
						bin = bin && (s[i] == '0' || s[i] == '1');
					if (bin)
						return true;
				}
				for (char c : s)
				{
					if (!std::isdigit(cast<unsigned char>(c)))
						return false;
				}
				return true;
			}
			// ostd's toInt(): strtoul of it (0 when it isn't a number).
			inline i64 toInt(std::string_view s)
			{
				if (!isInt(s))
					return 0;
				s = trimmed(s);
				int base = 10;
				if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
				{
					s.remove_prefix(2);
					base = 16;
				}
				else if (s.size() >= 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B'))
				{
					s.remove_prefix(2);
					base = 2;
				}
				const std::string digits(s);
				return cast<i64>(std::strtoul(digits.c_str(), nullptr, base));
			}

			// ostd's count(delimiter) (a tokenize(delimiter, false, true) less one).
			inline u32 count(std::string_view s, char d)
			{
				u32 kept = 0;
				size_t start = 0;
				while (true)
				{
					const size_t end = s.find(d, start);
					if (end == std::string_view::npos)
						break;
					const std::string_view piece = s.substr(start, end - start);
					if (piece.empty() || !trimmed(piece).empty())
						kept++;
					start = end + 1;
				}
				if (start < s.size())
					kept++;
				return kept < 1 ? 0 : kept - 1;
			}
			// ostd's tokenize(delimiter): the pieces, trimmed, without the empty ones.
			inline void tokenize(std::string_view s, char d, std::vector<std::string_view>& out)
			{
				out.clear();
				size_t start = 0;
				while (true)
				{
					const size_t end = s.find(d, start);
					const std::string_view piece = trimmed(s.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
					if (!piece.empty())
						out.push_back(piece);
					if (end == std::string_view::npos)
						break;
					start = end + 1;
				}
			}
			// What ostd's Tokens::next() gave after the last one: "".
			inline std::string_view nth(const std::vector<std::string_view>& tokens, size_t i) { return i < tokens.size() ? tokens[i] : std::string_view(); }

			// ostd's replaceAll.
			inline void replaceAll(std::string& s, std::string_view what, std::string_view with)
			{
				if (what.empty())
					return;
				size_t pos = 0;
				while ((pos = s.find(what, pos)) != std::string::npos)
				{
					s.replace(pos, what.size(), with);
					pos += with.size();
				}
			}

			// ostd's getHexStr(value, true, bytes): 0x and 2 capital hex digits a byte.
			inline std::string hex(u64 value, u8 bytes)
			{
				char buf[24];
				switch (bytes)
				{
					case 1: std::snprintf(buf, sizeof(buf), "0x%02X", cast<u32>(value & 0xFF)); break;
					case 2: std::snprintf(buf, sizeof(buf), "0x%04X", cast<u32>(value & 0xFFFF)); break;
					default: std::snprintf(buf, sizeof(buf), "0x%08X", cast<u32>(value & 0xFFFFFFFF)); break;
				}
				return buf;
			}
		}
	}
}
