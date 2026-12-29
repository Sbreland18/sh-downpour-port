// The wounds that can be seen on somebody, on small packages made here (no game data). The comparison with the original is RunWounds in
// native/parity/saves_parity.inl.

#include "engine.h"
#include "sequences.h"
#include "test_words.h"
#include "wounds.h"

#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype", root);
        const int32_t actor = cls("Actor", root, "Vector: Location flag: bDeleteMe"), material = cls("MaterialInterface", root, "");
        cls("WorldInfo", actor, "one: Game real: DeltaSeconds"), cls("Pawn", actor, "one: Mesh whole: Health HealthMax"), cls("SkeletalMesh", root, "things: Materials");
        const int32_t component = cls("ActorComponent", root, "one: Owner whole: Scene flag: bAttached bNeedsReattach bNeedsUpdateTransform");
        cls("SkeletalMeshComponent", cls("PrimitiveComponent", component, ""), "one: SkeletalMesh things: Materials");
        const int32_t texture = cls("Texture", root, "");
        cls("Texture2D", texture, "whole: SizeX SizeY"), cls("TextureRenderTarget2D", texture, "whole: SizeX SizeY byte: Format flag: bForceLinearGamma"), cls("TextureCube", texture, "");
        words.Structure("Guid", "whole: A B C D"), words.Structure("TextureParameterValue", "name: ParameterName one: ParameterValue Guid: ExpressionGUID");
        cls("Material", material, ""), cls("MaterialInstanceConstant", cls("MaterialInstance", material, "one: Parent"), "list-TextureParameterValue: TextureParameterValues");
        return m.Finish();
    }

    std::vector<uint8_t> Ours()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("OurMaterialInstanceConstant", m.Import("Engine", "MaterialInstanceConstant"), words("one: RenderTarget"));
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.structures["Vector"] = m.Import("Engine", "Vector");
        t.Class("SHPawn", m.Import("Engine", "Pawn"), {});
        words.Structure("HitZoneCoordinates", "real: U V X Y Z Range Strength byte: RenderTargetChannelType flag: EventSpecific"), words.Structure("HitZoneData", "name: SkeletalMeshResource whole: ScarCount list-HitZoneCoordinates: Coordinates");
        t.Class("SHGameInfo", m.Import("Engine", "Actor"), words("list-HitZoneData: m_PawnHitZonesData"));
        words.Structure("Hit", "whole: Index real: hitStrength fadeoutStrength flag: fadeoutState");
        std::vector<Task> tasks{ { "Initialize", "whole: Scars", "" }, { "UpdateHitEffect", "", "" }, { "AddHit", "Vector: Where real: Strength", "" }, { "RemoveHit", "", "" }, { "ForceHitZonesUpdate", "", "" }, { "AddRandomScar", "real: Strength", "" }, { "AddESHit", "whole: Which", "" }, { "RemoveESHit", "whole: Which", "" } };
        std::vector<Member> members = words("one: RTResource TextureSprite real: HitDecayTime byte: ActiveMeshIndex LastActiveMeshIndex real: LastPlayersHealth Vector: LastPlayersHitLocation real: SpriteSizeFactorX SpriteSizeFactorY flag: DataInitialized bRenderHalfFrameRateSwitch list-Hit: InitializedHits InitializedScars");
        members.push_back(t.List("UsedHits", "BoolProperty"));
        const int32_t cls = m.Add("Class", "SHPawnHitEffectBase", 0);
        std::vector<std::pair<const char*, int32_t>> all;
        for (const Task& task : tasks)
        {
            std::vector<Member> given = words(task.parameters);
            for (Member& v : given)
                v.flags |= kParameter;
            all.push_back({ task.name, build.Add(cls, task.name, 0, kDefined | kNative, given, nullptr).object });
        }
        m.PutName(m.Data(build.AddClass("SHPawnHitEffectBase", anything, members, all, 0, "None", cls).defaults), "None");
        return m.Finish();
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        ScriptObject *info = nullptr, *game = nullptr, *man = nullptr, *mesh = nullptr, *skin = nullptr, *other = nullptr, *wounds = nullptr, *spot = nullptr;
        std::vector<EngineState::Spot> spots;
        ScriptObject* painted = nullptr;
        int made = 0, paintings = 0;

        auto make(const std::u16string& cls, std::u16string path = {}) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            if (path.empty())
                path = u"Town.thing" + std::u16string(number.begin(), number.end());
            return *world.Create(program.Find(cls), path);
        }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); }
        auto whole(ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); }
        auto list(ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); }
        static auto more(const Members& of, const char16_t* n)
        {
            ScriptArray& all = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), all, all.count, 1);
            return of.InList(n, all.count - 1);
        }
        auto of(ScriptObject& o) { return Members(machine, *o.type, o.data); }
        auto hit(int32_t i) { return InList(machine, *wounds, u"InitializedHits", list(*wounds, u"InitializedHits"), i); }
        int hits() { return list(*wounds, u"InitializedHits").count; }
        std::string used()
        {
            const ScriptArray& all = list(*wounds, u"UsedHits");
            std::string text;
            for (int32_t i = 0; i < all.count; i++)
                text += reinterpret_cast<const bool*>(all.data)[i] ? '1' : '0';
            return text;
        }
        template <class Problem = ScriptError> static bool fails(const std::function<void()>& what)
        {
            try
            {
                what();
            }
            catch (const Problem&)
            {
                return true;
            }
            return false;
        }
        void part(const Members& of_mesh, float x, uint8_t channel, bool special, float u = 0.5f)
        {
            const Members one = more(of_mesh, u"Coordinates");
            one.Get<float>(u"X") = x, one.Get<float>(u"U") = u, one.Get<float>(u"V") = 0.25f, one.Get<float>(u"Range") = 0.5f, one.Get<uint8_t>(u"RenderTargetChannelType") = channel, one.Get<bool>(u"EventSpecific") = special;
        }
        void begin(int32_t scars = 0) { machine.Tell(*wounds, u"Initialize", scars); }
        void turn() { machine.Tell(*wounds, u"UpdateHitEffect"); }
        void strike(float x) { machine.Tell(*wounds, u"AddHit", Vector{ x, 0, 0 }, 0.5f); }

        explicit Test(ScriptProgram& p) : program(p)
        {
            RegisterWounds(machine, state);
            info = &make(u"Engine.WorldInfo"), man = &make(u"SHGame.SHPawn"), mesh = &make(u"Engine.SkeletalMeshComponent"), skin = &make(u"Engine.SkeletalMesh", u"Town.Skin"), other = &make(u"Engine.SkeletalMesh", u"Town.Other"), wounds = &make(u"SHGame.SHPawnHitEffectBase"), spot = &make(u"Engine.Texture2D");
            state.levels.resize(1), state.levels[0].actors = { info }, state.transient = &make(u"Engine.Object", u"Transient");
            state.paint_wounds = [this](ScriptObject& picture, ScriptObject* with, const std::vector<EngineState::Spot>& all) { painted = &picture, spots = all, paintings += with == spot; };
        }

        void Beginning()
        {
            Expect(fails([&] { begin(); }), "nobody has wounds");
            in(*wounds, u"Outer") = man;
            Expect(fails([&] { begin(); }), "nor somebody whom one can't see");
            in(*man, u"Mesh") = mesh, yes(*wounds, u"DataInitialized") = true, begin();
            ScriptObject* const picture = in(*wounds, u"RTResource");
            Expect(picture && Steps::Is(machine, *picture, u"Engine.TextureRenderTarget2D") && whole(*picture, u"SizeX") == 128 && whole(*picture, u"SizeY") == 128 && byte(*picture, u"Format") == 2 && yes(*picture, u"bForceLinearGamma") && !yes(*wounds, u"DataInitialized"), "a picture for wounds, but without a game nobody is described");
            game = &make(u"SHGame.SHGameInfo"), in(*info, u"Game") = game, in(*mesh, u"SkeletalMesh") = skin;
            const auto described = [&](const char16_t* as) { const Members one = more(of(*game), u"m_PawnHitZonesData"); one.Get<ScriptName>(u"SkeletalMeshResource") = machine.NameFrom(as); return one; };
            const Members first = described(u"SkeletalMesh'Town.Other'");
            part(first, 0, 0, false), part(first, 10, 1, false);
            begin();
            Expect(in(*wounds, u"RTResource") != picture && !yes(*wounds, u"DataInitialized"), "others are");
            const Members second = described(u"skeletalmesh'town.skin'");
            part(second, 0, 0, false), part(second, 10, 1, false), part(second, 11, 2, false), part(second, 12, 0, true), part(second, 20, 1, false, 0.75f);

            // Its materials show the picture
            ScriptObject &usual = make(u"Engine.Material"), &own = make(u"Engine.MaterialInstanceConstant"), &strange = make(u"Engine.MaterialInstanceConstant");
            for (int i = 0; i < 3; i++)
                Steps::Append(machine, *skin, u"Materials", &usual);
            for (ScriptObject* const one : { &own, &strange })
                Steps::Append(machine, *mesh, u"Materials", one);
            in(own, u"Parent") = &usual, begin();
            Expect(yes(*wounds, u"DataInitialized") && byte(*wounds, u"ActiveMeshIndex") == 1 && byte(*wounds, u"LastActiveMeshIndex") == 0 && used() == "00000", "somebody who is described");
            const auto shows = [&](ScriptObject* o) { const ScriptArray& all = list(*o, u"TextureParameterValues"); return all.count == 1 && InList(machine, *o, u"TextureParameterValues", all, 0).Get<ScriptObject*>(u"ParameterValue") == in(*wounds, u"RTResource"); };
            const ScriptArray& materials = list(*mesh, u"Materials");
            ScriptObject *const b = Steps::At(materials, 1), *const c = Steps::At(materials, 2);
            Expect(materials.count == 3 && Steps::At(materials, 0) == &own && shows(&own), "their own material shows it");
            Expect(b != &strange && c != &usual && b != c && shows(b) && shows(c) && in(*b, u"Parent") == &usual && in(*b, u"RenderTarget") == in(*wounds, u"RTResource") && in(*b, u"Outer") == state.transient, "others get one that does");
        }

        void Hitting()
        {
            whole(*man, u"Health") = whole(*man, u"HealthMax") = 100, real(*wounds, u"LastPlayersHealth") = 100;
            strike(9);
            Expect(hits() == 0, "somebody well has no wounds");
            whole(*man, u"Health") = 70, strike(11);
            Expect(hits() == 1 && used() == "01000" && hit(0).Get<int32_t>(u"Index") == 1 && hit(0).Get<float>(u"hitStrength") == 0.5f && hit(0).Get<float>(u"fadeoutStrength") == 1 && real(*wounds, u"LastPlayersHealth") == 70, "a wound where they were hit, on skin that can have one");
            whole(*man, u"Health") = 40, strike(11);
            Expect(hits() == 2 && used() == "01001" && hit(1).Get<int32_t>(u"Index") == 4, "the next one beside it");
            // The picture every other time
            real(*wounds, u"SpriteSizeFactorX") = 2, real(*wounds, u"SpriteSizeFactorY") = 1, whole(*spot, u"SizeX") = 16, whole(*spot, u"SizeY") = 8, real(*wounds, u"HitDecayTime") = 2, real(*info, u"DeltaSeconds") = 0.5f;
            in(*wounds, u"TextureSprite") = spot, turn(), turn();
            Expect(paintings == 1 && painted == in(*wounds, u"RTResource") && spots.size() == 2, "all are painted");
            Expect(spots[0].width == 16 && spots[0].height == 4 && spots[0].x == 56 && spots[0].y == 30 && spots[0].colour == std::array<float, 4>{ 0, 1, 0, 1 } && spots[1].x == 88, "each in its place");
            machine.Tell(*wounds, u"AddRandomScar", 1.0f), turn(), turn();
            Expect(list(*wounds, u"InitializedScars").count == 1 && spots.size() == 3 && spots[0].colour == std::array<float, 4>{ 0, 0, 1, 1 } && spots[0].width < 16, "a scar");
            // Health comes back
            whole(*man, u"Health") = 100, turn();
            Expect(used() == "00000" && hit(0).Get<bool>(u"fadeoutState") && real(*wounds, u"LastPlayersHealth") == 100, "whoever gets well");
            turn();
            Expect(spots.size() == 3 && spots[1].colour[1] == 0.75f && hits() == 2, "sees them fade");
            for (int i = 0; i < 6; i++)
                turn();
            Expect(hits() == 0 && spots.size() == 1, "until they are gone");
            // Parts for level scripts
            const auto special = [&](const char16_t* what, int32_t which) { machine.Tell(*wounds, what, which); };
            for (const int32_t which : { -1, 0, 9 })
                special(u"AddESHit", which), special(u"RemoveESHit", which);
            Expect(hits() == 0, "only some parts are for level scripts");
            special(u"RemoveESHit", 3), special(u"AddESHit", 3), special(u"AddESHit", 3);
            Expect(hits() == 1 && used() == "00010", "which hurt them once");
            whole(*man, u"Health") = 70, strike(0), special(u"RemoveESHit", 3);
            Expect(used() == "10000" || used() == "00000", "and let them heal");
            Expect(hit(0).Get<bool>(u"fadeoutState"), "in the same way");
            machine.Tell(*wounds, u"RemoveHit");
            bool all = true;
            for (int i = 0; i < hits(); i++)
                all = all && hit(i).Get<bool>(u"fadeoutState");
            Expect(all && used() == "00000", "all at once");
        }

        void Changing()
        {
            ResizeArray(ElementOf(machine, *wounds, u"InitializedHits"), list(*wounds, u"InitializedHits"), 0), ResizeArray(ElementOf(machine, *wounds, u"InitializedScars"), list(*wounds, u"InitializedScars"), 0);
            whole(*man, u"Health") = 70, strike(11);
            const int before = paintings;
            yes(*wounds, u"bRenderHalfFrameRateSwitch") = true, in(*mesh, u"SkeletalMesh") = other, whole(*man, u"HealthMax") = 100, machine.Tell(*wounds, u"ForceHitZonesUpdate");
            Expect(byte(*wounds, u"ActiveMeshIndex") == 0 && byte(*wounds, u"LastActiveMeshIndex") == 1 && used() == "01" && hit(0).Get<int32_t>(u"Index") == 1 && paintings == before + 1, "somebody with another skin has them where they were");
            in(*mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"), machine.Tell(*wounds, u"ForceHitZonesUpdate"), machine.Tell(*wounds, u"AddRandomScar", 1.0f), strike(0);
            Expect(!yes(*wounds, u"DataInitialized") && list(*wounds, u"InitializedScars").count == 0 && hits() == 1, "or none, if nobody has described it");
            in(*mesh, u"SkeletalMesh") = skin, machine.Tell(*wounds, u"ForceHitZonesUpdate"), hit(0).Get<int32_t>(u"Index") = 7;
            Expect(fails([&] { machine.Tell(*wounds, u"RemoveHit"); }) && fails([&] { yes(*wounds, u"bRenderHalfFrameRateSwitch") = true, turn(); }), "a wound beside the skin");
            in(*mesh, u"SkeletalMesh") = other;
            Expect(fails([&] { machine.Tell(*wounds, u"ForceHitZonesUpdate"); }), "also on the skin of before");
            hit(0).Get<int32_t>(u"Index") = 0, in(*wounds, u"TextureSprite") = &make(u"Engine.TextureCube"), yes(*wounds, u"DataInitialized") = yes(*wounds, u"bRenderHalfFrameRateSwitch") = true;
            Expect(fails<NotWritten>([&] { turn(); }), "a picture that is not flat is not written, and says so");
            in(*wounds, u"TextureSprite") = nullptr, yes(*wounds, u"bRenderHalfFrameRateSwitch") = true, turn();
            Expect(spots.empty(), "and without one there is nothing to paint");
        }

        void Run() { Beginning(), Hitting(), Changing(); }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    try
    {
        for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurEngine", Ours() }, std::pair{ u"SHGame", Game() } })
        {
            auto package = Package::Parse(bytes, error);
            if (!package || !program.Add(name, std::move(*package), error))
            {
                std::printf("FAIL: %s\n", error.c_str());
                return 1;
            }
        }
        Test(program).Run();
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
