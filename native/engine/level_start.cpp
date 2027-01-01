#include "level_start.h"

#include "byte_reader.h"
#include "engine_start.h"
#include "fields.h"
#include "films.h"
#include "interface_films.h"
#include "light_environments.h"
#include "pickups.h"
#include "puzzles.h"
#include "things_loaded.h"

#include <algorithm>
#include <array>
#include <bit>
#include <vector>

namespace Native
{
    namespace
    {
        bool Is(ScriptMachine& m, const ScriptObject& o, const KnownWord& cls)
        {
            const DefinitionId id = m.Program().Find(cls);
            return id && m.Use(const_cast<ScriptObject*>(&o))->type && m.Program().IsA(o.type->id, id);
        }

        ScriptObject*& At(const ScriptArray& list, int32_t i) { return reinterpret_cast<ScriptObject**>(list.data)[i]; }
        bool Has(const ScriptArray& list, const ScriptObject* o)
        {
            for (int32_t i = 0; i < list.count; i++)
                if (At(list, i) == o)
                    return true;
            return false;
        }
        void Add(const ObjectVariable& element, ScriptArray& list, ScriptObject* o)
        {
            InsertInArray(element, list, list.count, 1);
            At(list, list.count - 1) = o;
        }
        void Add(ScriptMachine& m, ScriptObject& to, const char16_t* list, ScriptObject* o) { Add(ElementOf(m, to, list), Field<ScriptArray>(m, to, list), o); }
        void Clear(ScriptMachine& m, ScriptObject& of, const char16_t* list) { ResizeArray(ElementOf(m, of, list), Field<ScriptArray>(m, of, list), 0); }

        ScriptObject* ParentSequence(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"ParentSequence"); }

        // 824A4F80
        void ActorLoaded(ScriptMachine& m, ScriptObject& actor)
        {
            ScriptArray& attached = Field<ScriptArray>(m, actor, u"Attached");
            for (int32_t i = 0; i < attached.count; i++)
                if (ScriptObject* o = At(attached, i); !o || Field<ScriptObject*>(m, *o, u"Base") != &actor || Field<bool>(m, *o, u"bDeleteMe"))
                    RemoveFromArray(ElementOf(m, actor, u"Attached"), attached, i--, 1);
            if (ScriptObject* owner = Field<ScriptObject*>(m, actor, u"Owner"))
                Add(m, *owner, u"Children", &actor);
            NameCollisionType(m, actor);
        }

        // 82746FD8, 8260DDA8: after its variables, a collection stores where each of its components is. They become its components.
        void CollectionLoaded(ScriptMachine& m, ScriptObject& actor, const char16_t* list, const char16_t* place)
        {
            if (!actor.stored || m.World().IsClassDefault(actor))
                return;
            const Package& package = m.Program().PackageAt(actor.stored.package);
            const auto data = package.Data(package.Exports()[size_t(actor.stored.object) - 1]);
            ByteReader in(data, data.size() - actor.engine_data);
            const ScriptArray& own = Field<ScriptArray>(m, actor, list);
            for (int32_t i = 0; i < own.count; i++)
            {
                Matrix at;
                for (auto& row : at.m)
                    for (float& v : row)
                        v = std::bit_cast<float>(in.U32());
                ScriptObject* const c = m.Use(At(own, i));
                if (c && Is(m, *c, u"Engine.LightComponent"))
                    PlaceLight(m, *c, at); // function 288, of which 823F9D98 keeps it turned the other way round
                else if (c && c->type->by_name.contains({ m.World().Names().Index(place), 0 }))
                    Field<Matrix>(m, *c, place) = at;
            }
            ScriptArray& all = Field<ScriptArray>(m, actor, u"Components");
            const ObjectVariable& element = ElementOf(m, actor, u"Components");
            ResizeArray(element, all, own.count);
            for (int32_t i = 0; i < own.count; i++)
                At(all, i) = At(own, i);
            Clear(m, actor, list);
        }

