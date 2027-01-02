// The language of the scripts in Flash movies, one expression after another: what ActionScript 2 says comes out of it. Then code that is broken. On small
// movies made here (no game data).

#include "byte_reader.h"
#include "language_words.h"
#include "playback.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

int main()
{
    using namespace Native;
    using namespace Native::Flash;
    using namespace TestFilm;
    int failures = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        if (!ok)
            std::printf("FAIL: %s\n", what.c_str()), failures++;
    };
    try
    {
        Flash::Host host;
        host.random = [] { return 0.5; };
        Playback p(ReadMovie(FilmOfExpressions()), host);
        for (size_t i = 0; const Expression& one : kExpressions)
        {
            std::u16string name = u"_root.r";
            for (const char c : std::to_string(i))
                name.push_back(char16_t(c));
            std::string is;
            for (const char16_t c : p.Scripts().ToText(p.GetVariable(name)))
                is.push_back(char(c));
            expect(is == one.is, "expression " + std::to_string(i++) + " is \"" + is + "\", not \"" + one.is + "\"");
        }

        // Code that is broken, or that nobody has written
        const std::pair<Bytes, const char*> kBroken[] = { { { 0x96 }, "ends early" }, { { 0x96, 9, 0, 1 }, "longer than its code" }, { Long(0x96, { 7, 1 }), "ends early" }, { Long(0x96, { 0, 'a' }), "ends early" }, { Long(0x96, { 10 }), "unknown kind" }, { Skip(0x99, 99), "jump out" },
            { Skip(0x99, -99), "jump out" }, { Long(0x9B, { 'f' }), "head of a function" }, { Long(0x9B, { 'f', 0, 0, 0, 99, 0 }), "longer than its code" }, { Op(0x7F), "the action 127" } };
        for (const auto& [broken, why] : kBroken)
        {
            std::string said = "nothing";
            try
            {
                Playback q(ReadMovie(File(Runs(broken) + kShow)), host);
            }
            catch (const std::exception& e)
            {
                said = e.what();
            }
            expect(said.find(why) != std::string::npos, std::string("broken code: ") + why + ", it said: " + said);
        }
    }
    catch (const std::exception& e)
    {
        expect(false, e.what());
    }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
