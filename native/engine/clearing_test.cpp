// What nobody needs any more goes, with things made here (no game data). The comparison with the original is native/parity/clearing_parity.inl.

#include "things_people.h"

#include "clearing.h"
#include "pickups.h"
#include "sequences.h"

namespace
{
    // A package with one thing in it, whose size is stored
    std::vector<uint8_t> Shelf()
    {
        using namespace TestPackage;
        Maker m;
        const int32_t vase = m.AddOf(m.Import("Engine", "Actor"), "Vase", 0);
        Bytes& b = m.Data(vase);
        b.U32(0), m.PutName(b, "DrawScale"), m.PutName(b, "FloatProperty"), b.U32(4), b.U32(0), b.U32(0x40400000), m.PutName(b, "None");
        return m.Finish();
    }
    ScriptProgram& WithShelf(ScriptProgram& program)
    {
        std::string error;
        auto package = Package::Parse(Shelf(), error);
        if (!package || !program.Add(u"Shelf", std::move(*package), error))
            throw ScriptError(error);
        return program;
    }

    struct Clearings : Things
    {
        explicit Clearings(ScriptProgram& given) : Things(WithShelf(given)) {}

        std::unique_ptr<Holder> kept;
        auto room() -> Person&
        {
            kept = std::make_unique<Holder>(holder());
            Person& p = world_of(*kept);
            p.state.world = p.info, p.state.engine = &make(u"Engine.GameEngine"), p.state.transient = &make(u"Engine.Object");
            p.state.always = [](const ScriptObject& o) { return o.is_template; };
            p.state.playing = true, yes(*p.info, u"bBegunPlay") = true;
            return p;
        }
        auto lives(const ScriptObject& o) { return o.data != nullptr; }

        void Finds()
        {
            Person& p = room();
            auto& actors = p.state.levels[0].actors;
            ScriptObject &post = make(u"Engine.Actor"), &owner = make(u"Engine.Actor"), &leaves = make(u"Engine.Actor"), &under = make(u"Engine.Actor"), &one = make(u"Engine.Actor"), &other = make(u"Engine.Actor"),
                         &stays = make(u"Engine.Actor"), &inner = make(u"Engine.Actor"), &heard = make(u"Engine.Actor");
            actors = { p.info, &post, &leaves };
            in(post, u"Owner") = &owner, in(post, u"Base") = &leaves, yes(leaves, u"bDeleteMe") = true;
            put(post, u"Attached", &leaves), put(post, u"Attached", &under), more(post, u"Timers").Get<ScriptObject*>(u"TimerObj") = &heard;
            in(one, u"Owner") = &other, in(other, u"Owner") = &one;
            Inside(machine, stays, u"ObjectFlags").Get<uint32_t>(u"B") |= 0x4000, in(stays, u"Owner") = &inner;
            const std::vector<ScriptObject*> found = FindUnneeded(machine, p.state);
            const auto unneeded = [&](ScriptObject& o) { return std::find(found.begin(), found.end(), &o) != found.end(); };
            Expect(!unneeded(post) && !unneeded(owner) && !unneeded(under) && !unneeded(heard), "what is in a level, and what that knows, also in lists");
            Expect(unneeded(one) && unneeded(other), "two that only know each other");
            Expect(!unneeded(stays) && !unneeded(inner), "one that is to stay, and what it knows");
            Expect(unneeded(leaves) && !in(post, u"Base") && !actors[2] && list(post, u"Attached").count == 2 && !slot_of(post, u"Attached", 0) && slot_of(post, u"Attached", 1) == &under, "one that has gone is forgotten");
        }

