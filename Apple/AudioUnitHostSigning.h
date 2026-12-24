#pragma once

#include <cstdint>
#include <string_view>

namespace DAW::ios
{
// Local diagnostics only. iOS alone decides which extensions are visible.
// Never use this information to filter units or gate the system query.
enum class HostSigning { unknown, requested, missing, simulator, missingBoth, missingRequestOnly, missingProfilePermission };
HostSigning installedHostSigning();

namespace detail
{
// The profile's plist describes its permissions. This is a hint, not a
// trust check. Production App Store builds need not contain any profile.
template <typename ReadPlist>
HostSigning diagnoseProfile(HostSigning request, std::string_view profile, ReadPlist read)
{
    if ((request != HostSigning::missing && request != HostSigning::requested)
        || profile.empty() || profile.size() > (8u << 20))
        return request;
    constexpr std::string_view close = "</plist>";
    const auto start = profile.find("<plist");
    if (start == std::string_view::npos || profile.find("<plist", start + 1) != std::string_view::npos)
        return request;
    const auto end = profile.find(close, start);
    if (end == std::string_view::npos) return request;
    const auto hint = read(profile.substr(start, end + close.size() - start));
    if (request == HostSigning::requested)
        return hint == HostSigning::missing ? HostSigning::missingProfilePermission : request;
    if (hint == HostSigning::requested) return HostSigning::missingRequestOnly;
    if (hint == HostSigning::missing) return HostSigning::missingBoth;
    return request;
}

// Read the optional XML slot of a thin, little-endian arm64 Mach-O. Use the
// mapped executable so this doesn't read the entire app into a second buffer.
// No private Security APIs. Unfamiliar layouts (including DER-only signatures)
// must stay unknown, rather than blaming the signer for an empty registry.
template <typename ParsePlist>
HostSigning inspectHostSigning(std::string_view file, ParsePlist parsePlist)
{
    using U32 = std::uint32_t;
    const auto big = [](std::string_view b, size_t i) -> U32 {
        const auto* p = reinterpret_cast<const unsigned char*>(b.data() + i);
        return (U32(p[0]) << 24) | (U32(p[1]) << 16) | (U32(p[2]) << 8) | U32(p[3]);
    };
    const auto little = [](std::string_view b, size_t i) -> U32 {
        const auto* p = reinterpret_cast<const unsigned char*>(b.data() + i);
        return (U32(p[3]) << 24) | (U32(p[2]) << 16) | (U32(p[1]) << 8) | U32(p[0]);
    };
    constexpr auto unknown = HostSigning::unknown;
    if (file.size() < 32 || little(file, 0) != 0xfeedfacf || little(file, 4) != 0x0100000c)
        return unknown;
    const auto commandBytes = little(file, 20);
    if (commandBytes > file.size() - 32) return unknown;
    auto commands = file.substr(32, commandBytes);
    std::string_view signature;
    for (U32 n = little(file, 16); n != 0; --n)
    {
        if (commands.size() < 8) return unknown;
        const auto length = little(commands, 4);
        if (length < 8 || length > commands.size()) return unknown;
        if (little(commands, 0) == 0x1d) // LC_CODE_SIGNATURE
        {
            if (length != 16 || !signature.empty()) return unknown;
            const auto pos = little(commands, 8), size = little(commands, 12);
            if (pos < 32ull + commandBytes || pos > file.size() || size > file.size() - pos || size < 12)
                return unknown;
            signature = file.substr(pos, size);
        }
        commands.remove_prefix(length);
    }
    if (!commands.empty() || signature.empty() || big(signature, 0) != 0xfade0cc0) return unknown;
    const auto total = big(signature, 4), count = big(signature, 8);
    if (total > signature.size() || total < 12 || count == 0 || count > (total - 12) / 8)
        return unknown;
    std::string_view xml;
    bool der = false, directory = false;
    for (U32 i = 0; i < count; ++i)
    {
        const auto type = big(signature, 12 + i * 8), offset = big(signature, 16 + i * 8);
        if (offset < 12 + count * 8 || offset > total - 8) return unknown;
        const auto size = big(signature, offset + 4);
        if (size < 8 || size > total - offset) return unknown;
        if (type == 0 && big(signature, offset) == 0xfade0c02) directory = true;
        if (type == 7) der = true;
        if (type == 5)
        {
            if (!xml.empty() || big(signature, offset) != 0xfade7171 || size == 8 || size > 1024 * 1024)
                return unknown;
            xml = signature.substr(offset + 8, size - 8);
        }
    }
    if (!directory) return unknown;
    if (!xml.empty()) return parsePlist(xml);
    return der ? unknown : HostSigning::missing;
}
}
}
