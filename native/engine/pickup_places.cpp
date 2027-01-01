#include "pickup_places.h"

#include "bone_meshes.h"
#include "components.h"
#include "gadgets.h"
#include "interface_films.h"
#include "game_turn.h"
#include "pickups.h"
#include "reach.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "teleport.h"
#include "weapon_breaks.h"

#include "text.h"

namespace Native
{
    using namespace Steps;
    namespace
    {
        enum State : uint8_t // of SHGame.SHPickupFactory.E_PickupFactoryState
        {
            Waits = 1, // for the time to come
            Shows = 2, // a model that stands for the thing
            Lies = 3,  // the thing itself, as a pickup
            Removed = 4,
            Gone = 5,
        };

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a place for a thing without something that it needs");
            return *one;
        }
        uint8_t& StateOf(ScriptMachine& m, ScriptObject& place) { return Field<uint8_t>(m, place, u"m_State"); }
        ScriptObject* DefinitionOf(ScriptMachine& m, ScriptObject& place) { return m.Use(Field<ScriptObject*>(m, place, u"m_ItemDef")); }

        // ---- What lies there ----

        // Function 924 of a place
        ScriptObject* MakeItsThing(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            ScriptObject* const definition = DefinitionOf(m, place);
            const auto one = [&](const char16_t* name) { return m.Use(Field<ScriptObject*>(m, place, name)); };
            const auto plain = [&](const char16_t* cls) { return MakeThing(m, state, m.Program().Find(cls), &place, definition); };
            if (Is(m, place, u"SHGame.SHPickupFactory_Weapon")) // 82C3AA60
                return MakeWeapon(m, state, &place, definition, one(u"m_XWeaponSpec"), &Needed(one(u"m_ZWeaponClass")));
            if (Is(m, place, u"SHGame.SHPickupFactory_Ammo")) // 82C3A468
                return MakeCartridges(m, state, definition, one(u"m_XAmmoDef"), &place);
            if (Is(m, place, u"SHGame.SHPickupFactory_Puzzle")) // 82C3A9B0, 82AFB6E0
                return plain(u"SHGame.SHInventory_Puzzle");
            if (Is(m, place, u"SHGame.SHPickupFactory_Gadget")) // 82C3A4B8
            {
                ScriptObject* const thing = MakeGadget(m, state, &place, definition, one(u"m_ZGadgetClass"));
                if (thing && Field<bool>(m, place, u"m_ZSpawnEnabled"))
                    SwitchGadget(m, state, *thing, true);
                return thing;
            }
            if (Is(m, place, u"SHGame.SHPickupFactory_Medikit")) // 82C3A648
                return MakeMedicine(m, state, &place, definition, one(u"m_XMedikitDef"));
            if (Is(m, place, u"SHGame.SHPickupFactory_Map")) // 82C3A5D8, 82AFB1F8
            {
                const Members from = Inside(m, place, u"m_MapDef");
                const ScriptArray& maps = from.Get<ScriptArray>(u"m_Maps");
                std::vector<ScriptObject*> there;
                for (int32_t i = 0; i < maps.count; i++)
                    if (At(maps, i))
                        there.push_back(At(maps, i));
                ScriptObject* const thing = there.empty() ? nullptr : plain(u"SHGame.SHInventory_Map");
                if (thing)
                {
                    const Members to = Inside(m, *thing, u"m_MapDef");
                    ScriptArray& own = to.Get<ScriptArray>(u"m_Maps");
                    ResizeArray(to.ElementOf(u"m_Maps"), own, int32_t(there.size()));
                    std::copy(there.begin(), there.end(), reinterpret_cast<ScriptObject**>(own.data));
                    for (const char16_t* flag : { u"m_NotifyPlayer", u"m_OpenDiary" })
                        to.Get<bool>(flag) = from.Get<bool>(flag);
                }
                return thing;
            }
            if (Is(m, place, u"SHGame.SHPickupFactory_Mystery")) // 82C3A950, 82AFB568
            {
                const Members from = Inside(m, place, u"m_MysteryDef");
                ScriptObject* const thing = from.Get<ScriptObject*>(u"m_GfxMovie") ? plain(u"SHGame.SHInventory_Mystery") : nullptr;
                if (thing)
                    CopyValues(from.Type(), Inside(m, *thing, u"m_MysteryDef").Data(), from.Data());
                return thing;
            }
            throw ScriptError("a place for things of no kind");
        }