        // 8244B1A0
        void PrimitiveLoaded(ScriptMachine& m, ScriptObject& c, EngineState* state)
        {
            const bool precomputed = Field<bool>(m, c, u"bUsePrecomputedShadows");
            if (ScriptObject* light = Field<ScriptObject*>(m, c, u"LightEnvironment"); precomputed && light && Field<bool>(m, *light, u"bEnabled"))
            {
                if (state)
                    SwitchLight(m, *state, *light, false);
                else // nothing is attached yet
                    Field<bool>(m, *light, u"bEnabled") = false;
            }
            // A mesh that only has unlit materials takes no light (82745250); which those are, only the renderer knows so far.
            if (!precomputed)
            {
                const Members channels = Inside(m, c, u"LightingChannels");
                for (const char16_t* channel : { u"BSP", u"Static", u"CompositeDynamic" })
                    channels.Get<bool>(channel) = false;
            }
            const float distance = Field<float>(m, c, u"MaxDrawDistance");
            if (float& cached = Field<float>(m, c, u"CachedMaxDrawDistance"); distance > 0.0f)
                cached = cached == 0.0f || !(distance - cached >= 0.0f) ? distance : cached;
        }

        // 826D4E18 and what its classes add
        void SequenceObjectLoaded(ScriptMachine& m, ScriptObject& o)
        {
            if (ScriptObject*& parent = Field<ScriptObject*>(m, o, u"ParentSequence"); !parent)
                if (ScriptObject* outer = Field<ScriptObject*>(m, o, u"Outer"); outer && Is(m, *outer, u"Engine.Sequence"))
                    parent = outer;
            Field<std::u16string>(m, o, u"ObjComment").clear();
            if (Is(m, o, u"Engine.SeqVar_Named") || Is(m, o, u"Engine.SeqVar_External")) // 826DD2F8: the colour of what they stand for
            {
                if (ScriptObject* cls = Field<ScriptObject*>(m, o, u"ExpectedType"))
                    Field<uint32_t>(m, o, u"ObjColor") = Field<uint32_t>(m, *m.DefaultObject(cls), u"ObjColor");
            }
            else if (Is(m, o, u"Engine.SeqAct_Delay")) // 826E07A8: a duration that was changed only as default
            {
                ScriptObject* from = const_cast<ScriptObject*>(o.object_template);
                if (from && !Is(m, *from, u"Engine.SeqAct_Delay"))
                    from = nullptr; // only the pattern of all: as if it had been made after a pattern without any duration
                if (const float now = Field<float>(m, o, u"DefaultDuration"); now != (from ? Field<float>(m, *from, u"DefaultDuration") : 0.0f) &&
                                                                              Field<float>(m, o, u"Duration") == (from ? Field<float>(m, *from, u"Duration") : 0.0f))
                    Field<float>(m, o, u"Duration") = now;
            }
            else if (Is(m, o, u"Engine.Sequence")) // 826D4EE0
            {
                ScriptArray& inside = Field<ScriptArray>(m, o, u"SequenceObjects");
                for (int32_t i = inside.count - 1; i >= 0; i--)
                    if (!At(inside, i))
                        RemoveFromArray(ElementOf(m, o, u"SequenceObjects"), inside, i, 1);
            }
        }

        // One link from an operation to its variables, while its list may move.
        struct Link
        {
            ScriptArray& variables;
            const ObjectVariable& element;
            void AddOnce(ScriptObject* o) const
            {
                if (!Has(variables, o))
                    Add(element, variables, o);
            }
        };
        Link LinkOf(ScriptMachine& m, ScriptObject& op, int32_t i)
        {
            const Members link = InList(m, op, u"VariableLinks", Field<ScriptArray>(m, op, u"VariableLinks"), i);
            return { link.Get<ScriptArray>(u"LinkedVariables"), *link.Type().by_name.at({ m.World().Names().Index(u"LinkedVariables"), 0 })->element };
        }

