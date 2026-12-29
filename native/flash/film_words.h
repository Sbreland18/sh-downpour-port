#pragma once
// For tests: small Flash movies and the code of their scripts, put together as a compiler would.

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace TestFilm
{
    // ---- The code of a script, put together as a compiler would ----

    using Bytes = std::vector<uint8_t>;
    inline Bytes operator+(Bytes a, const Bytes& b) { return a.insert(a.end(), b.begin(), b.end()), a; }
    inline void Two(Bytes& to, uint32_t v) { to.push_back(uint8_t(v)), to.push_back(uint8_t(v >> 8)); }
    inline void Four(Bytes& to, uint32_t v) { Two(to, v), Two(to, v >> 16); }
    inline void Word(Bytes& to, const std::string& text) { to.insert(to.end(), text.begin(), text.end()), to.push_back(0); }
    inline Bytes Op(uint8_t code) { return { code }; }
    inline Bytes Long(uint8_t code, const Bytes& what)
    {
        Bytes out{ code };
        return Two(out, uint32_t(what.size())), out + what;
    }
    inline Bytes K(const char* text)
    {
        Bytes out{ 0 };
        return Word(out, text), Long(0x96, out);
    }
    inline Bytes K(int32_t v)
    {
        Bytes out{ 7 };
        return Four(out, uint32_t(v)), Long(0x96, out);
    }
    inline Bytes K(double v)
    {
        uint64_t bits;
        std::memcpy(&bits, &v, 8);
        Bytes out{ 6 }; // the upper half first
        return Four(out, uint32_t(bits >> 32)), Four(out, uint32_t(bits)), Long(0x96, out);
    }
    inline Bytes Register(uint8_t i) { return Long(0x96, { 4, i }); }
    inline Bytes V(const char* name) { return K(name) + Op(0x1C); }
    inline Bytes SetV(const char* name, const Bytes& v) { return K(name) + v + Op(0x1D); }
    inline Bytes Dot(const Bytes& of, const char* name) { return of + K(name) + Op(0x4E); }
    inline Bytes SetM(const Bytes& of, const char* name, const Bytes& v) { return of + K(name) + v + Op(0x4F); }
    inline Bytes Two(uint8_t op, const Bytes& a, const Bytes& b) { return a + b + Op(op); }
    inline Bytes Add(const Bytes& a, const Bytes& b) { return Two(0x47, a, b); }
    inline Bytes Arguments(std::initializer_list<Bytes> values)
    {
        Bytes out;
        for (auto one = values.end(); one != values.begin();)
            out = out + *--one;
        return out + K(int32_t(values.size()));
    }
    inline Bytes CallF(const char* name, std::initializer_list<Bytes> values = {}) { return Arguments(values) + K(name) + Op(0x3D); }
    inline Bytes CallM(const Bytes& of, const char* name, std::initializer_list<Bytes> values = {}) { return Arguments(values) + of + K(name) + Op(0x52); }
    inline Bytes New(const char* name, std::initializer_list<Bytes> values = {}) { return Arguments(values) + K(name) + Op(0x40); }
    inline Bytes ListOf(std::initializer_list<Bytes> values) { return Arguments(values) + Op(0x42); }
    inline Bytes ObjectOf(std::initializer_list<std::pair<const char*, Bytes>> values)
    {
        Bytes out;
        for (const auto& [name, v] : values)
            out = out + K(name) + v;
        return out + K(int32_t(values.size())) + Op(0x43);
    }
    inline Bytes Do(const Bytes& what) { return what + Op(0x17); }
    inline Bytes Return(const Bytes& v) { return v + Op(0x3E); }
    inline Bytes Function1(const char* name, std::initializer_list<const char*> parameters, const Bytes& body)
    {
        Bytes head;
        Word(head, name), Two(head, uint32_t(parameters.size()));
        for (const char* const one : parameters)
            Word(head, one);
        return Two(head, uint32_t(body.size())), Long(0x9B, head) + body;
    }
    // With `this` in register 1 and the first parameter in register 2
    inline Bytes Function2(const char* parameter, const Bytes& body)
    {
        Bytes head;
        Word(head, ""), Two(head, 1), head.push_back(3), Two(head, 0x0001), head.push_back(2), Word(head, parameter), Two(head, uint32_t(body.size()));
        return Long(0x8E, head) + body;
    }
    inline Bytes Skip(uint8_t op, int32_t by)
    {
        Bytes out;
        return Two(out, uint32_t(by)), Long(op, out);
    }
    inline Bytes If(const Bytes& when, const Bytes& then, const Bytes& other = {})
    {
        return when + Op(0x12) + Skip(0x9D, int32_t(then.size()) + (other.empty() ? 0 : 5)) + then + (other.empty() ? Bytes() : Skip(0x99, int32_t(other.size())) + other);
    }
    inline Bytes While(const Bytes& when, const Bytes& body)
    {
        const Bytes test = when + Op(0x12) + Skip(0x9D, int32_t(body.size()) + 5);
        return test + body + Skip(0x99, -int32_t(test.size() + body.size() + 5));
    }
    inline Bytes Tell(std::initializer_list<Bytes> values) // the game, by ExternalInterface.call
    {
        return Do(CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "call", values));
    }

    // ---- A movie's file ----

    struct Bits
    {
        Bytes out;
        uint32_t left = 0;
        void Put(int32_t v, uint32_t count)
        {
            while (count-- > 0)
            {
                if (!left)
                    out.push_back(0), left = 8;
                out.back() |= uint8_t((uint32_t(v) >> count & 1) << --left);
            }
        }
        void PutBox(int32_t l, int32_t t, int32_t r, int32_t b) { left = 0, Put(16, 5), Put(l, 16), Put(r, 16), Put(t, 16), Put(b, 16), left = 0; }
    };
    inline Bytes Tag(uint32_t kind, const Bytes& what)
    {
        Bytes out;
        if (what.size() < 63)
            return Two(out, kind << 6 | uint32_t(what.size())), out + what;
        return Two(out, kind << 6 | 63), Four(out, uint32_t(what.size())), out + what;
    }
    inline const Bytes kShow = Tag(1, {});
    inline Bytes Runs(const Bytes& code) { return Tag(12, code + Op(0)); }
    inline Bytes At(int32_t x, int32_t y) // only a place, in twips
    {
        Bits bits;
        bits.Put(0, 2), bits.Put(16, 5), bits.Put(x, 16), bits.Put(y, 16);
        return bits.out;
    }
    inline Bytes PlaceNew(uint16_t depth, uint16_t character, const char* name, int32_t x, int32_t y)
    {
        Bytes out{ uint8_t(0x06 | (name ? 0x20 : 0)) };
        Two(out, depth), Two(out, character), out = out + At(x, y);
        if (name)
            Word(out, name);
        return Tag(26, out);
    }
    inline Bytes Move(uint16_t depth, int32_t x, int32_t y)
    {
        Bytes out{ 0x05 };
        return Two(out, depth), Tag(26, out + At(x, y));
    }
    inline Bytes TakeAway(uint16_t depth)
    {
        Bytes out;
        return Two(out, depth), Tag(28, out);
    }
    inline Bytes ClipOf(uint16_t id, uint16_t frames, const Bytes& steps)
    {
        Bytes out;
        return Two(out, id), Two(out, frames), Tag(39, out + steps + Tag(0, {}));
    }
    inline Bytes Label(const char* name)
    {
        Bytes out;
        return Word(out, name), Tag(43, out);
    }
    inline Bytes Export(uint16_t id, const char* name)
    {
        Bytes out;
        return Two(out, 1), Two(out, id), Word(out, name), Tag(56, out);
    }
    inline Bytes Begins(uint16_t sprite, const Bytes& code)
    {
        Bytes out;
        return Two(out, sprite), Tag(59, out + code + Op(0));
    }
    // A triangle of 100 by 100 pixels: (0,0), (100,0), (0,100)
    inline Bytes Triangle(uint16_t id)
    {
        Bytes out;
        Two(out, id);
        Bits bits;
        bits.PutBox(0, 0, 2000, 2000);
        bits.out = bits.out + Bytes{ 1, 0x00, 255, 0, 0, 0, 0x10 }; // one fill, no line; one bit for a fill
        bits.Put(0, 1), bits.Put(0x02 | 0x01, 5), bits.Put(1, 5), bits.Put(0, 1), bits.Put(0, 1), bits.Put(1, 1); // to (0, 0), fill 0
        const auto edge = [&](int32_t x, int32_t y) { bits.Put(3, 2), bits.Put(13, 4), bits.Put(1, 1), bits.Put(x, 15), bits.Put(y, 15); };
        edge(2000, 0), edge(-2000, 2000), edge(0, -2000), bits.Put(0, 6);
        return Tag(2, out + bits.out);
    }
    inline Bytes File(const Bytes& tags)
    {
        Bits box;
        box.PutBox(0, 0, 12800, 7200);
        Bytes body = box.out + Bytes{ 0, 10, 1, 0 } + tags + Tag(0, {}), out{ 'F', 'W', 'S', 8 };
        return Four(out, uint32_t(body.size() + 8)), out + body;
    }
}
