// Exercise the same read-only parser as the installed APEX build. The input
// is a test fixture or the main executable from our unprovisioned IPA only.
#include "AudioUnitHostSigning.h"
#include <iostream>
#include <iterator>
#include <string>

int main()
{
    const std::string bytes {std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()};
    const auto status = DAW::ios::detail::inspectHostSigning(bytes, [](std::string_view xml)
    {
        std::cout << xml;
        return DAW::ios::HostSigning::requested;
    });
    if (status == DAW::ios::HostSigning::requested) return 0;
    return status == DAW::ios::HostSigning::missing ? 2 : 3;
}
