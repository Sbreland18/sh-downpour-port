#include "small_steps.h"

#include "ai_orders.h"
#include "animation_trees.h"
#include "bone_meshes.h"
#include "conditions.h"
#include "diary.h"
#include "input_sets.h"
#include "interface_films.h"
#include "chapters.h"
#include "front_end.h"
#include "game_turn.h"
#include "level_steps.h"
#include "loading_screens.h"
#include "newcomers.h"
#include "pickups.h"
#include "player_change.h"
#include "reach.h"
#include "saving.h"
#include "sequences.h"
#include "static_cameras.h"
#include "text.h"
#include "weapon_animations.h"
#include "weather.h"

#include <algorithm>
#include <array>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        // Somebody, or whom a controller plays. 826E8CE0, 82ADA748
        ScriptObject* PersonOrPlayed(ScriptMachine& m, ScriptObject* who)
        {
            ScriptObject* const controller = As(m, who, u"Engine.Controller");
            return As(m, controller ? Field<ScriptObject*>(m, *controller, u"Pawn") : who, u"SHGame.SHPawn");
        }
        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a thing in a bag without what it is");
            return *one;
        }
        ScriptObject* FirstTarget(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            return targets.count > 0 ? At(targets, 0) : nullptr;
        }
        // Each target, the last one first
        template <typename Use> void EachTarget(ScriptMachine& m, ScriptObject& op, const Use& use)
        {
            for (int32_t i = Field<ScriptArray>(m, op, u"Targets").count; i-- > 0;)
                use(At(Field<ScriptArray>(m, op, u"Targets"), i));
        }

        // 82C12878
        void ChooseTracks(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            EachTarget(m, op, [&](ScriptObject* target) {
                const int32_t wanted = Field<int32_t>(m, op, u"m_TracklistIndex");
                if (ScriptObject* const radio = As(m, target, u"SHGame.Radio"))
                    if (int32_t& now = Field<int32_t>(m, *radio, u"CurrentTrackListIndex"); now != wanted)
                        now = std::clamp(wanted, 0, 1); // there are two lists
            });
            FireIf(m, op, 0);
        }

        // 82BFCE30, 82BFCF10: some things that somebody carries glow, or no longer. Which: those in the hands with these numbers, those hung to these
        // places of the body, or those that are called so
        void LetThingsGlow(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            ScriptObject* const person = PersonOrPlayed(m, Field<ScriptObject*>(m, op, u"m_Pawn"));
            ScriptObject* const bag = person ? m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryManager")) : nullptr;
            ScriptObject* const first = bag && state.touched ? FirstPlayer(m, state) : nullptr;
            ScriptObject* const player = first ? As(m, Field<ScriptObject*>(m, *first, u"Pawn"), u"SHGame.SHPawn") : nullptr;
            if (player)
            {
                const auto has = [&]<typename T>(const char16_t* list, const T& one) {
                    const ScriptArray& all = Field<ScriptArray>(m, op, list);
                    const T* const data = reinterpret_cast<const T*>(all.data);
                    return std::any_of(data, data + all.count, [&](const T& other) {
                        if constexpr (std::is_same_v<T, std::u16string>)
                            return Folded(other) == Folded(one);
                        else
                            return other == one;
                    });
                };
                std::vector<ScriptObject*> meshes;
                const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
                for (int32_t i = slots.count; i-- > 0;)
                {
                    ScriptObject* const item = m.Use(InList(m, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item"));
                    const auto data = [&] { return Inside(m, Needed(m.Use(Field<ScriptObject*>(m, Needed(item), u"m_Definition"))), u"m_Data"); };
                    const int32_t hand = Field<int32_t>(m, Needed(item), u"m_AttachPointIndex");
                    const bool in_hand = hand != -1, hangs = !in_hand && Field<bool>(m, *item, u"m_InHolster");
                    if (!in_hand && !hangs)
                        continue; // nobody sees it
                    if (in_hand ? has(u"m_Equipped", hand) : has(u"m_Holstered", data().Get<ScriptName>(u"m_LinkSocket")))
                        meshes.push_back(Field<ScriptObject*>(m, *item, u"m_Mesh"));
                    else if (has(u"m_ItemID", data().Get<std::u16string>(u"m_ID")))
                        meshes.push_back(Field<ScriptObject*>(m, *item, u"m_Mesh"));
                }
                if (!meshes.empty())
                {
                    if (HasImpulse(m, op, 0))
                    {
                        MayGlow(m, state, *state.touched, *person, meshes);
                        if (const uint8_t how = Field<uint8_t>(m, op, u"m_EffectType"); how <= uint8_t(Glow::WornOut))
                            StartGlow(m, *state.touched, *person, player, Glow(how));
                    }
                    else
                        EndGlow(m, *state.touched, person, true), NeverGlow(m, state, *state.touched, *person);
                }
            }
            FireIf(m, op, 0);
        }

        // 82A5B598: the game goes to that chapter in its next turn
        void LoadChapterCalled(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const game = As(m, state.engine, u"OurGameFramework.OurGameEngine");
            if (!game)
                return;
            const Members next = Inside(m, *game, u"PendingChapter");
            next.Get<bool>(u"bIsDirty") = next.Get<bool>(u"bShowLoadingScreen") = true;
            next.Get<std::u16string>(u"ChapterName") = Field<std::u16string>(m, op, u"MapName");
        }

        // 82C01490: whether the player's radio hears them
        void ChangeDetection(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            const bool off = HasImpulse(m, op, 1), on = HasImpulse(m, op, 0);
            EachTarget(m, op, [&](ScriptObject* target) {
                ScriptObject* const who = PersonOrPlayed(m, target);
                if (!who)
                    return;
                constexpr uint32_t kSilent = 11; // a state of a person
                bool& heard = Field<bool>(m, *who, u"m_Detectable");
                const auto is_heard = [&] { return heard && Field<int32_t>(m, *who, u"Health") > 0 && !HasState(m, *who, kSilent); }; // 82B0DD40
                heard = !off && (on || !is_heard());
            });
            FireIf(m, op, 0);
        }

        // 82ACBEB0
        void ShowOnMap(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            ScriptObject* const thing = As(m, FirstTarget(m, op), u"SHGame.EntityBase");
            ScriptObject* const mark = thing ? m.Use(Field<ScriptObject*>(m, *thing, u"m_MapComponent")) : nullptr;
            if (mark)
                Field<uint8_t>(m, *mark, u"Visibility") = Field<uint8_t>(m, op, u"Display");
            FireNamed(m, op, mark ? u"Success" : u"Fail");
        }

        // 82ACA9E0
        void AskForObjective(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            bool there = false;
            if (ScriptObject* const wanted = Field<ScriptObject*>(m, op, u"Objective"))
            {
                ScriptObject* const page = DiaryPart(m, state, u"Objectives", u"SHGame.Objectives"); // 82AC9190
                if (!page)
                    throw ScriptError("an objective without a diary");
                const ScriptName name = Inside(m, *wanted, u"Record").Get<ScriptName>(u"TitleId");
                const ScriptArray& all = Field<ScriptArray>(m, *page, u"Records");
                for (int32_t i = 0; i < all.count && !there; i++) // 82ACA980
                    there = InList(m, *page, u"Records", all, i).Get<ScriptName>(u"TitleId") == name;
            }
            FireNamed(m, op, there ? u"True" : u"False");
        }

        // Function 284 of an achievement: the console's number for it
        int32_t NumberOf(ScriptMachine& m, ScriptObject& achievement)
        {
            static constexpr std::pair<const char16_t*, int32_t> kNumbers[] = { { u"NowYouAreCooking", 1 }, { u"OutOfTheFryingPan", 2 }, { u"GoingOffTheRails", 3 }, { u"FoundAFriend", 4 }, { u"WhateverDoesNotKillYou", 5 },
                { u"AshesAshes", 6 }, { u"BrokenCycle", 7 }, { u"NoTurningBack", 8 }, { u"EndingA", 9 }, { u"EndingC", 10 }, { u"EndingB", 11 }, { u"EndingD", 12 }, { u"EndingE", 13 }, { u"CapitalPunishment", 14 },
                { u"GoodBehavior", 15 }, { u"SilentHillTourGuide", 16 }, { u"UselessTrinkets", 17 }, { u"Birdman", 18 }, { u"CallingAllCars", 20 }, { u"NeighborhoodWatch", 22 }, { u"ArtAppreciation", 23 }, { u"SilentAlarm", 24 },
                { u"WillWorkForFood", 25 }, { u"CuttingRoomFloor", 26 }, { u"TurnBackTime", 27 }, { u"WhatIsYourSign", 29 }, { u"TelltaleHeart", 30 }, { u"DustToDust", 31 }, { u"LongWalkShortPier", 32 }, { u"SpotTheDifference", 33 },
                { u"SilenceIsGolden", 34 }, { u"ShadowBoxer", 35 }, { u"PinataParty", 36 }, { u"Lockdown", 37 }, { u"TheBiggerTheyAre", 38 }, { u"FightOrFlight", 39 }, { u"SilentHillHistoricSociety", 42 }, { u"StayOfExecution", 43 },
                { u"GunControl", 44 }, { u"Hypochondriac", 45 }, { u"PuzzleMaster", 46 } };
            for (const auto& [name, number] : kNumbers)
                if (As(m, &achievement, (std::u16string(u"SHGame.SHAchievement_") + name).c_str()))
                    return number;
            return -1;
        }

        // 82A510C8: it is given to the player as soon as the console can do that
        void WinAchievement(ScriptMachine& m, EngineState& state, ScriptObject& achievement)
        {
            const auto there = std::ranges::find_if(state.subsystems, [&](ScriptObject* one) { return As(m, one, u"OurGameOnlineSubsystem.OurAchievements") != nullptr; }); // 82A52E70
            if (there == state.subsystems.end())
                return;
            const int32_t number = NumberOf(m, achievement);
            const ScriptArray& all = Field<ScriptArray>(m, **there, u"Achievements");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, **there, u"Achievements", all, i); one.Get<int32_t>(u"Id") == number)
                {
                    constexpr uint8_t kLocked = 0, kWon = 1;
                    if (uint8_t& now = one.Get<uint8_t>(u"State"); now == kLocked)
                        now = kWon;
                    return;
                }
        }

        // 82A46B38
        void SwitchLayerOfInput(ScriptMachine& m, ScriptObject& op)
        {
            ScriptObject* const player = As(m, FirstTarget(m, op), u"OurGameInput.OurInputController");
            const bool on = Links(m, op, u"InputLinks").count > 0 && HasImpulse(m, op, 0);
            FireNamed(m, op, player && SwitchInputLayer(m, *player, Field<ScriptName>(m, op, u"LayerName"), on, &op) ? u"Success" : u"Failed");
        }

        // 82C019A8: whether somebody is of one of these kinds, or whether the player has been
        void AskForKind(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const who = PersonOrPlayed(m, FirstTarget(m, op));
            const std::u16string now = who ? PathOf(m, m.World().Refer(who->type->id.package, who->type->id.object)) : u"";
            const auto wanted = [&](const std::u16string& kind) { // 82C01898
                const ScriptArray& kinds = Field<ScriptArray>(m, op, u"PawnTypes");
                for (int32_t i = 0; i < kinds.count; i++)
                    if (At(kinds, i) && Folded(PathOf(m, m.Use(At(kinds, i)))) == Folded(kind))
                        return true;
                return false;
            };
            FireNamedOf(m, op, u"Current", wanted(now) ? u"Current " + now : u"Current Not Found");
            ScriptObject* const info = WorldInfo(state);
            if (ScriptObject* const game = info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr)
            {
                const ScriptArray& before = Field<ScriptArray>(m, *game, u"CurrentPawnClasses");
                for (int32_t i = 0; i < before.count; i++)
                    if (const std::u16string& one = reinterpret_cast<const std::u16string*>(before.data)[i]; Folded(one) != Folded(now) && wanted(one))
                        return FireNamedOf(m, op, u"Previous", u"Previous " + one);
            }
            FireNamedOf(m, op, u"Previous", u"Previous Not Found");
            // The original goes through the step's groups of links now (82BFA390), where this class does nothing (function 444: 82A0BD40).
        }

        // 82C01E28: a shadow gets its health from somebody else, whom it is a friend of
        void LinkHealth(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const shadow = As(m, PersonOrPlayed(m, Field<ScriptObject*>(m, op, u"m_Slave")), u"SHGame.SHPawnShadowBase");
            if (!shadow)
                return;
            ScriptObject* const heart = PersonOrPlayed(m, Field<ScriptObject*>(m, op, u"m_Master"));
            Field<ScriptObject*>(m, *shadow, u"m_PawnHeart") = heart;
            ScriptObject* const listener = heart ? TakesOrders(m, shadow) : nullptr;
            if (!listener)
                return;
            ScriptObject* const agent = As(m, AgentOf(m, state, heart), u"SHGameAI.AIAgentPawn");
            ScriptObject& request = MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlSetFriend"); // 82BF7160
            Field<ScriptObject*>(m, request, u"m_Friend") = agent, Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr;
            PassOrder(m, *listener, request);
        }

        // 82C12628: something that throws things throws one, or begins to do it again and again, or stops
        void ThrowThings(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            if (!Field<bool>(m, op, u"m_LoopValid")) // its times were not good
                return;
            const bool again = HasImpulse(m, op, 1), once = HasImpulse(m, op, 0);
            EachTarget(m, op, [&](ScriptObject* target) {
                ScriptObject* const caster = As(m, target, u"SHGame.ObjectCaster");
                if (!caster)
                    return;
                const bool ready = Field<bool>(m, *caster, u"m_IsEnabled");
                float& wait = Field<float>(m, *caster, u"m_TimeToCast");
                const std::array<float, 3> times = Field<std::array<float, 3>>(m, op, u"m_LoopData");
                if (once)
                {
                    if (ready && wait < 0.0f)
                        wait = 0.0f, Field<bool>(m, *caster, u"m_LoopInProgress") = false; // only once
                }
                else if (!again)
                    wait = -1.0f;
                else if (ready)
                {
                    Field<std::array<float, 3>>(m, *caster, u"m_LoopData") = times;
                    wait = times[0];
                    Field<bool>(m, *caster, u"m_LoopInProgress") = true;
                }
            });
        }
    }

    namespace
    {
        // 82C0FC50: people, through their controllers, and other actors with bones look like something else. It is over at the first that can't.
        bool SwapModels(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& model)
        {
            bool any = false;
            for (int32_t i = 0; i < Field<ScriptArray>(m, op, u"Targets").count; i++)
            {
                ScriptObject* const target = At(Field<ScriptArray>(m, op, u"Targets"), i);
                ScriptObject *person = nullptr, *mesh = nullptr;
                if (ScriptObject* const controller = As(m, target, u"Engine.Controller"))
                {
                    person = As(m, Field<ScriptObject*>(m, *controller, u"Pawn"), u"SHGame.SHPawn");
                    mesh = person ? Field<ScriptObject*>(m, *person, u"Mesh") : nullptr;
                }
                else if (ScriptObject* const actor = As(m, target, u"Engine.SkeletalMeshActor"))
                    mesh = Field<ScriptObject*>(m, *actor, u"SkeletalMeshComponent");
                if (!mesh)
                    return false;
                ScriptObject* const own_kind = As(m, mesh, u"SHGame.SHAnimSkelMeshComponent");
                if (own_kind && Field<bool>(m, *own_kind, u"SocketsDataInitialized")) // 82BAEED8
                {
                    ResizeArray(ElementOf(m, *own_kind, u"SocketsData"), Field<ScriptArray>(m, *own_kind, u"SocketsData"), 0);
                    Field<bool>(m, *own_kind, u"SocketsDataInitialized") = false;
                }
                any = true;
                if (person)
                {
                    if (const ScriptArray& sets = Field<ScriptArray>(m, op, u"AnimSets"); sets.count > 0)
                    {
                        ScriptArray& own = Field<ScriptArray>(m, *mesh, u"AnimSets");
                        const int32_t from = Field<bool>(m, op, u"ReplaceAnimSets") ? 0 : own.count;
                        ResizeArray(ElementOf(m, *mesh, u"AnimSets"), own, from + sets.count);
                        std::copy_n(reinterpret_cast<ScriptObject**>(sets.data), sets.count, reinterpret_cast<ScriptObject**>(own.data) + from);
                    }
                    else if (own_kind)
                        SetWeapon(m, state, *own_kind, Field<ScriptName>(m, *own_kind, u"ActualWeaponName"), true);
                }
                ChangeBoneMesh(m, state, *mesh, &model, false);
                RenewAnimations(m, state, *mesh);
                if (person)
                {
                    ScriptObject* const news = m.MakeObject(m.Program().Find(u"SHGame.PawnActionSwapModelNotify"), &op, {}, nullptr);
                    ScriptArray& actions = Field<ScriptArray>(m, *person, u"m_NewActions"); // function 1228, 82C1EA70
                    ResizeArray(ElementOf(m, *person, u"m_NewActions"), actions, actions.count + 1);
                    reinterpret_cast<ScriptObject**>(actions.data)[actions.count - 1] = news;
                }
                if (own_kind)
                    PlaceSockets(m, state, *own_kind);
            }
            return any;
        }
        void SwapModel(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            if (Field<ScriptArray>(m, op, u"Targets").count == 0)
            {
                m.Warn("a step gives nobody another model");
                return FireIf(m, op, 1);
            }
            ScriptObject* const model = Field<ScriptObject*>(m, op, u"SkelMesh");
            if (!model)
                return m.Warn("a step gives somebody no model"); // and nothing goes on after it
            FireIf(m, op, SwapModels(m, state, op, *model) ? 0 : 1);
        }
    }

    bool ActivateSmallStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82C12878: ChooseTracks(m, state, op); return true;
        case 0x82C01490: ChangeDetection(m, state, op); return true;
        case 0x82ACBEB0: ShowOnMap(m, state, op); return true;
        case 0x82ACA9E0: AskForObjective(m, state, op); return true;
        case 0x82A51978:
            if (ScriptObject* const achievement = Field<ScriptObject*>(m, op, u"Achievement"))
                WinAchievement(m, state, *achievement);
            CallTargets(m, state, op);
            return true;
        case 0x82BFCE30: LetThingsGlow(m, state, op); return true;
        case 0x82A5B598: LoadChapterCalled(m, state, op); return true;
        case 0x82A46B38: SwitchLayerOfInput(m, op); return true;
        case 0x82C019A8: AskForKind(m, state, op); return true;
        case 0x82C12628: ThrowThings(m, state, op); return true;
        case 0x82C72AC8: AskForNewcomer(m, state, op); return true;
        case 0x82C0FC50: SwapModel(m, state, op); return true;
        default: return ActivateSaveStep(m, state, op, function) || ActivateLoadingScreenStep(m, state, op, function) || ActivateChapterStep(m, state, op, function) || ActivateMenuStep(m, state, op, function) || ActivateChangeStep(m, state, op, function) || ActivateDissolveStep(m, state, op, function) || ActivateFilmStep(m, state, op, function);
        }
    }

    std::optional<bool> UpdateSmallStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        switch (function)
        {
        case 0x82C01E28: LinkHealth(m, state, op); return true;
        case 0x82CDF4C0: CommandAll(m, state, op); return true;
        case 0x82C724C8: return BringNewcomer(m, state, op);
        case 0x82C02208: return WatchMind(m, state, op);
        case 0x82A0AF88: return UpdateFilmStep(m, state, op);
        default:
            if (const std::optional<bool> over = UpdateChapterStep(m, state, op, function, seconds))
                return over;
            if (const std::optional<bool> over = UpdateChangeStep(m, state, op, function))
                return over;
            return UpdateSaveStep(m, state, op, function, seconds);
        }
    }
}
