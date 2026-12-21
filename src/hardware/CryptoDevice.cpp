#include "CryptoDevice.hpp"
#include "../runtime/DragonRuntime.hpp"
#include <openssl/err.h>
#include <openssl/evp.h>
#include <algorithm>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		namespace interface
		{
			CryptoDevice::CryptoDevice(MemoryMapper& memory) : m_memory(memory)
			{
				m_image.assign(data::MemoryMapAddresses::CryptoDevice_End - data::MemoryMapAddresses::CryptoDevice_Start + 1, 0x00);
			}

			CryptoDevice::~CryptoDevice(void)
			{
				for (auto& hash : m_hashes)
					close(hash);
			}

			void CryptoDevice::close(tHash& hash)
			{
				EVP_MD_CTX_free(hash.context);		// (nullptr: nothing)
				hash = tHash();
			}

			void CryptoDevice::reset(void)
			{
				for (auto& hash : m_hashes)
					close(hash);
				m_command = 0;
				m_context = 0;
				m_address = 0;
				m_size = 0;
				m_result = 0;
			}

			i32 CryptoDevice::run_command(u32 command)
			{
				if (command == tCommands::HashOpen)
					return command_open();
				if (command == tCommands::Verify)
					return command_verify();
				if (m_context >= Contexts || m_hashes[m_context].context == nullptr)
					return tErrors::BadHandle;
				switch (command)
				{
					case tCommands::HashUpdate: return command_update(m_hashes[m_context]);
					case tCommands::HashFinish: return command_finish(m_hashes[m_context]);
					case tCommands::HashClose: close(m_hashes[m_context]); return 0;
					default: return tErrors::InvalidArgument;
				}
			}

			i32 CryptoDevice::command_open(void)
			{
				if (m_size != tAlgorithms::Sha256)
					return tErrors::InvalidArgument;
				for (u32 i = 0; i < Contexts; i++)
				{
					auto& hash = m_hashes[i];
					if (hash.context != nullptr)
						continue;
					hash.context = EVP_MD_CTX_new();
					if (hash.context == nullptr || EVP_DigestInit_ex(hash.context, EVP_sha256(), nullptr) != 1)
					{
						close(hash);
						return tErrors::Failed;
					}
					return cast<i32>(i);
				}
				return tErrors::TooMany;
			}

			i32 CryptoDevice::command_update(tHash& hash)
			{
				if (hash.finished)
					return tErrors::InvalidArgument;
				if (m_size == 0)
					return 0;
				const u32 size = std::min(m_size, MaxUpdate);
				const u8* bytes = m_memory.directSpan(m_address, size);
				if (bytes == nullptr)
					return tErrors::BadAddress;
				if (EVP_DigestUpdate(hash.context, bytes, size) != 1)
					return tErrors::Failed;
				return cast<i32>(size);
			}

			i32 CryptoDevice::command_finish(tHash& hash)
			{
				// RAM only (not a ROM or another device's registers); checked before anything changes.
				if ((m_address & data::AddressMask) < data::MemoryMapAddresses::Memory_Start || m_memory.directSpan(m_address, DigestSize) == nullptr)
					return tErrors::BadAddress;
				if (!hash.finished)
				{
					if (EVP_DigestFinal_ex(hash.context, hash.digest.data(), nullptr) != 1)
						return tErrors::Failed;
					hash.finished = true;
				}
				std::memcpy(m_memory.writableSpan(m_address, DigestSize), hash.digest.data(), DigestSize);
				return cast<i32>(DigestSize);
			}

			i32 CryptoDevice::command_verify(void)
			{
				const u8* request = m_memory.directSpan(m_address, tVerifyLayout::Size);
				if (request == nullptr)
					return tErrors::BadAddress;
				auto l_word = [&](u32 offset) -> u32 {
					const u8* p = request + offset;
					return (cast<u32>(p[0]) << 24) | (cast<u32>(p[1]) << 16) | (cast<u32>(p[2]) << 8) | p[3];
				};
				const u32 size = l_word(tVerifyLayout::DataSize);
				if (size > MaxVerify)
					return tErrors::TooLong;
				static const u8 nothing = 0;
				const u8* key = m_memory.directSpan(l_word(tVerifyLayout::Key), KeySize);
				const u8* signature = m_memory.directSpan(l_word(tVerifyLayout::Signature), SignatureSize);
				const u8* bytes = (size == 0 ? &nothing : m_memory.directSpan(l_word(tVerifyLayout::Data), size));
				if (key == nullptr || signature == nullptr || bytes == nullptr)
					return tErrors::BadAddress;

				// Anything but a clear yes is a no: only EVP_DigestVerify's 1 gives 0.
				i32 result = tErrors::Failed;
				EVP_PKEY* publicKey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, key, KeySize);
				EVP_MD_CTX* context = EVP_MD_CTX_new();
				if (publicKey == nullptr)
					result = tErrors::BadKey;
				else if (context != nullptr && EVP_DigestVerifyInit(context, nullptr, nullptr, nullptr, publicKey) == 1)
					result = (EVP_DigestVerify(context, signature, SignatureSize, bytes, size) == 1 ? 0 : tErrors::BadSignature);
				EVP_MD_CTX_free(context);
				EVP_PKEY_free(publicKey);
				ERR_clear_error();
				return result;
			}

			u32 CryptoDevice::read_register(u32 reg)
			{
				switch (reg)
				{
					case tRegisters::ID: return IDValue;
					case tRegisters::Command: return m_command;
					case tRegisters::Context: return m_context;
					case tRegisters::Address: return m_address;
					case tRegisters::Size: return m_size;
					case tRegisters::Result: return cast<u32>(m_result);
					case tRegisters::ContextCount: return Contexts;
					default: return 0;
				}
			}

			i8 CryptoDevice::read8(u32 addr)
			{
				if (!check_address(addr, 1, "read byte from"))
					return 0;
				return cast<i8>(read_register(addr & ~3u) >> ((3 - (addr & 3)) * 8));
			}

			i32 CryptoDevice::read32(u32 addr)
			{
				if ((addr & 3) != 0)
					return IMemoryDevice::read32(addr);
				if (!check_address(addr, 4, "read word from"))
					return 0;
				return cast<i32>(read_register(addr));
			}

			i8 CryptoDevice::write8(u32 addr, i8 value)
			{
				// (words only: a byte of a register does nothing)
				check_write(addr, "write byte to");
				return value;
			}

			i32 CryptoDevice::write32(u32 addr, i32 value)
			{
				if (!check_write(addr, "write word to") || !check_address(addr, 4, "write word to"))
					return 0;
				switch (addr)
				{
					case tRegisters::Context: m_context = cast<u32>(value); break;
					case tRegisters::Address: m_address = cast<u32>(value); break;
					case tRegisters::Size: m_size = cast<u32>(value); break;
					case tRegisters::Command:
						m_command = cast<u32>(value);
						m_result = run_command(m_command);
					break;
					default: break;		// (the others are read-only)
				}
				return value;
			}

			ostd::ByteStream* CryptoDevice::getByteStream(void)
			{
				for (u32 reg = 0; reg + 4 <= m_image.size(); reg += 4)
					bytes::write32(m_image, reg, cast<i32>(read_register(reg)));
				return &m_image;
			}

			bool CryptoDevice::check_address(u32 addr, u32 size, const char* what)
			{
				if (addr + size <= m_image.size())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::Crypto_InvalidAddress, String("Attempting to ").add(what).add(" an invalid CryptoDevice address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}

			bool CryptoDevice::check_write(u32 addr, const char* what)
			{
				if (DragonRuntime::running().isSupervisor())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to ").add(what).add(" CryptoDevice in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}
		}
	}
}
