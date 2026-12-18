#pragma once

#include "IMemoryDevice.hpp"
#include "../tools/GlobalData.hpp"
#include <array>

struct evp_md_ctx_st;

namespace dragon
{
	namespace hw
	{
		class MemoryMapper;

		namespace interface
		{
			// The crypto device: SHA-256 and Ed25519 signature checks, done by the host (OpenSSL's
			// libcrypto). Registers: big endian words, writable in supervisor mode only; see
			// other/info/dragon.html#vm-crypto. It holds no secrets: it only checks signatures.
			//
			// Every command is done when the write to Command returns, with its result in Result.
			class CryptoDevice : public IMemoryDevice
			{
				public: struct tRegisters
				{
					inline static constexpr u32 ID = 0x00;			// read-only: IDValue
					inline static constexpr u32 Command = 0x04;		// writing it runs a tCommands
					inline static constexpr u32 Context = 0x08;		// the command's parameters ...
					inline static constexpr u32 Address = 0x0C;
					inline static constexpr u32 Size = 0x10;
					inline static constexpr u32 Result = 0x14;		// read-only: ... and result (< 0: tErrors)
					inline static constexpr u32 ContextCount = 0x18;	// read-only: 16
				};
				public: struct tCommands
				{
					inline static constexpr u32 HashOpen = 1;		// Size: a tAlgorithms -> the context
					inline static constexpr u32 HashUpdate = 2;		// Context, Address, Size -> the bytes taken (at most MaxUpdate)
					inline static constexpr u32 HashFinish = 3;		// Context, Address: where the digest goes -> its size (again: the same)
					inline static constexpr u32 HashClose = 4;		// Context -> 0
					inline static constexpr u32 Verify = 5;			// Address: a tVerifyLayout -> 0, BadSignature, BadKey
				};
				public: struct tAlgorithms
				{
					inline static constexpr u32 Sha256 = 1;
				};
				// Verify's struct in the guest's memory (libcore's std::crypto::VerifyRequest): words.
				public: struct tVerifyLayout
				{
					inline static constexpr u32 Key = 0x00;			// the address of the public key (32 bytes)
					inline static constexpr u32 Signature = 0x04;	// (64 bytes)
					inline static constexpr u32 Data = 0x08;		// what was signed
					inline static constexpr u32 DataSize = 0x0C;	// at most MaxVerify
					inline static constexpr u32 Size = 0x10;
				};
				// libcore's codes (errors.ds).
				public: struct tErrors
				{
					inline static constexpr i32 InvalidArgument = -66;
					inline static constexpr i32 BadAddress = -67;
					inline static constexpr i32 BadHandle = -68;
					inline static constexpr i32 TooMany = -69;
					inline static constexpr i32 TooLong = -70;
					inline static constexpr i32 BadSignature = -193;
					inline static constexpr i32 BadKey = -194;
					inline static constexpr i32 Failed = -195;
				};

				public:
					inline static constexpr u32 IDValue = 0x43525930;		// "CRY0"
					inline static constexpr u32 Contexts = 16;
					inline static constexpr u32 MaxUpdate = 1024 * 1024;	// (a command stops the machine meanwhile)
					inline static constexpr u32 MaxVerify = 4 * 1024 * 1024;
					inline static constexpr u32 DigestSize = 32;
					inline static constexpr u32 KeySize = 32;
					inline static constexpr u32 SignatureSize = 64;

				public:
					CryptoDevice(MemoryMapper& memory);
					~CryptoDevice(void);

					// Power-on state: every hash dropped.
					void reset(void);

					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;
					// A copy of the registers as they are now, for the debugger's views.
					ostd::ByteStream* getByteStream(void) override;

				private:
					struct tHash
					{
						evp_md_ctx_st* context { nullptr };		// nullptr: free
						bool finished { false };
						std::array<u8, DigestSize> digest {  };
					};
					u32 read_register(u32 reg);
					bool check_address(u32 addr, u32 size, const char* what);
					bool check_write(u32 addr, const char* what);
					i32 run_command(u32 command);
					i32 command_open(void);
					i32 command_update(tHash& hash);
					i32 command_finish(tHash& hash);
					i32 command_verify(void);
					static void close(tHash& hash);

				private:
					MemoryMapper& m_memory;
					std::array<tHash, Contexts> m_hashes;
					u32 m_command { 0 };
					u32 m_context { 0 };
					u32 m_address { 0 };
					u32 m_size { 0 };
					i32 m_result { 0 };
					ostd::ByteStream m_image;
			};
		}
	}
}
