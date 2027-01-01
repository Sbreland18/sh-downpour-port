#include "begin_play.h"
#include "character_parts.h"
#include "components.h"
#include "game_turn.h"
#include "level_steps.h"
#include "pickups.h"
#include "pushed_things.h"
#include "radios.h"
#include "sequences.h"
#include "smashed_things.h"
#include "text.h"
#include "ultraviolet.h"

namespace Native
{
    namespace
    {
        using Steps::Is;

        // 82ACE310, 82B2CAD0, 82B39148: into one of the lists of SHGame.ActorLists, which is looked through at once
        void Enlist(ScriptMachine& m, EngineState& state, const char16_t* list, ScriptObject& entity)
        {
            if (!state.entities)
                return;
            Steps::AppendNew(m, *state.entities, list, &entity);
            Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f;
        }
        // 82B18558, 82B2CB58, 82B391A8: out of it; the last takes its place
        void Dismiss(ScriptMachine& m, EngineState& state, const char16_t* list, ScriptObject& entity)
        {
            if (!state.entities)
                return;
            ScriptArray& all = Field<ScriptArray>(m, *state.entities, list);
            bool found = false;
            for (int32_t i = 0; i < all.count; i++)
                if (Steps::At(all, i) == &entity)
                {
                    reinterpret_cast<ScriptObject**>(all.data)[i--] = Steps::At(all, all.count - 1);
                    RemoveFromArray(ElementOf(m, *state.entities, list), all, all.count - 1, 1);
                    found = true;
                }
            if (found)
                Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f;
        }

        // 82B1EDD0: the meshes around which a place for actions shows effects
        std::vector<ScriptObject*> MeshesFor(ScriptMachine& m, ScriptObject& place)
        {
            std::vector<ScriptObject*> meshes;
            const ScriptArray& actors = Field<ScriptArray>(m, place, u"m_Act4Effects");
            for (int32_t i = actors.count; i-- > 0;)
                if (ScriptObject* actor = Steps::At(actors, i))
                {
                    const ScriptArray& parts = Field<ScriptArray>(m, *actor, u"Components");
                    for (int32_t k = parts.count; k-- > 0;)
                        if (ScriptObject* const mesh = Steps::As(m, Steps::At(parts, k), u"Engine.MeshComponent"))
                            meshes.push_back(mesh);
                }
            return meshes;
        }

        // Function 932: whether it is on now
        bool TurnOn(ScriptMachine& m, EngineState& state, ScriptObject& e)
        {
            if (Is(m, e, u"SHGame.ActionPoint2")) // 82B1C750
            {
                if (!Field<bool>(m, e, u"m_Valid"))
                    return false;
                if (const std::vector<ScriptObject*> meshes = MeshesFor(m, e); !meshes.empty())
                {
                    if (!state.touched)
                        throw ScriptError("something that glows without what makes it glow");
                    MayGlow(m, state, *state.touched, e, meshes);
                    Field<bool>(m, e, u"m_Reg4Effects") = true;
                }
            }
            else if (Is(m, e, u"SHGame.EdgeActor_Fall")) // 82B2D760
            {
                if (Field<ScriptArray>(m, e, u"m_Volumes").count < 1)
                    return false;
            }
            else if (Is(m, e, u"SHGame.PushableObject")) // 82B30E90
            {
                if (Field<ScriptArray>(m, e, u"m_EntryPoints").count == 0)
                    return false;
            }
            else if (Is(m, e, u"SHGame.HiddenSoundObject")) // 82B2CAD0
            {
                const bool valid = Field<bool>(m, e, u"m_Valid");
                if (valid)
                    Enlist(m, state, u"m_HiddenSounds", e);
                return valid;
            }
            else if (Is(m, e, u"SHGame.WalkieTalkieTarget")) // 82B39148
            {
                Enlist(m, state, u"m_WTTargets", e);
                return true;
            }
            else if (Is(m, e, u"SHGame.ObjectCaster")) // 82B2CF38
                return Field<bool>(m, e, u"m_Valid");
            else if (Is(m, e, u"SHGame.Radio")) // 82B2F258
            {
                TurnRadioOn(m, state, e);
                return Field<bool>(m, e, u"bIsTurnedOn");
            }
            else if (!Is(m, e, u"SHGame.SHMapEntity") && !Is(m, e, u"SHGame.SmashableActor"))
                return true; // 82A84CA8
            Enlist(m, state, u"m_Interactions", e);
            return true;
        }