        // Function 908 of an SHGame.SHPickupStack, which is there for whoever wants to take one: 82C3C2F0
        ScriptObject* TakeFromStack(ScriptMachine& m, EngineState& state, ScriptObject& stack)
        {
            if (!Is(m, stack, u"SHGame.SHPickupStack_Weapon"))
                throw ScriptError("a stack of nothing");
            const ScriptArray& all = Field<ScriptArray>(m, stack, u"m_SpawnItem");
            int32_t& next = Field<int32_t>(m, stack, u"m_NextIndex");
            if (next < 0 || next >= all.count)
                throw ScriptError("a stack of things without the next one");
            const Members kind = InList(m, stack, u"m_SpawnItem", all, next);
            ScriptObject* const thing = MakeWeapon(m, state, &stack, m.Use(kind.Get<ScriptObject*>(u"m_Def")), m.Use(kind.Get<ScriptObject*>(u"m_Spec")));
            next = m.random.Next() % all.count;
            return thing;
        }

        // Of what has come from a place that makes things again: how many of `record` still lie around, without those that are gone
        int32_t StillLying(ScriptMachine& m, const Members& record)
        {
            ScriptArray& items = record.Get<ScriptArray>(u"m_Items");
            int32_t lying = 0;
            for (int32_t i = items.count; i-- > 0;)
            {
                ScriptObject *const item = m.Use(At(items, i)), *const owner = item ? m.Use(Field<ScriptObject*>(m, *item, u"m_Owner")) : nullptr;
                if (!owner || IsLeaving(m, *owner))
                    RemoveFromArray(record.ElementOf(u"m_Items"), items, i, 1);
                else
                    lying += Is(m, *owner, u"SHGame.SHPickup");
            }
            return lying;
        }

        // 82C35248: a thing for the level. A place that makes them again lets no more than so many lie around: the oldest one that nobody took goes.
        ScriptObject* MakeForLevel(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            constexpr int32_t kFromLevel = 1, kFromStack = 2, kAgain = 16; // of m_Flags
            const bool stack = Is(m, place, u"SHGame.SHPickupStack"); // 82C3B7E8
            ScriptObject* const thing = stack ? &Needed(TakeFromStack(m, state, place)) : MakeItsThing(m, state, place);
            if (!thing)
                return nullptr;
            if (!stack)
                Field<ScriptObject*>(m, *thing, u"m_Owner") = &place;
            int32_t& flags = Field<int32_t>(m, *thing, u"m_Flags");
            flags |= stack ? kFromStack : kFromLevel;
            if (!stack && Field<float>(m, place, u"m_SpawnTime") == 0.0f)
                return thing;
            flags |= kAgain;

            const ObjectVariable& element = ElementOf(m, place, u"m_Spawned");
            ScriptArray& all = Field<ScriptArray>(m, place, u"m_Spawned");
            const auto items = [&](int32_t i) -> ScriptArray& { return InList(m, place, u"m_Spawned", all, i).Get<ScriptArray>(u"m_Items"); };
            int32_t oldest = -1;
            for (int32_t i = all.count; i-- > 0;)
            {
                const int32_t lying = StillLying(m, InList(m, place, u"m_Spawned", all, i));
                if (items(i).count == 0)
                    RemoveFromArray(element, all, i, 1), oldest--;
                else if (items(i).count == lying)
                    oldest = i;
            }
            if (all.count >= (stack ? int32_t(Field<uint8_t>(m, place, u"m_XSize")) : Field<int32_t>(m, place, u"m_SpawnedLimit")) && oldest >= 0)
            {
                for (int32_t i = items(oldest).count; i-- > 0;)
                    if (ScriptObject* const pickup = m.Use(Field<ScriptObject*>(m, *At(items(oldest), i), u"m_Owner")))
                        RemoveActor(m, state, *pickup); // 82B36D58
                RemoveFromArray(element, all, oldest, 1);
            }
            InsertInArray(element, all, all.count, 1);
            const Members record = InList(m, place, u"m_Spawned", all, all.count - 1);
            ResizeArray(record.ElementOf(u"m_Items"), record.Get<ScriptArray>(u"m_Items"), 1);
            *reinterpret_cast<ScriptObject**>(record.Get<ScriptArray>(u"m_Items").data) = thing;
            record.Get<int32_t>(u"m_Updated") = 0;
            return thing;
        }

