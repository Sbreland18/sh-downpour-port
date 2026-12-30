#include "map_address.h"

#include <algorithm>
#include <array>

namespace Native
{
    namespace
    {
        using Text = std::u16string;
        using View = std::u16string_view;

        char16_t Small(char16_t c) { return c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c; }
        bool Same(View a, View b)
        {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char16_t x, char16_t y) { return Small(x) == Small(y); });
        }
        bool Begins(View text, View with) { return text.size() >= with.size() && Same(text.substr(0, with.size()), with); }
        bool IsPlain(View text) { return text.find_first_of(u":/?#") == View::npos; } // 8275CD10
        bool IsLetter(char16_t c) { return (Small(c) >= u'a' && Small(c) <= u'z') || (c >= u'0' && c <= u'9'); }

        int32_t Number(View text) // 82FE55B8
        {
            size_t i = 0;
            while (i < text.size() && (text[i] == u' ' || (text[i] >= 9 && text[i] <= 13)))
                i++;
            const bool minus = i < text.size() && text[i] == u'-';
            if (i < text.size() && (text[i] == u'-' || text[i] == u'+'))
                i++;
            uint32_t value = 0;
            for (; i < text.size() && text[i] >= u'0' && text[i] <= u'9'; i++)
                value = value * 10 + (text[i] - u'0');
            return int32_t(minus ? 0 - value : value);
        }

        // Of a level, for the player's computer, and not for a file or another computer
        bool IsFile(View text, size_t dot)
        {
            for (const View kind : { View(u"umap"), View(u"usa"), View(u"demo") })
                if (Begins(text.substr(dot + 1), kind) && (dot + 1 + kind.size() == text.size() || !IsLetter(text[dot + 1 + kind.size()])))
                    return true;
            return false;
        }
    }

    std::optional<Text> OptionOf(const MapAddress& address, View name)
    {
        if (!name.empty())
            for (const Text& option : address.options)
                if (Begins(option, name))
                {
                    if (name.back() == u'=' || option.size() == name.size())
                        return option.substr(name.size());
                    if (option[name.size()] == u'=')
                        return option.substr(name.size()); // the original leaves the sign there
                }
        return std::nullopt;
    }

    void AddOption(MapAddress& address, View option)
    {
        const View name = option.substr(0, option.find(u'='));
        const auto known = std::ranges::find_if(address.options, [&](const Text& one) { return Begins(one, name) && (one.size() == name.size() || one[name.size()] == u'='); });
        if (known != address.options.end())
            *known = option;
        else
            address.options.emplace_back(option);
    }

    MapAddress ReadAddress(const MapAddress* before, View given, Travel how)
    {
        const MapAddress usual;
        MapAddress a;
        if (how == Travel::Relative)
            a.protocol = before->protocol, a.host = before->host, a.map = before->map, a.portal = before->portal, a.port = before->port;
        if (how != Travel::Absolute)
            for (const Text& option : before->options)
                if (std::ranges::none_of(std::array<View, 5>{ u"PUSH", u"POP", u"PEER", u"LOAD", u"QUIET" }, [&](View one) { return Same(option, one); }))
                    a.options.push_back(option);
        const auto wrong = [&] {
            a = {};
            a.valid = false;
            return a;
        };
        while (given.starts_with(u' '))
            given.remove_prefix(1);

        Text text(given.substr(0, given.find_first_of(u"?#")));
        for (size_t at = text.size(); at < given.size();)
        {
            const char16_t sign = given[at];
            const size_t next = std::min(given.find_first_of(u"?#", at + 1), given.size());
            const View part = given.substr(at + 1, next - at - 1);
            if (!IsPlain(part))
                return wrong();
            if (sign == u'?')
                AddOption(a, part);
            else
                a.portal = part;
            at = next;
        }

        bool host = false, map = false; // whether the text says which
        const auto of_disk = text.size() > 2 && text[1] == u':';
        if (of_disk)
        {
            a.protocol = usual.protocol, a.host = usual.host, a.map = text, a.portal = usual.portal, a.host.clear();
            host = map = true, text.clear();
        }
        else
        {
            const size_t colon = text.find(u':');
            if (const size_t dot = text.find(u'.'); colon != Text::npos && colon > 1 && (dot == Text::npos || colon < dot))
                a.protocol = text.substr(0, colon), text.erase(0, colon + 1);
            if (text.starts_with(u'/'))
            {
                if (!text.starts_with(u"//"))
                    return wrong();
                text.erase(0, 2), host = true, a.host.clear();
            }
            const size_t dot = text.find(u'.');
            if (dot != Text::npos && dot > 0 && !IsFile(text, dot))
            {
                const size_t slash = text.find(u'/');
                Text where = text.substr(0, slash);
                text = slash == Text::npos ? Text() : text.substr(slash + 1);
                if (const size_t at = where.find(u':'); at != Text::npos)
                    a.port = Number(View(where).substr(at + 1)), where.resize(at);
                a.host = where;
                a.map = Same(a.protocol, usual.protocol) ? usual.map : Text();
                host = true;
            }
        }
        if (how == Travel::Absolute && before && Same(a.protocol, usual.protocol))
            for (const Text& option : before->options)
                if (std::ranges::any_of(std::array<View, 7>{ u"Name=", u"Team=", u"Class=", u"Skin=", u"Face=", u"Voice=", u"OverrideClass=" }, [&](View one) { return Begins(option, one); }))
                {
                    const Text name = option.substr(0, option.find(u'='));
                    if (OptionOf(a, name).value_or(Text()).empty())
                        a.options.push_back(option);
                }
        if (!text.empty())
        {
            View rest = text;
            if (Same(a.protocol, usual.protocol))
            {
                map = true;
                if (const size_t slash = rest.find(u'/'); slash != View::npos)
                {
                    View portal = rest.substr(slash + 1);
                    if (const size_t end = portal.find(u'/'); end != View::npos)
                    {
                        if (end + 1 != portal.size())
                            return wrong();
                        portal = portal.substr(0, end);
                    }
                    a.portal = portal, rest = rest.substr(0, slash);
                }
            }
            a.map = rest;
        }
        if (!IsPlain(a.protocol) || !IsPlain(a.host) || !IsPlain(a.portal) || (!host && !map && a.options.empty()))
            return wrong();
        return a;
    }

    Text AddressText(const MapAddress& a, bool whole)
    {
        const MapAddress usual;
        Text text;
        if (!Same(a.protocol, usual.protocol) || whole)
        {
            text = a.protocol + u":";
            if (!Same(a.host, usual.host))
                text += u"//";
        }
        if (!Same(a.host, usual.host) || a.port != usual.port)
        {
            text += a.host;
            if (a.port != usual.port)
            {
                const std::string port = std::to_string(a.port);
                text += u":" + Text(port.begin(), port.end());
            }
            text += u"/";
        }
        text += a.map;
        for (const Text& option : a.options)
            text += u"?" + option;
        if (!a.portal.empty())
            text += u"#" + a.portal;
        return text;
    }
}
