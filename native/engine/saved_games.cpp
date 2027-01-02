#include "saved_games.h"

#include "achievements.h"
#include "character_parts.h"
#include "level_steps.h"
#include "hands.h"
#include "map_marks.h"
#include "notices.h"
#include "player_turn.h"
#include "poses.h"
#include "reach.h"
#include "screen_pictures.h"
#include "pickups.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "thinking.h"
#include "text.h"
#include "weapon_animations.h"
#include "world_checks.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kNoLevel = u"SHSuper"; // the package that is always there

        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a saved game needs something that is not there"); }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }

        std::u16string NameText(ScriptMachine& m, ScriptName name) { return m.World().Names().Text(name); }

        // One more at the end of a list
        void AddText(const ObjectVariable& element, ScriptArray& list, const std::u16string& text)
        {
            ResizeArray(element, list, list.count + 1);
            reinterpret_cast<std::u16string*>(list.data)[list.count - 1] = text;
        }
        void AddText(ScriptMachine& m, ScriptObject& o, const char16_t* list, const std::u16string& text) { AddText(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), text); }
        void AddInt(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t value)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            ResizeArray(ElementOf(m, o, list), all, all.count + 1);
            reinterpret_cast<int32_t*>(all.data)[all.count - 1] = value;
        }
        void Clear(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }
        void CopyList(ScriptMachine& m, ScriptObject& from, const char16_t* list, ScriptObject& to, const char16_t* as)
        {
            CopyValue(VariableOf(m, *m.Use(&to)->type, as), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, to, as)), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, from, list)));
        }

        void AddPackage(std::vector<std::u16string>& all, const std::u16string& name)
        {
            if (std::ranges::none_of(all, [&](const std::u16string& one) { return CompareText(one, name) == 0; }))
                all.push_back(name);
        }

        // Function 292 of the registrator, 82C5E800: a thing has to do with another, in one of its lists
        void AddDependency(ScriptMachine& m, ScriptObject& saves, const char16_t* kAll, ScriptObject* thing, ScriptObject* on)
        {
            ScriptArray& all = Field<ScriptArray>(m, saves, kAll);
            int32_t i = 0;
            while (i < all.count && InList(m, saves, kAll, all, i).Get<ScriptObject*>(u"Obj") != thing)
                i++;
            if (i == all.count)
            {
                ResizeArray(ElementOf(m, saves, kAll), all, i + 1);
                InList(m, saves, kAll, all, i).Get<ScriptObject*>(u"Obj") = thing;
            }
            const Members entry = InList(m, saves, kAll, all, i);
            ScriptArray& others = entry.Get<ScriptArray>(u"Targets");
            for (int32_t k = 0; k < others.count; k++)
                if (At(others, k) == on)
                    return;
            ResizeArray(entry.ElementOf(u"Targets"), others, others.count + 1);
            reinterpret_cast<ScriptObject**>(others.data)[others.count - 1] = on;
        }
        // Function 308, 82C5EC08: a thing cannot be loaded without another
        void Depends(ScriptMachine& m, EngineState& state, ScriptObject& thing, ScriptObject* on)
        {
            AddDependency(m, Needed(state.saves), u"RegistredDependenciesData", &thing, on);
        }

        // Function 296, 82C5EA20: it no longer has. What has to do with nothing leaves the list, or rather, as in the original, whatever has
        // the same number in the one about the order.
        void RemoveDependency(ScriptMachine& m, ScriptObject& saves, const char16_t* list, ScriptObject* thing, ScriptObject* on)
        {
            const ScriptArray& all = Field<ScriptArray>(m, saves, list);
            int32_t i = 0;
            while (i < all.count && InList(m, saves, list, all, i).Get<ScriptObject*>(u"Obj") != thing)
                i++;
            if (i == all.count)
                return;
            const Members entry = InList(m, saves, list, all, i);
            ScriptArray& others = entry.Get<ScriptArray>(u"Targets");
            for (int32_t k = 0; k < others.count; k++)
                if (At(others, k) == on)
                {
                    RemoveFromArray(entry.ElementOf(u"Targets"), others, k, 1);
                    break;
                }
            if (others.count != 0)
                return;
            constexpr const char16_t* kOrder = u"RegistredDependencies";
            ScriptArray& order = Field<ScriptArray>(m, saves, kOrder);
            if (i >= order.count)
                throw ScriptError("what needs nothing any more is not in the list of the order");
            RemoveFromArray(ElementOf(m, saves, kOrder), order, i, 1);
        }

        ScriptObject* StateDataOf(ScriptMachine& m, ScriptObject& person, uint32_t which) // what belongs to a state that somebody is in
        {
            const ObjectVariable& data = VariableOf(m, *person.type, u"m_PawnStateData");
            return which < data.count ? reinterpret_cast<ScriptObject**>(person.data + data.offset)[which] : nullptr;
        }

        // ---- Things that people carry ----

        // What says more about a thing than its definition does; null for those that have nothing like that
        const char16_t* DetailOf(ScriptMachine& m, ScriptObject& item)
        {
            return Is(m, item, u"SHGame.SHInventory_Ammo") ? u"m_AmmoDef" : Is(m, item, u"SHGame.SHInventory_Medikit") ? u"m_MedikitDef" : Is(m, item, u"SHGame.SHInventory_Weapon") ? u"m_WeaponSpec" : nullptr;
        }
        const std::u16string& IdOfThing(ScriptMachine& m, ScriptObject& item) { return Inside(m, Part(m, item, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID"); }

        void NeedsItem(ScriptMachine& m, EngineState& state, ScriptObject& who, ScriptObject* item) // 82AFBA08
        {
            if (!GameOf(m, state))
                return; // the original remarks on it
            ScriptObject& thing = Needed(m.Use(item));
            Depends(m, state, who, Field<ScriptObject*>(m, thing, u"m_Definition"));
            if (const char16_t* const detail = DetailOf(m, thing))
                Depends(m, state, who, Field<ScriptObject*>(m, thing, detail));
        }

        // 82AFBB50, into an InventorySaveData. What a thing has nothing for stays as it was.
        void DescribeItem(ScriptMachine& m, const Members& to, ScriptObject* what)
        {
            ScriptObject& item = Needed(m.Use(what));
            ScriptObject* const common = Field<ScriptObject*>(m, item, u"m_Definition");
            to.Get<ScriptObject*>(u"m_Class") = Persons::ClassObject(m, item.type->id);
            to.Get<int32_t>(u"m_ItemData") = 0, to.Get<bool>(u"m_Enabled") = false;
            to.Get<int32_t>(u"m_Flags") = Field<int32_t>(m, item, u"m_Flags");
            const char16_t* const detail = DetailOf(m, item);
            if (Is(m, item, u"SHGame.SHInventory_Weapon"))
                to.Get<int32_t>(u"m_ItemData") = Field<int32_t>(m, item, u"m_Ammo");
            else if (Is(m, item, u"SHGame.SHInventory_Gadget"))
            {
                to.Get<bool>(u"m_Enabled") = Field<bool>(m, item, u"m_Enabled");
                if (Is(m, item, u"SHGame.SHInventory_GadgetFlashUV"))
                    to.Get<int32_t>(u"m_ItemData") = Field<uint8_t>(m, item, u"LightState"); // 82B026B0
            }
            if (common)
                to.Get<std::u16string>(u"m_ResCommon") = PathOf(m, common);
            if (ScriptObject* const own = detail ? Field<ScriptObject*>(m, item, detail) : nullptr)
                to.Get<std::u16string>(u"m_ResSpecific") = PathOf(m, own);
        }

        // 82BAF808: where something is that falls and rolls, by its first solid body
        std::optional<Matrix> PlaceByBody(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
        {
            constexpr uint8_t kRigidBody = 10;
            ScriptObject* const bodies = m.Use(Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"));
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, mesh, u"Owner"));
            if (!bodies || !owner || Field<uint8_t>(m, *owner, u"Physics") != kRigidBody)
                return std::nullopt;
            const ScriptArray &setups = Field<ScriptArray>(m, Part(m, mesh, u"PhysicsAsset"), u"BodySetup"), &all = Field<ScriptArray>(m, *bodies, u"Bodies");
            if (setups.count == 0 || all.count == 0)
                throw ScriptError("something solid without a body");
            const SolidWorld::Id id = BodyOf(m, state, m.Use(At(all, 0)));
            if (!id)
                throw NotWritten("the place of a solid body that is not there");
            const Skeleton& skeleton = SkeletonOf(state, Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
            const auto bone = std::ranges::find(skeleton.bones, Field<ScriptName>(m, Needed(m.Use(At(setups, 0))), u"BoneName"));
            if (bone == skeleton.bones.end())
                throw ScriptError("a solid body for a bone that is not there");
            const auto of = [&](size_t i) { return ToMatrix(skeleton.rest[i].turn, skeleton.rest[i].place, skeleton.rest[i].scale); };
            size_t i = size_t(bone - skeleton.bones.begin());
            Matrix rest = of(i);
            for (; i != 0; rest = rest * of(i))
                i = size_t(skeleton.parents[i]);
            return rest.Inverse() * state.solid->world.PlaceOf(id);
        }

        // ---- What each kind of thing says about itself. The original writes a line to its log if the data are of another kind. ----

        void SaveEntity(ScriptMachine& m, ScriptObject& thing, ScriptObject& data) // 82B2BFD8
        {
            Field<bool>(m, data, u"m_IsEnabled") = Field<bool>(m, thing, u"m_IsEnabled");
            ScriptObject* const mark = m.Use(Field<ScriptObject*>(m, thing, u"m_MapComponent"));
            Field<bool>(m, data, u"m_IsVisibleOnMap") = mark && Field<uint8_t>(m, *mark, u"Visibility") && Field<bool>(m, *mark, u"bIsExplored"); // 82ACABE0
        }

        void SavePerson(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& data) // 82C13B80
        {
            Field<int32_t>(m, data, u"Version") = 4;
            Field<Vector>(m, data, u"Location") = Field<Vector>(m, person, u"Location"), Field<Rotator>(m, data, u"Rotation") = Field<Rotator>(m, person, u"Rotation");
            Field<float>(m, data, u"Health") = float(Field<int32_t>(m, person, u"Health"));
            const std::u16string& needs = Field<std::u16string>(m, person, u"m_PrerequisityForLoad");
            const ScriptArray& packages = Field<ScriptArray>(m, data, u"RequiredPackages"); // 82C66568
            const auto* const first = reinterpret_cast<const std::u16string*>(packages.data);
            if (std::none_of(first, first + packages.count, [&](const std::u16string& one) { return CompareText(one, needs) == 0; }))
                AddText(m, data, u"RequiredPackages", needs);
            Field<std::u16string>(m, data, u"PawnClassName") = PathOf(m, Persons::ClassObject(m, person.type->id));
            Field<std::u16string>(m, data, u"ModelName") = PathOf(m, Field<ScriptObject*>(m, Part(m, person, u"Mesh"), u"SkeletalMesh"));
            Field<std::u16string>(m, data, u"PawnArchetype") = needs;
            ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, person, u"Controller"));
            const bool plays = controller && Is(m, *controller, u"Engine.PlayerController"); // function 364, 8267D490
            Field<bool>(m, data, u"PlayerPawn") = plays;
            if (!plays)
            {
                constexpr uint32_t kDies = 11, kIsDead = 12;
                if (HasPawnState(m, person, kDies) || HasPawnState(m, person, kIsDead))
                    Field<uint8_t>(m, data, u"InitialState") = 2;
                uint8_t& mood = Field<uint8_t>(m, data, u"EnemySetting");
                mood = 0;
                ScriptObject* const mind = controller && Is(m, *controller, u"SHGame.SHAIController") ? m.Use(Field<ScriptObject*>(m, *controller, u"m_BrainWrapper")) : nullptr; // 82C1F4A8
                if (mind)
                {
                    ScriptObject& memory = Needed(As(m, ServiceOf(m, Part(m, *mind, u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemory")); // 82C03C70
                    if (Field<ScriptArray>(m, memory, u"m_Enemies").count > 0)
                        mood = 2;
                    if (Field<ScriptArray>(m, memory, u"m_MyEnemies").count > 0)
                        mood = 1;
                }
            }
            CopyList(m, person, u"m_MyNamedVariables", data, u"m_MyNamedVariables");
            if (!state.saving)
                Field<bool>(m, person, u"m_ReadyToDestroy") = true;
            Field<bool>(m, data, u"CountIntoStatistics") = Field<bool>(m, person, u"m_CountIntoStatistics");
        }

        void SavePickup(ScriptMachine& m, EngineState& state, ScriptObject& pickup, ScriptObject& data) // 82C34778
        {
            ScriptObject &item = Part(m, pickup, u"m_Item"), &mesh = Part(m, item, u"m_Mesh");
            const Matrix at = PlaceByBody(m, state, mesh).value_or(Matrix::FromRotationAndOrigin(Field<Rotator>(m, pickup, u"Rotation"), Field<Vector>(m, pickup, u"Location")));
            Field<Vector>(m, data, u"m_Location") = { at.m[3][0], at.m[3][1], at.m[3][2] };
            Field<Rotator>(m, data, u"m_Rotation") = at.ToRotator();
            Field<float>(m, data, u"m_MaxDrawDist") = Field<float>(m, mesh, u"CachedMaxDrawDistance");
            Field<bool>(m, data, u"m_PhysActive") = IsAwake(m, state, mesh);
            DescribeItem(m, Inside(m, data, u"m_ItemData"), &item);
            Field<bool>(m, pickup, u"m_LevelRemoved") = !state.saving;
        }

        void SavePlace(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject& data) // 82C36740
        {
            constexpr uint8_t kLies = 3, kGone = 5;
            uint8_t& now = Field<uint8_t>(m, place, u"m_State");
            ScriptObject*& pickup = Field<ScriptObject*>(m, place, u"m_Pickup");
            if (Field<uint8_t>(m, place, u"m_SpawnType") != 0 && now == kLies && (!pickup || IsLeaving(m, *m.Use(pickup)))) // 82C36058
                pickup = nullptr, now = kGone;
            Field<int32_t>(m, data, u"m_State") = now;
            Field<bool>(m, data, u"m_Enabled") = Field<bool>(m, place, u"m_Enabled");
            if (!pickup)
                return;
            ScriptObject& lies = *m.Use(pickup);
            const auto body = PlaceByBody(m, state, Part(m, Part(m, lies, u"m_Item"), u"m_Mesh"));
            Field<Vector>(m, data, u"m_PickupLoc") = body ? Vector{ body->m[3][0], body->m[3][1], body->m[3][2] } : Field<Vector>(m, lies, u"Location");
            Field<Rotator>(m, data, u"m_PickupRot") = body ? body->ToRotator() : Field<Rotator>(m, lies, u"Rotation");
            if (!state.saving && !IsLeaving(m, lies))
                RemoveActor(m, state, lies), Field<ScriptObject*>(m, place, u"m_Pickup") = nullptr;
        }

    }

    void SaveBag(ScriptMachine& m, ScriptObject& bag, ScriptObject& data)
    {
        constexpr const char16_t* kSlots = u"m_Slots";
        const ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
        ScriptArray& to = Field<ScriptArray>(m, data, kSlots);
        for (int32_t i = 0; i < slots.count; i++)
        {
            const Members slot = InList(m, bag, kSlots, slots, i);
            ResizeArray(ElementOf(m, data, kSlots), to, to.count + 1);
            const Members one = InList(m, data, kSlots, to, to.count - 1);
            if (i > 0) // the original describes all with the same record, in which the paths of the one before stay
                for (const char16_t* name : { u"m_ResCommon", u"m_ResSpecific" })
                    one.Get<std::u16string>(name) = InList(m, data, kSlots, to, to.count - 2).Get<std::u16string>(name);
            DescribeItem(m, one, slot.Get<ScriptObject*>(u"m_Item"));
            one.Get<int32_t>(u"m_Amount") = slot.Get<int32_t>(u"m_Amount");
        }
        ScriptObject* const hidden = m.Use(Field<ScriptObject*>(m, bag, u"m_Hidden"));
        Field<int32_t>(m, data, u"m_Hidden") = hidden ? PlaceInBag(m, bag, *hidden) : -1;
    }

    namespace
    {
        void PrepareBag(ScriptMachine& m, EngineState& state, ScriptObject& bag) // 82AF6168
        {
            ScriptObject& person = Part(m, Part(m, bag, u"m_Controller"), u"m_Pawn");
            ScriptObject* const cache = As(m, Field<ScriptObject*>(m, person, u"Controller"), u"Engine.PlayerController") ? state.animations : nullptr;
            const ScriptArray& slots = Field<ScriptArray>(m, bag, u"m_Slots");
            std::vector<ScriptObject*> sets;
            for (int32_t i = 0; i < slots.count; i++)
            {
                ScriptObject* const item = InList(m, bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item");
                NeedsItem(m, state, bag, item);
                if (cache) // 82BF5DA8
                    for (ScriptObject* const set : SetsForItem(m, *cache, IdOfThing(m, *m.Use(item))))
                        if (std::ranges::find(sets, set) == sets.end())
                            sets.push_back(set);
            }
            for (size_t i = sets.size(); i-- > 0;)
                if (state.saves)
                    Depends(m, state, bag, sets[i]);
        }

    }

    void SaveHands(ScriptMachine& m, ScriptObject& hands, ScriptObject& data)
    {
        Clear(m, data, u"m_ItemID");
        const ScriptArray& all = Field<ScriptArray>(m, hands, u"m_AttachPoints");
        for (int32_t i = 0; i < all.count; i++)
        {
            ScriptObject* const item = m.Use(InList(m, hands, u"m_AttachPoints", all, i).Get<ScriptObject*>(u"m_Item"));
            AddText(m, data, u"m_ItemID", item ? IdOfThing(m, *item) : std::u16string());
        }
    }

    namespace
    {
        // ---- The diary ----

        const ScriptArray& Records(ScriptMachine& m, ScriptObject& part) { return Field<ScriptArray>(m, part, u"Records"); }
        void SavePage(ScriptMachine& m, ScriptObject& part, ScriptObject& data) { Field<int32_t>(m, data, u"FirstPage") = Inside(m, part, u"VisiblePages").Get<int32_t>(u"PageIdx"); }

        void SaveMysteries(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82AD3EC0
        {
            SavePage(m, part, data);
            Clear(m, data, u"Records"), Clear(m, data, u"Tags");
            for (int32_t i = 0; i < Records(m, part).count; i++)
            {
                const Members one = InList(m, part, u"Records", Records(m, part), i);
                const ScriptArray& tags = one.Get<ScriptArray>(u"Tags");
                std::u16string text;
                for (int32_t k = 0; k < tags.count; k++)
                    text += NameText(m, reinterpret_cast<const ScriptName*>(tags.data)[k]) + u",";
                AddText(m, data, u"Records", NameText(m, one.Get<ScriptName>(u"Identifier"))), AddText(m, data, u"Tags", text.empty() ? u"," : text);
            }
        }
        void SaveNotes(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82AC84E8
        {
            SavePage(m, part, data);
            for (int32_t i = 0; i < Records(m, part).count; i++)
                AddText(m, data, u"Records", NameText(m, reinterpret_cast<const ScriptName*>(Records(m, part).data)[i]));
        }
        void SaveTips(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82AD2780
        {
            SavePage(m, part, data);
            for (int32_t i = 0; i < Records(m, part).count; i++)
            {
                const Members one = InList(m, part, u"Records", Records(m, part), i);
                AddText(m, data, u"BriefTexts", NameText(m, one.Get<ScriptName>(u"BriefTextID"))), AddText(m, data, u"FullTexts", NameText(m, one.Get<ScriptName>(u"FullTextID")));
            }
        }
        void SaveObjectives(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82ACA750
        {
            SavePage(m, part, data);
            for (int32_t i = 0; i < Records(m, part).count; i++)
            {
                const Members one = InList(m, part, u"Records", Records(m, part), i);
                AddText(m, data, u"Titles", NameText(m, one.Get<ScriptName>(u"TitleId"))), AddText(m, data, u"Texts", NameText(m, one.Get<ScriptName>(u"TextID")));
                AddInt(m, data, u"LifeSpans", one.Get<uint8_t>(u"LifeSpan")), AddInt(m, data, u"Count", one.Get<int32_t>(u"Count")), AddInt(m, data, u"MaxCount", one.Get<int32_t>(u"MaxCount"));
                AddInt(m, data, u"Easy", one.Get<bool>(u"bEasy")), AddInt(m, data, u"Normal", one.Get<bool>(u"bNormal")), AddInt(m, data, u"Hard", one.Get<bool>(u"bHard"));
                AddInt(m, data, u"States", one.Get<uint8_t>(u"State"));
            }
        }

        void SavePuzzles(ScriptMachine& m, ScriptObject& puzzles, ScriptObject& data) // 82AD5E48
        {
            Clear(m, data, u"Identifiers"), Clear(m, data, u"Data");
            const ScriptArray& all = Field<ScriptArray>(m, puzzles, u"Store");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, puzzles, u"Store", all, i); !one.Get<std::u16string>(u"Data").empty())
                    AddText(m, data, u"Identifiers", one.Get<std::u16string>(u"Identifier")), AddText(m, data, u"Data", one.Get<std::u16string>(u"Data"));
        }

        // ---- The game ----

        // 82A111E8: the chains of picture effects that are to last, and the one of the level's event graphs
        void SavePictures(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject& data)
        {
            const ScriptArray& all = Field<ScriptArray>(m, pictures, u"DesiredState");
            if (all.count == 0)
                return;
            const std::u16string passing = PackageOf(m, state.transient);
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, pictures, u"DesiredState", all, i);
                ScriptObject* const chain = one.Get<ScriptObject*>(u"ProcessChain");
                if (one.Get<bool>(u"Persistent") && !(chain && state.transient && PackageOf(m, chain) == passing))
                    AddText(m, data, u"PostprocessReferences", PathOf(m, chain));
            }
            AddText(m, data, u"PostprocessReferences", PathOf(m, Field<ScriptObject*>(m, pictures, u"KismetPostProcessChain")));
        }

        void SaveGame(ScriptMachine& m, EngineState& state, ScriptObject& game, ScriptObject* to) // 82B66F00
        {
            ScriptObject& data = Needed(As(m, to, u"SHGame.SHGameInfoSaveData"));
            Field<int32_t>(m, data, u"TownTravel") = Field<int32_t>(m, game, u"TownTravel");
            if (ScriptObject* const service = Achievements(m, state)) // those that the player has earned meanwhile
                GiveEarned(m, state, *service, true);
            Part(m, game, u"SHSpecialEffects");
            ScriptObject* const pictures = m.Use(PicturesOnScreen(m, state)); // 82C4B528
            if (!pictures)
                return; // nor does the original save anything else then
            SavePictures(m, state, *pictures, data);
            const Members music = Inside(m, data, u"MusicTrackInfo"), now = Inside(m, *WorldInfo(state), u"CurrentMusicTrack");
            ScriptObject* const cue = m.Use(now.Get<ScriptObject*>(u"TheSoundCue"));
            const bool plays = cue && Field<ScriptName>(m, *cue, u"SoundClass") != m.NameFrom(u"CombatMusic");
            music.Get<bool>(u"bMusicActive") = plays;
            if (plays)
            {
                music.Get<std::u16string>(u"TheSoundCue") = PathOf(m, cue);
                for (const char16_t* name : { u"bAutoPlay", u"bPersistentAcrossLevels" })
                    music.Get<bool>(name) = now.Get<bool>(name);
                for (const char16_t* name : { u"FadeInTime", u"FadeInVolumeLevel", u"FadeOutTime", u"FadeOutVolumeLevel" })
                    music.Get<float>(name) = now.Get<float>(name);
            }
            CopyList(m, game, u"AmbientSoundInfo", data, u"AmbientSoundInfo"), CopyList(m, game, u"CurrentPawnClasses", data, u"CurrentPawnClasses");
            ScriptObject* const world = m.Use(Field<ScriptObject*>(m, game, u"WorldState"));
            Field<uint8_t>(m, data, u"WorldType") = world ? Inside(m, *world, u"WorldType").Get<uint8_t>(u"Current") : uint8_t(0);
        }

        // ---- The files ----


        Members Entry(ScriptMachine& m, ScriptObject& saves, int32_t i) { return InList(m, saves, u"RegistredEntries", Field<ScriptArray>(m, saves, u"RegistredEntries"), i); }
        int32_t Entries(ScriptMachine& m, ScriptObject& saves) { return Field<ScriptArray>(m, saves, u"RegistredEntries").count; }

        bool Belongs(ScriptMachine& m, EngineState& state, const Members& entry, const std::u16string& package)
        {
            ScriptObject* const thing = m.Use(entry.Get<ScriptObject*>(u"Registrator"));
            return thing && (package.empty() || CompareText(PackageOfThing(m, state, *thing, Needed(entry.Get<ScriptObject*>(u"Container"))), package) == 0);
        }

        // Tells the things of a package that they are saved now, or were
        void TellAll(ScriptMachine& m, EngineState& state, ScriptObject& saves, const std::u16string& package, const char16_t* event)
        {
            for (int32_t i = 0; i < Entries(m, saves); i++)
            {
                const Members entry = Entry(m, saves, i);
                if (!Belongs(m, state, entry, package))
                    continue;
                ScriptObject& thing = *entry.Get<ScriptObject*>(u"Registrator");
                if (const ScriptFunction* const f = m.FindFunction(thing, m.NameFrom(event)))
                    m.Event(thing, *f);
            }
        }

        // The first of the levels that come and go with a name
        ScriptObject* StreamedLevel(ScriptMachine& m, EngineState& state, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = m.Use(At(all, i)); Field<ScriptName>(m, Needed(one), u"PackageName") == name)
                    return one;
            return nullptr;
        }

        // Where the player is, in front of the two files that belong to no level
        bool WritePlayer(ScriptMachine& m, EngineState& state, SaveWriter& out)
        {
            ScriptObject* const player = m.Use(FirstPlayer(m, state)); // 82A12CF0
            ScriptObject* const person = player ? m.Use(Field<ScriptObject*>(m, *player, u"Pawn")) : nullptr;
            if (!person)
                return false;
            const Vector& at = Field<Vector>(m, *person, u"Location");
            const Rotator& turn = Field<Rotator>(m, *person, u"Rotation");
            out.Float(at.x), out.Float(at.y), out.Float(at.z);
            out.Int(turn.pitch), out.Int(turn.yaw), out.Int(turn.roll);
            return true;
        }
    }

    ScriptObject* LoadingService(ScriptMachine& m, EngineState& state)
    {
        for (ScriptObject* const one : state.subsystems)
            if (As(m, one, u"SHGame.LoadingSubsystem"))
                return one;
        return nullptr;
    }

    void ForgetGone(ScriptMachine& m, ScriptObject& saves)
    {
        for (int32_t i = Entries(m, saves); i-- > 0;)
            if (!Entry(m, saves, i).Get<ScriptObject*>(u"Registrator"))
                RemoveFromArray(ElementOf(m, saves, u"RegistredEntries"), Field<ScriptArray>(m, saves, u"RegistredEntries"), i, 1);
    }

    void ForgetThingsOf(ScriptMachine& m, EngineState& state, const std::u16string& package)
    {
        ScriptObject& saves = Needed(m.Use(state.saves));
        for (int32_t i = Entries(m, saves); i-- > 0;)
            if (Belongs(m, state, Entry(m, saves, i), package))
                RemoveFromArray(ElementOf(m, saves, u"RegistredEntries"), Field<ScriptArray>(m, saves, u"RegistredEntries"), i, 1);
    }

    std::u16string PackageOf(ScriptMachine& m, const ScriptObject* o)
    {
        if (!o)
            return {};
        NameTable& names = m.World().Names();
        return names.Text({ names.Index(o->path.substr(0, o->path.find_first_of(u".:"))), 0 }); // as it was first written
    }

    // 82A03838: the variables of an object, its own first, then its parents', as text. Those with objects are left out, and texts and
    // structures that are as in the class.
    void WriteVariables(ScriptMachine& m, ScriptObject& object, SaveWriter& out)
    {
        // What is usual itself has nothing to be compared with
        const std::byte* const usual = m.World().IsClassDefault(object) ? nullptr : Needed(m.DefaultObject(Persons::ClassObject(m, m.Use(&object)->type->id))).data;
        const size_t start = out.Place();
        int32_t count = 0;
        out.Int(0);
        for (const ObjectType* type = object.type; type && m.Program().Path(type->id) != u"Core.Object"; type = type->parent)
            for (const ObjectVariable& v : type->variables)
            {
                const std::byte *value = object.data + v.offset, *other = usual ? usual + v.offset : nullptr;
                if (v.type == VariableType::Object || v.type == VariableType::Class || v.type == VariableType::Component)
                    continue;
                if ((v.type == VariableType::String || v.type == VariableType::Structure) && other && EqualValues(v, value, other))
                    continue;
                out.Text(NameText(m, v.name)), out.Byte(0);
                out.Text(v.type == VariableType::Bool ? *reinterpret_cast<const bool*>(value) ? u"1" : u"0" : ValueText(m, v, value, false, other));
                count++;
            }
        out.Change(start, count);
    }

    void SaveWriter::Int(int32_t value)
    {
        for (int shift = 24; shift >= 0; shift -= 8)
            Byte(uint8_t(uint32_t(value) >> shift));
    }
    void SaveWriter::Float(float value) { Int(std::bit_cast<int32_t>(value)); }

    void SaveWriter::Text(const std::u16string& text)
    {
        if (text.empty())
            return Int(0);
        const bool wide = std::ranges::any_of(text, [](char16_t c) { return c > 255; });
        const int32_t length = int32_t(text.size()) + 1;
        Int(wide ? -length : length);
        for (int32_t i = 0; i < length; i++)
        {
            const char16_t c = i + 1 < length ? text[size_t(i)] : u'\0';
            Byte(uint8_t(c));
            if (wide) // the lower one first: 823580F8
                Byte(uint8_t(c >> 8));
        }
    }

    void SaveWriter::Change(size_t at, int32_t value)
    {
        for (size_t i = 0; i < 4; i++)
            m_bytes.at(at + i) = std::byte(uint8_t(uint32_t(value) >> (24 - 8 * i)));
    }

    std::u16string PackageUnder(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        for (const char16_t* const anywhere : { u"SHGame.SHPawnBoss_WheelmanBigBase", u"SHGame.SHPawnShadeMassBase" }) // 82C287F0
            if (Is(m, person, anywhere))
                return PackageOf(m, &person);
        if (As(m, Field<ScriptObject*>(m, person, u"Controller"), u"Engine.PlayerController"))
            return PackageOf(m, &person);
        // 82C1C100: what holds them, or the level that they stand on
        constexpr uint32_t kHeld = 14;
        if (HasPawnState(m, person, kHeld))
            if (ScriptObject* const holder = As(m, StateDataOf(m, person, kHeld), u"Engine.Actor"))
                return PackageOf(m, holder);
        float down = -500.0f;
        if (Is(m, person, u"SHGame.SHPawnMinerBase")) // 82C27820: one who comes down from the ceiling, or goes up to it, is asked for what is above
        {
            constexpr uint32_t kStorms = 22;
            const auto does = [&](const char16_t* what) {
                constexpr int32_t kBusy = 2;
                const ScriptArray& actions = Field<ScriptArray>(m, person, u"m_ActiveActions");
                for (int32_t i = 0; i < actions.count; i++)
                    if (ScriptObject* const one = As(m, m.Use(At(actions, i)), what); one && Field<int32_t>(m, *one, u"m_Status") == kBusy)
                        return true;
                return false;
            };
            down = (HasPawnState(m, person, kStorms) && !does(u"SHGame.MinerActionJumpDown")) || does(u"SHGame.MinerActionJumpUp") ? 3000.0f : -3000.0f;
        }
        const Vector& at = Field<Vector>(m, person, u"Location");
        Vector extent;
        BoundingCylinder(m, person, extent.x, extent.z);
        extent.y = extent.x, extent.z = 1.0f;
        for (const LineHit& hit : WorldHits(m, state, nullptr, at, { at.x, at.y, at.z + down }, extent, 0x209E))
            if (!hit.actor || (Field<bool>(m, *m.Use(hit.actor), u"bBlockActors") && !Is(m, *hit.actor, u"SHGame.SHPickup"))) // 82A02428
                return hit.actor ? PackageOf(m, hit.actor) : PackageOf(m, hit.level >= 0 ? state.levels.at(size_t(hit.level)).object : hit.actor);
        return {};
    }

    std::u16string PackageOfThing(ScriptMachine& m, EngineState& state, ScriptObject& thing, ScriptObject& container)
    {
        const auto kind = [&](const char16_t* cls) { return m.Program().IsA(container.stored, m.Program().Find(cls)); };
        const auto around = [&](const LineHit& hit) { return PackageOf(m, hit.level >= 0 ? state.levels.at(size_t(hit.level)).object : hit.actor); };
        const auto place = [&]() -> const Vector& { return Field<Vector>(m, thing, u"Location"); };
        if (kind(u"SHGame.PuzzleSaveData") || kind(u"SHGame.RichPresenceManagerSaveData"))
            return kNoLevel;
        if (kind(u"SHGame.SHPawnSaveData")) // 82C24038, 82C1C2A0
        {
            if (!Is(m, thing, u"SHGame.SHPawn"))
                return {};
            return PackageUnder(m, state, thing);
        }
        if (kind(u"SHGame.SHPickupSaveData")) // 82C34A78
        {
            if (!Is(m, thing, u"SHGame.SHPickup"))
                return {};
            const Vector& at = place();
            for (const LineHit& hit : WorldHits(m, state, nullptr, { at.x, at.y, at.z + 5.0f }, { at.x, at.y, at.z - 2000.0f }, { 10.0f, 10.0f, 10.0f }, 0x209F))
                if (!hit.actor || Field<bool>(m, *m.Use(hit.actor), u"bBlockActors"))
                    return around(hit);
            return {};
        }
        return PackageOf(m, &thing); // 82ADD418
    }

    bool HasThings(ScriptMachine& m, EngineState& state, const std::u16string& package)
    {
        ScriptObject& saves = Needed(state.saves);
        const int32_t count = Entries(m, saves);
        if (package.empty() && count > 0)
            return true;
        for (int32_t i = 0; i < count; i++)
            if (Belongs(m, state, Entry(m, saves, i), package))
                return true;
        return false;
    }

    void WriteThings(ScriptMachine& m, EngineState& state, const std::u16string& package, SaveWriter& out)
    {
        ScriptObject& saves = Needed(m.Use(state.saves));
        TellAll(m, state, saves, package, u"BeforeSave");
        ForgetGone(m, saves);
        // Then the original means to put those first that others need (82C5ED70). It asks for the thing itself where it should ask for what the
        // thing needs, so that all stay where they are.

        std::vector<std::u16string> packages;
        const ScriptArray& needs = Field<ScriptArray>(m, saves, u"RegistredDependenciesData");
        for (int32_t i = 0; i < needs.count; i++)
        {
            const ScriptArray& others = InList(m, saves, u"RegistredDependenciesData", needs, i).Get<ScriptArray>(u"Targets");
            for (int32_t k = 0; k < others.count; k++)
                AddPackage(packages, PackageOf(m, At(others, k)));
        }

        const size_t start = out.Place();
        int32_t count = 0;
        out.Int(0), out.Int(0);
        if (ScriptObject* const loading = LoadingService(m, state)) // 82B9F5C8: people who were to appear from an older saved game, and have not yet
        {
            constexpr const char16_t* kWaiting = u"m_SaveDataForLoad";
            ScriptArray& all = Field<ScriptArray>(m, *loading, kWaiting);
            std::vector<ScriptObject*> found;
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, *loading, kWaiting, all, i); CompareText(one.Get<std::u16string>(u"m_Level"), package.empty() ? u"None" : package) == 0)
                {
                    found.push_back(one.Get<ScriptObject*>(u"m_Save"));
                    if (!state.saving)
                        RemoveFromArray(ElementOf(m, *loading, kWaiting), all, i--, 1);
                }
            for (ScriptObject* const one : found)
            {
                ScriptObject& data = Needed(m.Use(one));
                out.Text(m.Program().Name(data.type->id) + u" " + PathOf(m, one)), out.Text({});
                WriteVariables(m, data, out);
                count++;
            }
        }

        for (int32_t i = 0; i < Entries(m, saves); i++)
        {
            const Members entry = Entry(m, saves, i);
            if (!Belongs(m, state, entry, package))
                continue;
            ScriptObject &thing = *entry.Get<ScriptObject*>(u"Registrator"), *const cls = entry.Get<ScriptObject*>(u"Container");
            const ScriptFunction* const save = IsLeaving(m, thing) || !cls ? nullptr : m.FindFunction(thing, m.NameFrom(u"Save"));
            if (!save)
                continue;
            ScriptObject& data = Needed(m.MakeObject(cls->stored, &saves, {}, nullptr));
            m.Event(thing, *save, [&](std::byte* block) {
                if (!save->parameters.empty())
                    *reinterpret_cast<ScriptObject**>(block + save->parameters[0]->offset) = &data;
            });
            const bool person = Is(m, data, u"SHGame.SHPawnSaveData");
            if (person && Field<uint8_t>(m, data, u"InitialState") == 2) // function 312, 82C3A410
                continue;
            out.Text(u"Class " + PathOf(m, cls)), out.Text(PathOf(m, &thing));
            WriteVariables(m, data, out);
            if (!person || Field<bool>(m, data, u"PlayerPawn")) // function 308, 82C3A400
            {
                const ScriptArray& own = Field<ScriptArray>(m, data, u"RequiredPackages");
                for (int32_t k = 0; k < own.count; k++)
                    AddPackage(packages, reinterpret_cast<const std::u16string*>(own.data)[k]);
            }
            count++;
        }
        out.Change(start, count), out.Change(start + 4, int32_t(out.Place()));
        out.Int(int32_t(packages.size()));
        for (const std::u16string& one : packages)
            out.Text(one);
        TellAll(m, state, saves, package, u"AfterSave");
        ResizeArray(ElementOf(m, saves, u"RegistredDependenciesData"), Field<ScriptArray>(m, saves, u"RegistredDependenciesData"), 0);
    }

    void WriteValues(ScriptMachine& m, const std::vector<ScriptObject*>& events, SaveWriter& out)
    {
        const size_t start = out.Place();
        int32_t count = 0;
        out.Int(0);
        for (ScriptObject* const event : events)
        {
            const ScriptArray& links = Links(m, *event, u"VariableLinks");
            if (links.count <= 0)
                continue;
            const int32_t most = Field<int32_t>(m, *event, u"MaxTriggerCount");
            if (most > 1 && Field<int32_t>(m, *event, u"TriggerCount") < most)
                FireIf(m, *event, 0); // it may happen again
            const ScriptArray& variables = InList(m, *event, u"VariableLinks", links, 0).Get<ScriptArray>(u"LinkedVariables");
            for (int32_t i = 0; i < variables.count; i++)
            {
                ScriptObject& v = Needed(m.Use(At(variables, i)));
                const auto say = [&](uint8_t kind) { out.Byte(kind), out.Text(PathOf(m, &v)), count++; }; // 82C55AD8
                if (Is(m, v, u"Engine.SeqVar_Bool"))
                    say(1), out.Int(Field<int32_t>(m, v, u"bValue"));
                else if (Is(m, v, u"Engine.SeqVar_Int"))
                    say(2), out.Int(Field<int32_t>(m, v, u"IntValue"));
                else if (Is(m, v, u"Engine.SeqVar_String"))
                    say(3), out.Text(Field<std::u16string>(m, v, u"StrValue"));
                else if (Is(m, v, u"Engine.SeqVar_Float"))
                    say(4), out.Float(Field<float>(m, v, u"FloatValue"));
            }
        }
        out.Change(start, count);
    }

    std::vector<ScriptObject*> KeptValues(ScriptMachine& m, EngineState& state, const std::u16string& package)
    {
        for (const Level& level : state.levels)
            if (CompareText(PackageOf(m, level.object), package) == 0)
                return level.graphs.empty() ? std::vector<ScriptObject*>{} : AllInside(m, level.graphs[0], u"SHGame.SeqEvent_SavedVariable");
        return {};
    }

    bool WriteLevels(ScriptMachine& m, EngineState& state, SaveWriter& out)
    {
        if (!WritePlayer(m, state, out))
            return false;
        // Those that come and go, 82A01F50, but not the one that is always there
        const ScriptArray& all = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
        const std::u16string always = PackageOf(m, WorldInfo(state));
        std::vector<ScriptName> names;
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const one = m.Use(At(all, i)))
                if (const ScriptName name = Field<ScriptName>(m, *one, u"PackageName"); name != ScriptName{} && NameText(m, name) != always && std::ranges::find(names, name) == names.end())
                    names.push_back(name);
        const size_t levels = out.Place();
        int32_t count = 0;
        out.Int(0);
        for (const ScriptName name : names)
        {
            ScriptObject& level = Needed(StreamedLevel(m, state, name));
            if (!Field<bool>(m, level, u"bShouldBeVisible") && !Field<bool>(m, level, u"bShouldBeLoaded"))
                continue;
            out.Text(NameText(m, name)), out.Byte(1);
            out.Byte(Field<bool>(m, level, u"bShouldBeVisible")), out.Byte(Field<bool>(m, level, u"bIsVisible"));
            count++;
        }
        out.Change(levels, count);

        // The areas in which levels appear that are switched off
        const size_t areas = out.Place();
        count = 0;
        out.Int(0);
        for (ScriptObject* const area : ActorsOf(m, state, u"Engine.LevelStreamingVolume"))
            if (Field<bool>(m, *area, u"bDisabled"))
                out.Text(PathOf(m, area)), out.Byte(1), count++;
        out.Change(areas, count);
        return true;
    }

    bool WriteGame(ScriptMachine& m, EngineState& state, SaveWriter& out)
    {
        if (!WritePlayer(m, state, out) || !GameOf(m, state))
            return false;
        WriteThings(m, state, kNoLevel, out);
        return true;
    }

    void RegisterSavedGames(ScriptMachine& machine, EngineState& state)
    {
        // `what` with the thing and the data, if they are of this kind
        const auto save = [&](const std::u16string& cls, const char16_t* kind, auto what) {
            machine.Register(u"SHGame." + cls + u".Save", [&state, kind, what](NativeCall& call) {
                ScriptMachine& m = call.machine;
                if (ScriptObject* const data = As(m, m.Use(call.Get<ScriptObject*>(0)), kind))
                    what(m, state, *call.self, *data);
            });
        };
        // These do not look at what they are given: other data would be written over
        const auto trust = [&](const std::u16string& cls, const char16_t* kind, auto what) {
            machine.Register(u"SHGame." + cls + u".Save", [&state, kind, what](NativeCall& call) {
                what(call.machine, state, *call.self, Needed(As(call.machine, call.machine.Use(call.Get<ScriptObject*>(0)), kind)));
            });
        };
        const auto entity = [&](const std::u16string& cls, const char16_t* kind, auto more) {
            save(cls, kind, [more](ScriptMachine& m, EngineState& s, ScriptObject& thing, ScriptObject& data) { SaveEntity(m, thing, data), more(m, s, thing, data); });
        };
        // VERIFIED_NOOP: 82A0BD40 is a single blr; 82B1EEE0 and 82B1ED58 only look at what kind of data it is.
        for (const char16_t* name : { u"EntityBase.BeforeSave", u"ActionPoint.Save", u"HiddenSoundObject.Save", u"TalkPrompt.Save" })
            machine.Register(std::u16string(u"SHGame.") + name, [](NativeCall&) {});
        entity(u"ActionPoint2", u"SHGame.ActionPoint2SaveData", [](ScriptMachine& m, EngineState&, ScriptObject& thing, ScriptObject& data) { // 82B1D058
            Field<int32_t>(m, data, u"m_ActiveCompIndex") = Field<int32_t>(m, thing, u"m_ActiveCompIndex");
        });
        entity(u"BreakableGlass", u"SHGame.BreakableGlassSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& thing, ScriptObject& data) { // 82B2FCD8
            Field<int32_t>(m, data, u"m_Durability") = Field<int32_t>(m, thing, u"m_Durability");
        });
        entity(u"PushableObject", u"SHGame.PushableObjectSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& thing, ScriptObject& data) { // 82B31140
            Field<Vector>(m, data, u"m_Location") = Field<Vector>(m, thing, u"Location"), Field<Rotator>(m, data, u"m_Rotation") = Field<Rotator>(m, thing, u"Rotation");
        });
        entity(u"Radio", u"SHGame.RadioSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& thing, ScriptObject& data) { // 82B2F2E0
            const int32_t list = Field<int32_t>(m, thing, u"CurrentTrackListIndex");
            Field<uint8_t>(m, data, u"InternalState") = Field<uint8_t>(m, thing, u"InternalState"), Field<int32_t>(m, data, u"CurrentTrackListIndex") = list;
            Field<int32_t>(m, data, u"CurrentTrackIndex") = s.saving ? Field<int32_t>(m, thing, u"CurrentTrackIndex") : Field<ScriptArray>(m, thing, list == 0 ? u"TrackList" : u"TrackList2").count;
        });
        trust(u"SmashableActor", u"SHGame.SmashableActorSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& thing, ScriptObject& data) { // 82B18770
            Field<float>(m, data, u"AnimStartTime") = Field<float>(m, thing, u"AnimStartTime"), Field<int32_t>(m, data, u"CurrentSmashStep") = Field<int32_t>(m, thing, u"CurrentSmashStep");
            Field<int32_t>(m, data, u"State") = Field<uint8_t>(m, thing, u"State");
        });
        trust(u"Mysteries", u"SHGame.MysteriesSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { SaveMysteries(m, part, data); });
        trust(u"Notes", u"SHGame.NotesSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { SaveNotes(m, part, data); });
        trust(u"Tips", u"SHGame.TipsSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { SaveTips(m, part, data); });
        trust(u"Objectives", u"SHGame.ObjectivesSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { SaveObjectives(m, part, data); });
        trust(u"PsychoProfile", u"SHGame.PsychoProfileSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& profile, ScriptObject& data) { // 82BF9AA8
            const Members table = Inside(m, profile, u"TheTable");
            CopyValue(VariableOf(m, *data.type, u"Profile"), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, data, u"Profile")), reinterpret_cast<const std::byte*>(&table.Get<ScriptArray>(u"Profile")));
        });
        trust(u"PuzzleManager", u"SHGame.PuzzleSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& puzzles, ScriptObject& data) { SavePuzzles(m, puzzles, data); });
        save(u"RichPresenceManager", u"SHGame.RichPresenceManagerSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& says, ScriptObject& data) { // 82B9DAC0
            Field<int32_t>(m, data, u"m_Location") = Field<int32_t>(m, says, u"m_LocationVal"), Field<int32_t>(m, data, u"m_Activity") = Field<int32_t>(m, says, u"m_ActivityVal");
            Field<float>(m, data, u"m_ActivityTime") = Field<float>(m, says, u"m_ActivityTime");
        });
        save(u"SeqAct_AIPawnFactory", u"SHGame.AIPawnFactorySaveData", [](ScriptMachine& m, EngineState&, ScriptObject& op, ScriptObject& data) { // 82C729D8
            Field<bool>(m, data, u"m_Spawned") = Field<bool>(m, op, u"m_Spawned");
        });
        save(u"SHDamageVolume", u"SHGame.SHDamageVolumeSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& area, ScriptObject& data) { // 82C3FB40
            Field<bool>(m, data, u"m_Enabled") = Field<bool>(m, area, u"m_Enabled"), Field<int32_t>(m, data, u"m_DmgAccum") = Field<int32_t>(m, area, u"m_DmgAccum");
        });
        save(u"SHTriggerVolume", u"SHGame.SHTriggerVolumeSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& area, ScriptObject& data) { // 82C3D1D0
            Field<bool>(m, data, u"m_Enabled") = Field<bool>(m, area, u"m_Enabled");
        });
        trust(u"SHPawn", u"SHGame.SHPawnSaveData", SavePerson);
        save(u"SHPickup", u"SHGame.SHPickupSaveData", SavePickup);
        save(u"SHPickupFactory", u"SHGame.SHPickupFactorySaveData", SavePlace);
        save(u"SHInventoryManager", u"SHGame.SHInventoryManagerSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& bag, ScriptObject& data) { SaveBag(m, bag, data); });
        save(u"SHInventoryController", u"SHGame.SHInventoryControllerSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& hands, ScriptObject& data) { SaveHands(m, hands, data); });
        trust(u"SHMap", u"SHGame.SHMapSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject&, ScriptObject& data) { // 82ACD820
            if (ScriptObject* const game = GameOf(m, s))
                if (ScriptObject* const maps = m.Use(Field<ScriptObject*>(m, *game, u"MapWorker")))
                    SaveMaps(m, s, *maps, data);
        });
        trust(u"SHMapWorker", u"SHGame.SHMapSaveData", SaveMaps);
        machine.Register(u"SHGame.SHGameInfo.Save", [&state](NativeCall& call) { SaveGame(call.machine, state, *call.self, call.machine.Use(call.Get<ScriptObject*>(0))); });
        const auto of_registrator = [&](const char16_t* name, void (*what)(ScriptMachine&, EngineState&, ScriptObject&, ScriptObject*, ScriptObject*)) {
            machine.Register(std::u16string(u"SHGame.SHGameSaveRegistrator.") + name, [&state, what](NativeCall& call) { what(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<ScriptObject*>(1)); });
        };
        machine.Register(u"SHGame.SHGameSaveRegistrator.GetInstance", [&state](NativeCall& call) { call.Return(state.saves); }); // 82C5E630
        of_registrator(u"Register", [](ScriptMachine& m, EngineState& s, ScriptObject& saves, ScriptObject* who, ScriptObject* data) { // 82C5E660
            if (s.playing)
                RegisterInSaves(m, saves, who, data);
        });
        of_registrator(u"Unregister", [](ScriptMachine& m, EngineState& s, ScriptObject& saves, ScriptObject* who, ScriptObject* data) { // 82C5E708
            if (s.playing)
                RemoveFromSaves(m, saves, who, data);
        });
        of_registrator(u"RegisterDependencySaveOrder", [](ScriptMachine& m, EngineState&, ScriptObject& saves, ScriptObject* who, ScriptObject* on) { AddDependency(m, saves, u"RegistredDependencies", who, on); }); // 82C5EBD8
        of_registrator(u"UnregisterDependencySaveOrder", [](ScriptMachine& m, EngineState&, ScriptObject& saves, ScriptObject* who, ScriptObject* on) { RemoveDependency(m, saves, u"RegistredDependencies", who, on); }); // 82C5EBF0
        of_registrator(u"RegisterDependencyData", [](ScriptMachine& m, EngineState&, ScriptObject& saves, ScriptObject* who, ScriptObject* on) { AddDependency(m, saves, u"RegistredDependenciesData", who, on); }); // 82C5EC08
        of_registrator(u"UnregisterDependencyData", [](ScriptMachine& m, EngineState&, ScriptObject& saves, ScriptObject* who, ScriptObject* on) { RemoveDependency(m, saves, u"RegistredDependenciesData", who, on); }); // 82C5EC20
        machine.Register(u"SHGame.SHInventoryManager.BeforeSave", [&state](NativeCall& call) { PrepareBag(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHPickup.BeforeSave", [&state](NativeCall& call) { // 82C34770
            NeedsItem(call.machine, state, *call.self, Field<ScriptObject*>(call.machine, *call.self, u"m_Item"));
        });
    }
}