        void SetRendering(ScriptMachine& m, ScriptObject& place, ScriptObject& mesh)
        {
            const Members how = Inside(m, place, u"m_RenderStuff");
            const float far_away = how.Get<float>(u"m_DrawDist");
            Field<float>(m, mesh, u"CachedMaxDrawDistance") = far_away > 0.0f ? far_away : Inside(m, Needed(DefinitionOf(m, place)), u"m_ModelAssets").Get<float>(u"m_ZDrawDist");
            Field<bool>(m, mesh, u"CastShadow") = how.Get<bool>(u"m_CastShadows");
        }

        // 82C35E90: the thing itself lies there, to be pushed around or falling
        void LayDown(ScriptMachine& m, EngineState& state, ScriptObject& place, bool falls)
        {
            StateOf(m, place) = Gone;
            if (ScriptObject* const before = m.Use(Field<ScriptObject*>(m, place, u"m_Pickup")))
                RemoveActor(m, state, *before), Field<ScriptObject*>(m, place, u"m_Pickup") = nullptr;
            ScriptObject* const thing = MakeForLevel(m, state, place);
            if (!thing)
                return; // the original notes in its log that it could not be made
            ScriptObject* const pickup = LayOut(m, state, &place, *thing, Field<Vector>(m, place, u"Location"), Field<Rotator>(m, place, u"Rotation"), true);
            Field<ScriptObject*>(m, place, u"m_Pickup") = pickup;
            if (!pickup)
                return;
            LieDown(m, state, *pickup, falls ? Lying::Waiting : Lying::Still);
            if (!falls)
                SetRendering(m, place, Needed(m.Use(Field<ScriptObject*>(m, *thing, u"m_Mesh"))));
            StateOf(m, place) = Lies;
        }

        // 82C35A90: only its model is there, until somebody takes the thing
        void ShowModel(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            ScriptObject* const definition = DefinitionOf(m, place);
            const auto part = [&](const char16_t* name) { return m.Use(Inside(m, *definition, u"m_ModelAssets").Get<ScriptObject*>(name)); };
            ScriptObject*& model = Field<ScriptObject*>(m, place, u"m_Model");
            if (model)
            {
                if (definition && Field<ScriptObject*>(m, *m.Use(model), u"SkeletalMesh") == part(u"m_Mesh"))
                {
                    StateOf(m, place) = Shows;
                    return Hide(m, state, *model, false);
                }
                DetachFrom(m, state, place, *model);
                model = nullptr;
            }
            ScriptObject* const shape = definition ? part(u"m_Mesh") : nullptr;
            if (!shape)
                return;
            if (!Field<ScriptObject*>(m, place, u"m_DynLightEnv"))
            {
                ScriptObject& light = SmallLight(m, place, &place, 0.01f);
                Field<bool>(m, light, u"bCastShadows") = Inside(m, place, u"m_RenderStuff").Get<bool>(u"m_CastShadows");
                AttachToActor(m, state, place, &light);
            }
            model = m.MakeObject(m.Program().Find(u"Engine.SkeletalMeshComponent"), &place, {}, nullptr);
            StateOf(m, place) = Shows;
            Field<ScriptObject*>(m, *model, u"SkeletalMesh") = shape, Field<ScriptObject*>(m, *model, u"PhysicsAsset") = part(u"m_PhyAsset");
            SetRendering(m, place, *model);
            SetLightEnvironment(m, state, *model, m.Use(Field<ScriptObject*>(m, place, u"m_DynLightEnv")));
            AttachToActor(m, state, place, model);
            FindAims(m, place, shape);
            if (state.touched)
                MayGlow(m, state, *state.touched, place, std::span<ScriptObject* const>(&model, 1));
        }

        // ---- When ----

