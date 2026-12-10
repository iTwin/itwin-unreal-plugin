/*--------------------------------------------------------------------------------------+
|
|     $Source: SecureRandom.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include "SecureRandom.h"

#include <vector>

#if defined(_WIN32)
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#	include <bcrypt.h>
#	pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__)
#	include <stdlib.h>
#else
#	include <cerrno>
#	include <sys/random.h>
#endif

namespace AdvViz::SDK::Tools
{
	bool FillSecureRandom(void* buffer, size_t nbBytes)
	{
		if (nbBytes == 0)
		{
			return true;
		}
		if (!buffer)
		{
			return false;
		}
#if defined(_WIN32)
		auto* dst = static_cast<unsigned char*>(buffer);
		while (nbBytes > 0)
		{
			ULONG const chunk = static_cast<ULONG>(nbBytes > 0x10000000u ? 0x10000000u : nbBytes);
			if (BCryptGenRandom(nullptr, dst, chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0 /*STATUS_SUCCESS*/)
			{
				return false;
			}
			dst += chunk;
			nbBytes -= chunk;
		}
		return true;
#elif defined(__APPLE__)
		arc4random_buf(buffer, nbBytes);
		return true;
#else
		auto* dst = static_cast<unsigned char*>(buffer);
		while (nbBytes > 0)
		{
			ssize_t const res = getrandom(dst, nbBytes, 0);
			if (res < 0)
			{
				if (errno == EINTR)
					continue;
				return false;
			}
			dst += res;
			nbBytes -= static_cast<size_t>(res);
		}
		return true;
#endif
	}

	std::string Base64UrlEncode(std::span<const std::uint8_t> bytes)
	{
		static constexpr char Alphabet[] =
			"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
		std::string out;
		out.reserve((bytes.size() * 4 + 2) / 3);
		size_t i = 0;
		for (; i + 2 < bytes.size(); i += 3)
		{
			uint32_t const v = (uint32_t(bytes[i]) << 16) | (uint32_t(bytes[i + 1]) << 8) | bytes[i + 2];
			out.push_back(Alphabet[(v >> 18) & 63]);
			out.push_back(Alphabet[(v >> 12) & 63]);
			out.push_back(Alphabet[(v >> 6) & 63]);
			out.push_back(Alphabet[v & 63]);
		}
		size_t const remaining = bytes.size() - i;
		if (remaining == 1)
		{
			uint32_t const v = uint32_t(bytes[i]) << 16;
			out.push_back(Alphabet[(v >> 18) & 63]);
			out.push_back(Alphabet[(v >> 12) & 63]);
		}
		else if (remaining == 2)
		{
			uint32_t const v = (uint32_t(bytes[i]) << 16) | (uint32_t(bytes[i + 1]) << 8);
			out.push_back(Alphabet[(v >> 18) & 63]);
			out.push_back(Alphabet[(v >> 12) & 63]);
			out.push_back(Alphabet[(v >> 6) & 63]);
		}
		return out;
	}

	std::optional<std::string> GenerateSecureToken(size_t nbRandomBytes)
	{
		std::vector<std::uint8_t> bytes(nbRandomBytes);
		if (!FillSecureRandom(bytes.data(), bytes.size()))
		{
			return std::nullopt;
		}
		return Base64UrlEncode(bytes);
	}
}
