#pragma once
// The address of a map: where a player is, or goes to.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Native
{
    // "Map?option?option=value#portal". Object.URL
    struct MapAddress
    {
        std::u16string protocol = u"unreal", host, map = u"SHMenu", portal;
        int32_t port = 7777;
        std::vector<std::u16string> options;
        bool valid = true;
        bool operator==(const MapAddress&) const = default;
    };
    enum class Travel : uint8_t { Absolute, Partial, Relative }; // what stays of the address before: nothing, the options, or also the map

    MapAddress ReadAddress(const MapAddress* before, std::u16string_view text, Travel how = Travel::Absolute); // 8275CF48
    std::u16string AddressText(const MapAddress& address, bool whole = false);                                 // 8275DC58
    std::optional<std::u16string> OptionOf(const MapAddress& address, std::u16string_view name);               // 8275E410: what stands after it; `name` may end with "="
    void AddOption(MapAddress& address, std::u16string_view option);                                           // 8275DFA8
}