        void Goes()
        {
            Person& p = room();
            ScriptObject &post = make(u"Engine.Actor"), &lost = make(u"Engine.Actor");
            p.state.levels[0].actors = { p.info, &post };
            p.state.counted[&lost], p.state.counted[&post], p.state.marks_on[&post] = { &lost }, p.state.streaming_areas = { &lost }, p.state.thoughts = &lost;
            const std::u16string path = lost.path;
            const size_t made = machine.World().Made().size();
            Clear(machine, p.state);
            Expect(lives(post) && lives(*p.info) && !lives(lost) && !lost.type && lost.path.empty(), "nothing is left of what nobody needs");
            Expect(p.state.counted.size() == 1 && p.state.marks_on[&post].empty() && p.state.streaming_areas.empty() && !p.state.thoughts, "nor in the lists of the engine");
            Expect(!machine.World().Find(path), "nobody finds it by its name");
            std::set<const ScriptObject*> places;
            in(post, u"Owner") = &make(u"Engine.Actor");
            Expect(machine.World().Made().size() == made && lives(*in(post, u"Owner")), "a new thing gets its place");
            Clear(machine, p.state);
            Expect(lives(*in(post, u"Owner")), "and stays when it is needed");
        }

        void ComesBack()
        {
            Person& p = room();
            ScriptObject &post = make(u"Engine.Actor"), &vase = *machine.World().Load(u"Shelf.Vase");
            p.state.levels[0].actors = { p.info, &post }, in(post, u"Owner") = &vase;
            Expect(real(vase, u"DrawScale") == 3.0f, "a thing from a package");
            real(vase, u"DrawScale") = 7.0f, Clear(machine, p.state);
            Expect(lives(vase) && real(vase, u"DrawScale") == 7.0f, "is as it is while somebody has it");
            in(post, u"Owner") = nullptr, yes(vase, u"bDeleteMe") = true, vase.pending_kill = true, Clear(machine, p.state);
            Expect(!lives(vase) && !vase.loaded && !vase.pending_kill, "and is given up afterwards");
            Expect(machine.World().Load(u"Shelf.Vase") == &vase && real(vase, u"DrawScale") == 3.0f && !yes(vase, u"bDeleteMe"), "when it is read again it is as in the package");
        }

        // A step that something still knows keeps the graph around it, after the level of both has gone
        void LeftOvers()
        {
            Person& p = room();
            ScriptObject &graph = *machine.World().Load(u"Shelf.Vase"), &part = make(u"Engine.Actor"), &other = make(u"Engine.Actor");
            real(graph, u"DrawScale") = 7.0f, in(part, u"Outer") = &graph, graph.pending_kill = true;
            TakeLeftOvers(machine, p.state, { &graph, &part, &other });
            Expect(!lives(graph) && !graph.pending_kill && !lives(part) && lives(other), "what was left of a level goes");
            Expect(machine.World().Load(u"Shelf.Vase") == &graph && real(graph, u"DrawScale") == 3.0f, "and is read again");
        }

        void SaysGoodbye()
        {
            Person& p = room();
            const Around_ all = surroundings(p);
            ScriptObject &area = make(u"SHGame.SHTriggerVolume"), &closed = make(u"SHGame.SHTriggerVolume"), &post = make(u"Engine.Actor");
            p.state.levels[0].actors = { p.info, &post };
            yes(area, u"m_OfferUse") = true;
            for (ScriptObject* const one : { &area, &closed, &post })
                put(*all.lists, u"m_Interactions", one);
            SayGoodbye(machine, p.state, { &closed });
            Expect(list(*all.lists, u"m_Interactions").count == 3 && real(*all.lists, u"m_TimeToUpdate") == 5, "an area that offered nothing");
            SayGoodbye(machine, p.state, { &area });
            Expect(list(*all.lists, u"m_Interactions").count == 2 && slot_of(*all.lists, u"m_Interactions", 0) == &post && real(*all.lists, u"m_TimeToUpdate") == 0, "one that did leaves the list, and the last takes its place");
            ScriptObject &place = make(u"SHGame.SHPickupFactory"), &lies = make(u"Engine.Actor");
            yes(place, u"m_Valid") = true, byte(place, u"m_SpawnType") = 1, in(place, u"m_Pickup") = &lies, p.state.levels[0].actors.push_back(&lies);
            SayGoodbye(machine, p.state, { &place });
            Expect(!in(place, u"m_Pickup") && yes(lies, u"bDeleteMe"), "what lay in a place goes with it");
            ScriptObject &late = make(u"SHGame.SHPickupFactory"), &last = make(u"Engine.Actor");
            yes(late, u"m_Valid") = true, byte(late, u"m_SpawnType") = 1, in(late, u"m_Pickup") = &last;
            p.state.levels.clear(), SayGoodbye(machine, p.state, { &late });
            Expect(!in(late, u"m_Pickup") && !yes(last, u"bDeleteMe"), "but not when the whole world has ended");
        }