        // 826D4B30: what the graph around this one has linked to the external variable.
        void ResolveExternal(ScriptMachine& m, const Link& to, ScriptObject& external, int depth = 0)
        {
            ScriptObject* graph = ParentSequence(m, external);
            if (!graph)
                return;
            if (depth > 100)
                throw ScriptError("external variables that stand for each other");
            const ScriptArray& links = Field<ScriptArray>(m, *graph, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
            {
                if (InList(m, *graph, u"VariableLinks", links, i).Get<ScriptName>(u"LinkVar") != Field<ScriptName>(m, external, u"Name"))
                    continue;
                const ScriptArray& variables = LinkOf(m, *graph, i).variables;
                for (int32_t k = 0; k < variables.count; k++)
                    if (ScriptObject* v = At(variables, k); v && Is(m, *v, u"Engine.SeqVar_External"))
                        ResolveExternal(m, to, *v, depth + 1);
                    else if (v)
                        to.AddOnce(v);
            }
        }

        // 826D4C88: the first variable of that name, in the same graph or the nearest one around it.
        void ResolveNamed(ScriptMachine& m, const Link& to, ScriptObject& named)
        {
            const ScriptName wanted = Field<ScriptName>(m, named, u"FindVarName");
            if (!Field<ScriptObject*>(m, named, u"ExpectedType") || wanted == ScriptName{})
                return;
            for (ScriptObject* graph = ParentSequence(m, named); graph; graph = ParentSequence(m, *graph))
            {
                const ScriptArray& inside = Field<ScriptArray>(m, *graph, u"SequenceObjects");
                for (int32_t i = 0; i < inside.count; i++)
                    if (ScriptObject* v = At(inside, i); v && Is(m, *v, u"Engine.SequenceVariable") && Field<ScriptName>(m, *v, u"VarName") == wanted)
                        return Is(m, *v, u"Engine.SeqVar_External") ? ResolveExternal(m, to, *v) : to.AddOnce(v);
            }
        }

        // Function 444 of an event: 826D8B38
        void RegisterWithOwner(ScriptMachine& m, ScriptObject& event)
        {
            if (ScriptObject* owner = Field<ScriptObject*>(m, event, u"Originator"); owner && !m.Use(owner)->pending_kill && !Field<bool>(m, *owner, u"bDeleteMe") &&
                                                                                     !Has(Field<ScriptArray>(m, *owner, u"GeneratedEvents"), &event))
                Add(m, *owner, u"GeneratedEvents", &event);
            m.Event(event, u"RegisterEvent");
            Field<bool>(m, event, u"bRegistered") = true;
        }

        // Function 360
        void Prepare(ScriptMachine& m, EngineState* state, ScriptObject& o)
        {
            if (Is(m, o, u"Engine.SeqAct_Interp")) // 825D3308
            {
                if (state)
                    Steps::ResumeFilm(m, *state, o);
                else if (Field<bool>(m, o, u"bIsPlaying"))
                    throw NotWritten("a film that already runs when its level begins, without a world");
            }
            else if (Is(m, o, u"SHGame.SeqAct_AIPawnFactory")) // 82C72470
            {
                if (state)
                    KeepInSaves(m, *state, o, u"SHGame.AIPawnFactorySaveData");
            }
            else if (Is(m, o, u"OurGameOnlineSubsystem.SeqAct_OurAchievementUnlock")) // 82A51A70
                Field<uint32_t>(m, o, u"ObjColor") = Field<uint32_t>(m, o, Field<ScriptObject*>(m, o, u"Achievement") ? u"ValidColor" : u"InvalidColor");
        }

        void StartOne(ScriptMachine& m, EngineState* state, ScriptObject& graph)
        {
            Clear(m, graph, u"NestedSequences");
            ScriptArray& inside = Field<ScriptArray>(m, graph, u"SequenceObjects");
            std::vector<ScriptObject*> stand_ins; // variables that stand for others
            for (int32_t i = 0; i < inside.count; i++)
            {
                ScriptObject* o = At(inside, i);
                if (!o)
                {
                    RemoveFromArray(ElementOf(m, graph, u"SequenceObjects"), inside, i--, 1);
                    continue;
                }
                Prepare(m, state, *o);
                if (Is(m, *o, u"Engine.SequenceEvent"))
                    RegisterWithOwner(m, *o);
                else if (Is(m, *o, u"Engine.SeqVar_External") || Is(m, *o, u"Engine.SeqVar_Named"))
                    stand_ins.push_back(o);
                else if (Is(m, *o, u"Engine.Sequence") && !Has(Field<ScriptArray>(m, graph, u"NestedSequences"), o))
                    Add(m, graph, u"NestedSequences", o);
                if (!Is(m, *o, u"Engine.SequenceOp"))
                    continue;
                ScriptArray& links = Field<ScriptArray>(m, *o, u"VariableLinks");
                for (int32_t k = 0; k < links.count; k++)
                {
                    const ScriptArray& variables = LinkOf(m, *o, k).variables;
                    bool any = false;
                    for (int32_t n = 0; n < variables.count; n++)
                        any |= At(variables, n) != nullptr;
                    if (!any)
                        RemoveFromArray(ElementOf(m, *o, u"VariableLinks"), links, k--, 1);
                }
            }
            for (int32_t i = 0; !stand_ins.empty() && i < inside.count; i++)
            {
                ScriptObject* o = At(inside, i);
                if (!o || !Is(m, *o, u"Engine.SequenceOp"))
                    continue;
                for (ScriptObject* v : stand_ins)
                    for (int32_t k = 0; k < Field<ScriptArray>(m, *o, u"VariableLinks").count; k++)
                    {
                        const Link link = LinkOf(m, *o, k);
                        for (int32_t n = 0; n < link.variables.count; n++)
                            if (At(link.variables, n) == v)
                            {
                                RemoveFromArray(link.element, link.variables, n, 1);
                                if (Is(m, *v, u"Engine.SeqVar_External"))
                                    ResolveExternal(m, link, *v);
                                else
                                    ResolveNamed(m, link, *v);
                                break;
                            }
                    }
            }
        }

        void Start(ScriptMachine& m, EngineState* state, ScriptObject& graph, int depth)
        {
            if (depth > 100)
                throw ScriptError("event graphs inside each other without an end");
            StartOne(m, state, graph);
            const ScriptArray& nested = Field<ScriptArray>(m, graph, u"NestedSequences");
            for (int32_t i = 0; i < nested.count; i++)
                Start(m, state, *At(nested, i), depth + 1);
            if (state)
                Steps::GraphBegins(m, *state, graph);
        }
    }

