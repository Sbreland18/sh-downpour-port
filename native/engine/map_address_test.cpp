// Addresses of maps: how a text is read, what stays of the address before, and how one is written. The comparison with the original (20,000 random
// ones) is native/parity/world_loading_parity.inl.

#include "map_address.h"

#include <cstdio>

using namespace Native;

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok" : "FAIL", what);
        g_failures += !ok;
    }
    using Options = std::vector<std::u16string>;
}

int main()
{
    const MapAddress bus = ReadAddress(nullptr, u"  Bus_01?chapter=Bus?Name=Murphy?push#Door");
    Expect(bus.valid && bus.protocol == u"unreal" && bus.host.empty() && bus.map == u"Bus_01" && bus.portal == u"Door" && bus.port == 7777, "a map and a place in it");
    Expect(bus.options == Options{ u"chapter=Bus", u"Name=Murphy", u"push" }, "and what else is wanted");
    Expect(AddressText(bus) == u"Bus_01?chapter=Bus?Name=Murphy?push#Door" && AddressText(bus, true) == u"unreal:Bus_01?chapter=Bus?Name=Murphy?push#Door", "written as it was");

    // Options
    Expect(OptionOf(bus, u"CHAPTER=") == u"Bus" && OptionOf(bus, u"push") == u"" && OptionOf(bus, u"chapter") == u"=Bus" && !OptionOf(bus, u"chap") && !OptionOf(bus, u"load") && !OptionOf(bus, u""), "options by name, however it is written");
    MapAddress other = bus;
    AddOption(other, u"name=Anne"), AddOption(other, u"quiet"), AddOption(other, u"PUSH");
    Expect(other.options == Options{ u"chapter=Bus", u"name=Anne", u"PUSH", u"quiet" }, "one takes the place of another of the same name");

    // What stays of the address before
    MapAddress next = ReadAddress(&bus, u"Mine?new", Travel::Relative);
    Expect(next.map == u"Mine" && next.portal == u"Door" && next.options == Options{ u"chapter=Bus", u"Name=Murphy", u"new" }, "going on from a map");
    next = ReadAddress(&bus, u"Mine", Travel::Partial);
    Expect(next.portal.empty() && next.options == Options{ u"chapter=Bus", u"Name=Murphy" }, "or only with the same options");
    next = ReadAddress(&bus, u"Mine?team=2");
    Expect(next.options == Options{ u"team=2", u"Name=Murphy" }, "who plays stays always");
    next = ReadAddress(&bus, u"Mine?Name=Anne");
    Expect(next.options == Options{ u"Name=Anne" }, "unless it is somebody else");
    next = ReadAddress(&bus, u"?restart", Travel::Relative);
    Expect(next.map == u"Bus_01" && next.options.back() == u"restart", "the same map once more");

    // Other computers, files and kinds
    next = ReadAddress(nullptr, u"10.0.0.5:1234/Mine/Gate/");
    Expect(next.host == u"10.0.0.5" && next.port == 1234 && next.map == u"Mine" && next.portal == u"Gate" && AddressText(next) == u"10.0.0.5:1234/Mine#Gate", "another computer");
    next = ReadAddress(nullptr, u"some.place");
    Expect(next.host == u"some.place" && next.map == u"SHMenu", "whose first map is the usual one");
    next = ReadAddress(nullptr, u"Mine.umap");
    Expect(next.host.empty() && next.map == u"Mine.umap" && ReadAddress(nullptr, u"Mine.umaps").host == u"Mine.umaps", "a file is no computer");
    next = ReadAddress(nullptr, u"D:\\Maps\\Mine.umap#Gate");
    Expect(next.map == u"D:\\Maps\\Mine.umap" && next.portal.empty() && next.valid, "a file on a disk");
    next = ReadAddress(nullptr, u"http://some.place:-5/page/two");
    Expect(next.protocol == u"http" && next.host == u"some.place" && next.port == -5 && next.map == u"page/two" && AddressText(next) == u"http://some.place:-5/page/two", "another kind of address");

    // Those that are none
    for (const char16_t* const wrong : { u"", u"Mine?a:b", u"Mine#a/b", u"/Mine", u"Mine/Gate/more", u"ht#tp:Mine?/" })
    {
        const MapAddress none = ReadAddress(nullptr, wrong);
        Expect(!none.valid && none.map == u"SHMenu" && none.options.empty(), "no address");
    }
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
