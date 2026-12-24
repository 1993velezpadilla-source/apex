// Exercise the same read-only parser as the installed APEX build. The input
// is a test fixture or the main executable from our unprovisioned IPA only.
#include "AudioUnitHostSigning.h"
#include <iostream>
#include <iterator>
#include <string>

int main(int argc, char**)
{
    if (argc == 2)
    {
        using DAW::ios::detail::diagnoseProfile;
        using H = DAW::ios::HostSigning;
        const auto read = [](std::string_view xml) {
            if (xml == "<plist>yes</plist>") return H::requested;
            if (xml == "<plist>no</plist>") return H::missing;
            return H::unknown;
        };
        return diagnoseProfile(H::missing, "x<plist>yes</plist>z", read) == H::missingRequestOnly
            && diagnoseProfile(H::missing, "<plist>no</plist>", read) == H::missingBoth
            && diagnoseProfile(H::missing, "<plist>bad</plist>", read) == H::missing
            && diagnoseProfile(H::missing, "without embedded profile", read) == H::missing
            && diagnoseProfile(H::missing, "<plist>yes</plist><plist>no</plist>", read) == H::missing
            && diagnoseProfile(H::missing, "<plist>yes", read) == H::missing
            && diagnoseProfile(H::unknown, "<plist>yes</plist>", read) == H::unknown
            && diagnoseProfile(H::requested, "<plist>no</plist>", read) == H::missingProfilePermission
            && diagnoseProfile(H::requested, "<plist>yes</plist>", read) == H::requested
            && diagnoseProfile(H::requested, "<plist>bad</plist>", read) == H::requested
            && diagnoseProfile(H::requested, "<plist>yes</plist><plist>no</plist>", read) == H::requested
            && diagnoseProfile(H::requested, {}, read) == H::requested ? 0 : 1;
    }
    const std::string bytes {std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()};
    const auto status = DAW::ios::detail::inspectHostSigning(bytes, [](std::string_view xml)
    {
        std::cout << xml;
        return DAW::ios::HostSigning::requested;
    });
    if (status == DAW::ios::HostSigning::requested) return 0;
    return status == DAW::ios::HostSigning::missing ? 2 : 3;
}
