/*--------------------------------------------------------------------------------------+
|
|     $Source: SecureRandom.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "../AdvVizLinkType.h"

namespace AdvViz::SDK::Tools
{
	/// Fills the given buffer with bytes from the operating system's cryptographically secure
	/// random number generator. There is deliberately no fallback to a weaker source.
	/// @return False if the OS generator failed (the buffer content is then unspecified).
	ADVVIZ_LINK bool FillSecureRandom(void* buffer, size_t nbBytes);

	/// Encodes bytes in base64url, without padding. The output only contains characters from
	/// [A-Za-z0-9-_], which are all "unreserved" in the sense of RFC 7636 (PKCE).
	ADVVIZ_LINK std::string Base64UrlEncode(std::span<const std::uint8_t> bytes);

	/// Generates a random token suitable for security-sensitive OAuth values ('state', PKCE code
	/// verifier...): @p nbRandomBytes bytes read from the OS CSPRNG, base64url-encoded.
	/// The result has no padding and no embedded NUL character.
	/// Each call is independent from the previous ones.
	/// @return std::nullopt if the OS random generator failed.
	ADVVIZ_LINK std::optional<std::string> GenerateSecureToken(size_t nbRandomBytes);
}