        // Weapons that have to be won first are in a list, by their names.
        bool IsLocked(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            if (!state.pickups)
                return false;
            const ScriptArray& all = Field<ScriptArray>(m, *state.pickups, u"m_UnlockableRecords");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, *state.pickups, u"m_UnlockableRecords", all, i);
                if (Folded(one.Get<std::u16string>(u"m_ID")) == Folded(Inside(m, Needed(DefinitionOf(m, place)), u"m_Data").Get<std::u16string>(u"m_ID")))
                    return !one.Get<bool>(u"m_Unlocked");
            }
            return false;
        }
        bool FitsDifficulty(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            ScriptObject& game = Needed(As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo"));
            const Members on = Inside(m, place, u"m_SpawnDifficulty");
            const uint8_t now = on.Get<uint8_t>(u"m_BasedOn") == 0 ? GameDifficulty(m, state, game) : AdventureDifficulty(m, state, game);
            return on.Get<bool>(now == 0 ? u"m_On1Easy" : now == 1 ? u"m_On2Normal" : u"m_On3Hard");
        }
        // 82C3ACB0: as soon as there is ground below it
        void AppearLater(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            ScriptObject& pickups = *state.pickups;
            const float now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
            ScriptArray& all = Field<ScriptArray>(m, pickups, u"m_SpawnRecords");
            for (int32_t i = all.count; i-- > 0;)
                if (const Members one = InList(m, pickups, u"m_SpawnRecords", all, i); one.Get<ScriptObject*>(u"m_Factory") == &place)
                {
                    one.Get<float>(u"m_Time") = now;
                    return;
                }
            InsertInArray(ElementOf(m, pickups, u"m_SpawnRecords"), all, all.count, 1);
            const Members one = InList(m, pickups, u"m_SpawnRecords", all, all.count - 1);
            one.Get<ScriptObject*>(u"m_Factory") = &place, one.Get<float>(u"m_Time") = now;
            Field<float>(m, pickups, u"m_TimeToSpawnAttempt") = 0.0f;
        }

        // ---- On and off ----

        void PauseWaiting(ScriptMachine& m, ScriptObject& place, bool paused)
        {
            const ScriptName again = m.NameFrom(u"ReSpawnItem");
            const ScriptArray& all = Field<ScriptArray>(m, place, u"Timers");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, place, u"Timers", all, i); one.Get<ScriptName>(u"FuncName") == again && one.Get<ScriptObject*>(u"TimerObj") == &place)
                    one.Get<bool>(u"bPaused") = paused;
        }
    }

    void AppearIn(ScriptMachine& m, EngineState& state, ScriptObject& place, uint8_t event, bool forced)
    {
        if (!Field<bool>(m, place, u"m_Valid") || !Field<bool>(m, place, u"m_Enabled") || Field<uint8_t>(m, place, u"m_SpawnEvent") != event || StateOf(m, place) == Gone || IsLocked(m, state, place))
            return;
        if (!forced && event == 0 && !FitsDifficulty(m, state, place))
            return;
        switch (Field<uint8_t>(m, place, u"m_SpawnType"))
        {
        case 0: return ShowModel(m, state, place);
        case 1: return LayDown(m, state, place, false);
        case 2:
            if (forced)
                LayDown(m, state, place, true);
            else if (state.pickups)
                AppearLater(m, state, place);
            return;
        }
    }

    namespace
    {
        // 82C3A7A0: a film on a texture of the level shows what there is to find
        void ShowMystery(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            ScriptObject*& film = Field<ScriptObject*>(m, place, u"m_MoviePlayer");
            const Members how = Inside(m, place, u"m_GfxSettings");
            if (!film)
            {
                ScriptObject* const cls = m.Use(how.Get<ScriptObject*>(u"m_MoviePlayerClass"));
                if (!cls)
                    throw ScriptError("a mystery without the class of its film");
                film = m.MakeObject(cls->stored, &place, {}, nullptr);
                if (film)
                    Inside(m, *film, u"ObjectFlags").Get<int32_t>(u"A") |= 0x4000;
            }
            if (!film)
                return;
            Field<ScriptObject*>(m, *film, u"MovieInfo") = As(m, Inside(m, place, u"m_MysteryDef").Get<ScriptObject*>(u"m_GfxMovie"), u"GFxUI.GFxMovieInfo"); // 829ACB80
            Field<ScriptObject*>(m, *film, u"RenderTexture") = how.Get<ScriptObject*>(u"m_RenderTexture");
            Field<uint8_t>(m, *film, u"RenderTextureMode") = how.Get<uint8_t>(u"m_RenderTextureMode");
            Field<bool>(m, *film, u"bAllowFocus") = Field<bool>(m, *film, u"bAllowInput") = false;
            StartMovie(m, state, *film, false);
        }

        void Enable(ScriptMachine& m, EngineState& state, ScriptObject& place)
        {
            if (!Field<bool>(m, place, u"m_Valid"))
                return;
            Field<bool>(m, place, u"m_Enabled") = true;
            if (const uint8_t now = StateOf(m, place); now == Waits)
                PauseWaiting(m, place, false);
            else if (now != Gone && now != Removed)
                AppearIn(m, state, place, Field<uint8_t>(m, place, u"m_SpawnEvent"), true);
        }
    }

    void EnablePlace(ScriptMachine& m, EngineState& state, ScriptObject& place)
    {
        Enable(m, state, place);
        if (Is(m, place, u"SHGame.SHPickupFactory_Mystery") && Field<bool>(m, place, u"m_Valid")) // 82C3A6F8
            ShowMystery(m, state, place);
    }

    void DisablePlace(ScriptMachine& m, EngineState& state, ScriptObject& place)
    {
        if (Is(m, place, u"SHGame.SHPickupFactory_Mystery") && Field<bool>(m, place, u"m_Valid")) // 82C3A740
            if (ScriptObject*& film = Field<ScriptObject*>(m, place, u"m_MoviePlayer"))
                CloseMovie(m, state, *m.Use(film), true), film = nullptr;
        const uint8_t now = StateOf(m, place);
        if (!Field<bool>(m, place, u"m_Valid"))
            return;
        if (now == Removed)
            return;
        ScriptObject*& pickup = Field<ScriptObject*>(m, place, u"m_Pickup");
        if (now == Shows)
        {
            Hide(m, state, Needed(m.Use(Field<ScriptObject*>(m, place, u"m_Model"))), true);
            if (state.touched)
                EndGlow(m, *state.touched, &place, true);
        }
        else if (now == Lies)
        {
            if (!pickup || IsLeaving(m, *m.Use(pickup))) // 82C36058
                pickup = nullptr, StateOf(m, place) = Gone;
            if (pickup)
                RemoveActor(m, state, *pickup), pickup = nullptr;
        }
        else if (now == Waits)
            PauseWaiting(m, place, true);
        Field<bool>(m, place, u"m_Enabled") = false;
    }

    void LoadPlace(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject& data)
    {
        const uint8_t now = StateOf(m, place) = uint8_t(Field<int32_t>(m, data, u"m_State"));
        Field<bool>(m, place, u"m_Enabled") = Field<bool>(m, data, u"m_Enabled");
        if (now == Waits)
        {
            if (const float time = Field<float>(m, place, u"m_SpawnTime"); time > 0.0f)
                SetTimer(m, place, time, false, m.NameFrom(u"ReSpawnItem"));
            return;
        }
        if (now == Gone || now == 0)
            return;
        StateOf(m, place) = 0;
        AppearIn(m, state, place, Field<uint8_t>(m, place, u"m_SpawnEvent"), true);
        ScriptObject* const pickup = m.Use(Field<ScriptObject*>(m, place, u"m_Pickup"));
        if (!pickup || Field<uint8_t>(m, place, u"m_SpawnType") != 2)
            return;
        PutAt(m, state, *pickup, Field<Vector>(m, data, u"m_PickupLoc")), TurnAtOnce(m, state, *pickup, Field<Rotator>(m, data, u"m_PickupRot"));
        WakeBodies(m, state, Needed(m.Use(Field<ScriptObject*>(m, *pickup, u"CollisionComponent"))), false); // function 452
    }

    ScriptObject* ThingToPickUp(ScriptMachine& m, EngineState& state, ScriptObject& there)
    {
        if (Is(m, there, u"SHGame.SHPickup"))
            return m.Use(Field<ScriptObject*>(m, there, u"m_Item"));
        if (Is(m, there, u"SHGame.SHPickupFactory"))
            return MakeItsThing(m, state, there);
        if (!Is(m, there, u"SHGame.SHPickupStack"))
            return nullptr;
        ScriptObject* const thing = TakeFromStack(m, state, there);
        if (!thing)
            throw ScriptError("a stack that gives nothing");
        Field<int32_t>(m, *m.Use(thing), u"m_Flags") |= 2;
        return thing;
    }

    ScriptObject* ThingFrom(ScriptMachine& m, EngineState& state, ScriptObject& place) { return MakeForLevel(m, state, place); }

    void RegisterPickupPlaces(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHPickupFactory.SpawnItem", [&state](NativeCall& call) { AppearIn(call.machine, state, *call.self, call.Get<uint8_t>(0), call.Get<bool>(1)); }); // 82B85328
        machine.Register(u"SHGame.SHPickupFactory.ReSpawnItem", [&state](NativeCall& call) { AppearIn(call.machine, state, *call.self, Field<uint8_t>(call.machine, *call.self, u"m_SpawnEvent"), true); }); // 82B853E8
        machine.Register(u"SHGame.SHPickupFactory.EnableFactory", [&state](NativeCall& call) { EnablePlace(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHPickupFactory.DisableFactory", [&state](NativeCall& call) { DisablePlace(call.machine, state, *call.self); });
    }
}