        // Function 936: whether it is off now, which it always is but for a radio
        void TurnOff(ScriptMachine& m, EngineState& state, ScriptObject& e)
        {
            if (Is(m, e, u"SHGame.ActionPoint2")) // 82B1C820
            {
                if (bool& glows = Field<bool>(m, e, u"m_Reg4Effects"); glows)
                {
                    NeverGlow(m, state, state.touched ? *state.touched : throw ScriptError("something that glows without what makes it glow"), e);
                    glows = false;
                }
                Dismiss(m, state, u"m_Interactions", e);
            }
            else if (Is(m, e, u"SHGame.EdgeActor_Fall")) // 82B2D7E8
            {
                if (Field<ScriptArray>(m, e, u"m_Volumes").count > 0)
                    Dismiss(m, state, u"m_Interactions", e);
            }
            else if (Is(m, e, u"SHGame.PushableObject")) // 82B30F18: at its next tick
                Field<bool>(m, e, u"m_WasDisabled") = true;
            else if (Is(m, e, u"SHGame.HiddenSoundObject")) // 82B2CB58
            {
                if (Field<bool>(m, e, u"m_Valid"))
                    Dismiss(m, state, u"m_HiddenSounds", e);
            }
            else if (Is(m, e, u"SHGame.WalkieTalkieTarget")) // 82B391A8
                Dismiss(m, state, u"m_WTTargets", e);
            else if (Is(m, e, u"SHGame.ObjectCaster")) // 82B2CF48
                Field<float>(m, e, u"m_TimeToCast") = -1.0f;
            else if (Is(m, e, u"SHGame.Radio")) // 82B2F298
                TurnRadioOff(m, state, e);
            else if (Is(m, e, u"SHGame.SHMapEntity") || Is(m, e, u"SHGame.SmashableActor")) // 82B18558
                Dismiss(m, state, u"m_Interactions", e);
        }

        // 82B6A4E8: whether two notes about a sound that is played in the level are about the same one
        bool SameSound(const Members& a, const Members& b)
        {
            const auto text = [](const Members& of, const char16_t* name) { return Folded(of.Get<std::u16string>(name)); };
            return a.Get<uint8_t>(u"PlaySoundType") == b.Get<uint8_t>(u"PlaySoundType") && text(a, u"TheSoundCue") == text(b, u"TheSoundCue") && text(a, u"TheActor") == text(b, u"TheActor");
        }
        // 82B8F038, 82B8F190: the sounds that a saved game has to start again
        void NoteSound(NativeCall& call, bool plays)
        {
            constexpr const char16_t* kList = u"AmbientSoundInfo";
            ScriptMachine& m = call.machine;
            ScriptArray& all = Field<ScriptArray>(m, *call.self, kList);
            const ObjectVariable& element = ElementOf(m, *call.self, kList);
            std::byte* const given = call.Place(0);
            const Members sound(m, *element.structure, given);
            int32_t i = 0;
            while (i < all.count && !SameSound(InList(m, *call.self, kList, all, i), sound))
                i++;
            if (plays && i == all.count)
            {
                InsertInArray(element, all, i, 1);
                CopyValue(element, all.data + size_t(i) * element.element_size, given);
            }
            else if (!plays && i < all.count)
                RemoveFromArray(element, all, i, 1);
        }
    }