    void AfterLoading(ScriptMachine& m, ScriptObject& o, EngineState* state)
    {
        if (Is(m, o, u"Engine.SequenceObject"))
        {
            SequenceObjectLoaded(m, o);
            if (state && Is(m, o, u"SHGame.SeqAct_Puzzle"))
                PuzzleLoaded(m, *state, o);
        }
        else if (Is(m, o, u"Engine.PrimitiveComponent"))
            PrimitiveLoaded(m, o, state);
        else if (state && Is(m, o, u"Engine.TextureRenderTarget2D")) // 82499110: never larger than the screen
        {
            const std::array<float, 2> screen = FilmsOf(*state).screen.value_or(std::array{ 1280.0f, 720.0f });
            int32_t &width = Field<int32_t>(m, o, u"SizeX"), &height = Field<int32_t>(m, o, u"SizeY");
            width = std::min(width, int32_t(screen[0])), height = std::min(height, int32_t(screen[1]));
        }
        else if (state && Is(m, o, u"Engine.SkeletalMesh")) // 8271AE18
        {
            const uint64_t number = state->bone_meshes_loaded++;
            const Members id = Inside(m, o, u"SkelMeshRUID");
            id.Get<int32_t>(u"A") = int32_t(uint32_t(number >> 32)), id.Get<int32_t>(u"B") = int32_t(uint32_t(number));
        }
        else if (Is(m, o, u"Engine.Actor"))
        {
            if (Is(m, o, u"Engine.StaticMeshCollectionActor"))
                CollectionLoaded(m, o, u"StaticMeshComponents", u"CachedParentToWorld");
            else if (Is(m, o, u"Engine.StaticLightCollectionActor"))
                CollectionLoaded(m, o, u"LightComponents", u"CachedParentToWorld");
            ActorLoaded(m, o);
            if (state && Is(m, o, u"SHGame.LocalizationResourceReferencer"))
                LoadTextsOf(m, *state, o);
        }
        ThingLoaded(m, o, state);
    }

    void JoinSequence(ScriptMachine& m, ScriptObject& sequence, ScriptObject& around)
    {
        for (const char16_t* list : { u"SequenceObjects", u"NestedSequences" })
            if (!Has(Field<ScriptArray>(m, around, list), &sequence)) // 82581108
                Add(m, around, list, &sequence);
        Field<ScriptObject*>(m, sequence, u"ParentSequence") = &around;
    }

    bool Streams(ScriptMachine& m, ScriptObject& world_info, std::u16string_view package)
    {
        const ScriptArray& levels = Field<ScriptArray>(m, world_info, u"StreamingLevels");
        const ScriptName name{ m.World().Names().Index(std::u16string(package)), 0 };
        for (int32_t i = 0; i < levels.count; i++)
            if (ScriptObject* level = At(levels, i); level && Field<ScriptName>(m, *level, u"PackageName") == name)
                return true;
        return false;
    }

    void StartSequence(ScriptMachine& m, ScriptObject& sequence, EngineState* state) { Start(m, state, sequence, 0); }
}