        // One of each kind that does something before it goes
        void EachGoes()
        {
            Person& p = room();
            EngineState& s = p.state;
            const Around_ all = surroundings(p);
            auto& actors = s.levels[0].actors;
            const auto goes = [&](ScriptObject& one) { SayGoodbye(machine, s, { &one }); };
            const auto holds = [&](ScriptObject& o, const char16_t* what, const ScriptObject& one) {
                const ScriptArray& them = list(o, what);
                return std::count(reinterpret_cast<ScriptObject**>(them.data), reinterpret_cast<ScriptObject**>(them.data) + them.count, &one) > 0;
            };
            const auto in_saves = [&](ScriptObject& one) {
                for (int32_t i = 0; i < list(*all.saves, u"RegistredEntries").count; i++)
                    if (at(*all.saves, u"RegistredEntries", i).Get<ScriptObject*>(u"Registrator") == &one)
                        return true;
                return false;
            };
            const auto saved = [&](ScriptObject& one, const char16_t* data) { RegisterInSaves(machine, *all.saves, &one, Native::Persons::ClassObject(machine, program.Find(data))); };

            // Those who are saved, and can be used
            for (const auto& [cls, data] : { std::pair{ u"SHGame.Door", u"SHGame.DoorSaveData" }, { u"SHGame.ActionPoint2", u"SHGame.ActionPoint2SaveData" }, { u"SHGame.SmashableActor", u"SHGame.SmashableActorSaveData" } })
            {
                ScriptObject& one = make(cls);
                put(*all.lists, u"m_Interactions", &one), saved(one, data), goes(one);
                Expect(!holds(*all.lists, u"m_Interactions", one) && !in_saves(one), "what can be used is no longer offered, and not saved");
            }
            for (const auto& [cls, data] : { std::pair{ u"SHGame.WalkieTalkieTarget", u"SHGame.EntityBaseSaveData" }, { u"SHGame.SHDamageVolume", u"SHGame.SHDamageVolumeSaveData" }, { u"SHGame.SeqAct_AIPawnFactory", u"SHGame.AIPawnFactorySaveData" } })
            {
                ScriptObject& one = make(cls);
                saved(one, data), goes(one);
                Expect(!in_saves(one), "nor is one that is only saved");
            }
            ScriptObject &trigger = make(u"SHGame.SHTrigger"), &pile = make(u"SHGame.SHPickupStack_Weapon"), &hidden = make(u"SHGame.HiddenSoundObject");
            for (ScriptObject* const one : { &trigger, &pile })
                put(*all.lists, u"m_Interactions", one), goes(*one);
            Expect(holds(*all.lists, u"m_Interactions", trigger) && holds(*all.lists, u"m_Interactions", pile), "who offers nothing was never there");
            more(*all.glows, u"m_Actors").Get<ScriptObject*>(u"m_Actor") = &pile;
            yes(trigger, u"m_OfferUse") = yes(pile, u"m_Valid") = true, goes(trigger), goes(pile);
            Expect(list(*all.lists, u"m_Interactions").count == 0 && list(*all.glows, u"m_Actors").count == 0, "who does leaves, and shines no more");
            put(*all.lists, u"m_HiddenSounds", &hidden), goes(hidden);
            Expect(holds(*all.lists, u"m_HiddenSounds", hidden), "a hidden sound that never began");
            yes(hidden, u"m_Valid") = true, goes(hidden);
            Expect(!holds(*all.lists, u"m_HiddenSounds", hidden), "and one that did");

            // Lamps, shelters and what changes materials
            ScriptObject &game = *(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo")), &effects = *(in(game, u"SHSpecialEffects") = &make(u"SHGame.SHSpecialEffectsManager")), &post = make(u"Engine.Actor");
            actors = { p.info, &post };
            for (const auto& [cls, their] : { std::pair{ u"SHGame.SHUVLightActor", u"UVLightActors" }, { u"SHGame.SHRainOcclusionActor", u"SHRainOcclusionActors" }, { u"SHGame.SHMaterialModifyingVolume", u"SHMaterialModifyingVolumes" } })
            {
                ScriptObject &one = make(cls), &stays = make(cls);
                for (ScriptObject* const it : { static_cast<ScriptObject*>(nullptr), &one, &stays })
                    put(effects, their, it);
                in(one, u"Outer") = nullptr, goes(one);
                Expect(holds(effects, their, one), "one that belongs to nothing says nothing");
                in(one, u"Outer") = &post;
                std::vector<Level> world;
                p.state.levels.swap(world), goes(one), p.state.levels.swap(world);
                Expect(holds(effects, their, one), "and once the world has ended there is nobody to tell");
                goes(one);
                Expect(list(effects, their).count == 1 && slot_of(effects, their, 0) == &stays, "the others stay");
            }

            // People, and those who throw pieces
            ScriptObject &person = make(u"SHGame.SHPawn"), &action = make(u"OurGameFramework.ActorAction"), &bat = make(u"Engine.Actor");
            actors.push_back(&bat), put(person, u"m_ActiveActions", &action), put(person, u"m_SpawnedBats", &bat), saved(person, u"SHGame.SHPawnSaveData"), goes(person);
            Expect(count(action, u"m_Status") == 4 && yes(bat, u"bDeleteMe") && !list(person, u"m_ActiveActions").count && !list(person, u"m_SpawnedBats").count && !in_saves(person), "with somebody go their actions and their bats");

            // What shines, once for the whole world
            ScriptObject& ticker = make(u"SHGame.SHPostAsyncTicker");
            yes(*all.glows, u"m_Initialized") = true, more(*all.glows, u"m_Actors"), Inside(machine, *all.glows, u"ObjectFlags").Get<uint32_t>(u"B") = 0x4001, goes(ticker);
            Expect(!s.touched && !yes(*all.glows, u"m_Initialized") && !list(*all.glows, u"m_Actors").count && Inside(machine, *all.glows, u"ObjectFlags").Get<uint32_t>(u"B") == 1, "nothing shines any more");
            goes(ticker);

            // Files with lines
            ScriptObject &reader = make(u"SHGame.LocalizationResourceReferencer"), &other = make(u"SHGame.LocalizationResourceReferencer"), &file = make(u"SHGame.FileWithLines"), &table = make(u"SHGame.LinesInGroups");
            const auto wants = [&](ScriptObject& who, const char16_t* what) {
                ScriptArray& names = list(who, u"mPackages");
                InsertInArray(ElementOf(machine, who, u"mPackages"), names, names.count, 1), reinterpret_cast<std::u16string*>(names.data)[names.count - 1] = what;
            };
            wants(reader, u"Nowhere"), wants(reader, u"PRISON"), wants(other, u"prison");
            s.texts.clear(), s.texts.emplace_back(u"Prison", &file), count(file, u"mRefCount") = 2, in(file, u"mLocalizationTable") = &table, yes(table, u"mGroupStringsInited") = true;
            put(file, u"mLoadedPackages", &post), Inside(machine, file, u"ObjectFlags").Get<uint32_t>(u"B") = 0x4000;
            goes(reader);
            Expect(s.texts.size() == 1 && in(file, u"mLocalizationTable") == &table, "lines stay while somebody needs them");
            goes(other);
            Expect(s.texts.empty() && !in(file, u"mLocalizationTable") && !yes(table, u"mGroupStringsInited") && !list(file, u"mLoadedPackages").count && !Inside(machine, file, u"ObjectFlags").Get<uint32_t>(u"B"), "and go with the last who did");
        }

        void Run() { Finds(), Goes(), ComesBack(), LeftOvers(), SaysGoodbye(), EachGoes(); }
    };
}

int main() { return RunTest<Clearings>(); }