    void EnterInteractions(ScriptMachine& m, EngineState& state, ScriptObject& entity) { Enlist(m, state, u"m_Interactions", entity); }
    void SwitchTrigger(ScriptMachine& m, EngineState& state, ScriptObject& area, bool on)
    {
        Field<bool>(m, area, u"m_Enabled") = on;
        SetCollision(m, state, area, on, Field<bool>(m, area, u"bBlockActors"), false);
        if (Field<bool>(m, area, u"m_OfferUse"))
            on ? Enlist(m, state, u"m_Interactions", area) : Dismiss(m, state, u"m_Interactions", area);
    }
    void LeaveInteractions(ScriptMachine& m, EngineState& state, ScriptObject& entity) { Dismiss(m, state, u"m_Interactions", entity); }
    void EnableEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity)
    {
        if (!Field<bool>(m, entity, u"m_IsEnabled"))
            Field<bool>(m, entity, u"m_IsEnabled") = TurnOn(m, state, entity);
    }
    void DisableEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity)
    {
        if (!Field<bool>(m, entity, u"m_IsEnabled"))
            return;
        TurnOff(m, state, entity);
        Field<bool>(m, entity, u"m_IsEnabled") = false;
    }

    void LeaveEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity)
    {
        bool& begun = Field<bool>(m, entity, u"m_IsInited");
        if (!begun)
            return;
        const auto is = [&](const char16_t* cls) { return Is(m, entity, cls); };
        if (is(u"SHGame.ObjectCaster")) // 82B2CE80
            throw NotWritten("something that throws things and leaves the level");
        for (const auto& [cls, data] : { std::pair{ u"SHGame.ActionPoint2", u"SHGame.ActionPoint2SaveData" }, { u"SHGame.ActionPoint", u"SHGame.ActionPointSaveData" }, // 82B1C680, 82B19808
                                         { u"SHGame.Door", u"SHGame.DoorSaveData" }, { u"SHGame.PushableObject", u"SHGame.PushableObjectSaveData" },                     // 82B28B28, 82B30018
                                         { u"SHGame.BreakableGlass", u"SHGame.BreakableGlassSaveData" }, { u"SHGame.SmashableActor", u"SHGame.SmashableActorSaveData" }, // 82B2F5E8, 82B18178
                                         { u"SHGame.Radio", u"SHGame.RadioSaveData" }, { u"SHGame.WalkieTalkieTarget", u"SHGame.EntityBaseSaveData" } })                 // 82B2F1F8, 82B390E8
            if (is(cls) && state.saves)
                RemoveFromSaves(m, *m.Use(state.saves), &entity, Persons::ClassObject(m, m.Program().Find(data)));
        if (is(u"SHGame.ActionPoint2") || is(u"SHGame.Door"))
            Dismiss(m, state, u"m_Interactions", entity);
        else if (is(u"SHGame.PushableObject") || is(u"SHGame.SmashableActor") || is(u"SHGame.EdgeActor_Fall")) // 82B2D720
            TurnOff(m, state, entity);
        begun = false; // 82B2C478
    }

    void RegisterEntities(ScriptMachine& machine, EngineState& state)
    {
        const auto material = [](NativeCall& call) {
            const ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, u"MaterialsToModify");
            const int32_t i = call.Get<int32_t>(0);
            return i >= 0 && i < all.count ? Steps::At(all, i) : throw ScriptError("a material that a volume does not have");
        };
        machine.Register(u"SHGame.SHMaterialModifyingVolume.GetMaterial", [material](NativeCall& call) { call.Return(material(call)); });                                                              // 8256CE40
        machine.Register(u"SHGame.SHMaterialModifyingVolume.GetMaterialsNum", [](NativeCall& call) { call.Return(Field<ScriptArray>(call.machine, *call.self, u"MaterialsToModify").count); });          // 82B8ECF0
        machine.Register(u"SHGame.SHUVMaterialModifyingVolume.GetMaterialInstance", [material](NativeCall& call) { call.Return(Steps::As(call.machine, material(call), u"Engine.MaterialInstanceConstant")); }); // 82B8EBD8
        machine.Register(u"SHGame.SHUVMaterialModifyingVolume.SetUVLightIntensity", [](NativeCall& call) { LightMaterials(call.machine, *call.self, call.Get<float>(0)); });                              // 82B8EC58
        machine.Register(u"SHGame.SmashableActor.ApplyDamage", [&state](NativeCall& call) { Smash(call.machine, state, *call.self, call.Get<int32_t>(0), call.Get<ScriptObject*>(3)); }); // 82B81AC0
        machine.Register(u"SHGame.SmashableActor.ShowDestroyedModel", [&state](NativeCall& call) { ShowSmashed(call.machine, state, *call.self); }); // 82B81C28
        machine.Register(u"SHGame.BreakableGlass.ApplyDamage", [&state](NativeCall& call) { StrikeGlass(call.machine, state, *call.self, call.Get<int32_t>(0)); }); // 82B8EFA8
        machine.Register(u"SHGame.EntityBase.EnableEntity", [&state](NativeCall& call) { EnableEntity(call.machine, state, *call.self); });   // 82B82350
        machine.Register(u"SHGame.EntityBase.DisableEntity", [&state](NativeCall& call) { DisableEntity(call.machine, state, *call.self); }); // 82B823B0
        machine.Register(u"SHGame.SHGameInfo.RegisterAmbientSound", [](NativeCall& call) { NoteSound(call, true); });    // 82B8F038
        machine.Register(u"SHGame.SHGameInfo.UnregisterAmbientSound", [](NativeCall& call) { NoteSound(call, false); }); // 82B8F190
        machine.Register(u"Engine.HeightFogComponent.SetEnabled", [&state](NativeCall& call) { // 825A5F48
            bool& on = Field<bool>(call.machine, *call.self, u"bEnabled");
            if (const bool wanted = call.Get<bool>(0); on != wanted)
            {
                on = wanted;
                MarkComponent(call.machine, state, *call.self, Change::Everything);
            }
        });
    }
}
