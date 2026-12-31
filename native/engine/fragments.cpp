#include "fragments.h"

#include "character_parts.h"
#include "components.h"
#include "level_steps.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;

    void PutFragmentBack(ScriptMachine& m, EngineState& state, ScriptObject& piece, bool to_stock)
    {
        if (Field<bool>(m, piece, u"bHasBeenRecycled"))
            return;
        Field<bool>(m, piece, u"bHasBeenRecycled") = true, Field<bool>(m, piece, u"bCompositeThatExplodesOnImpact") = false;
        if (!Field<bool>(m, piece, u"bHidden"))
        {
            Field<bool>(m, piece, u"bHidden") = Field<bool>(m, piece, u"bNetDirty") = true;
            MarkActor(m, state, piece, Change::Everything);
        }
        ScriptObject*& bones = Field<ScriptObject*>(m, piece, u"SkinnedComponent");
        if (ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, piece, u"FracturedStaticMeshComponent")))
        {
            if (bool& hidden = Field<bool>(m, *shape, u"HiddenGame"); !hidden)
                hidden = true, MarkComponent(m, state, *shape, Change::Everything); // 8244B990
            if (bones || Field<ScriptObject*>(m, *shape, u"StaticMesh")) // 825BB570, 825B8A68
                throw NotWritten("a piece of something that has shattered");
        }
        SetPhysics(m, state, piece, 0);
        SetCollision(m, state, piece, false, false, false);
        ClearTimer(m, piece, m.NameFrom(u"TryToCleanUp"));
        if (to_stock)
            if (ScriptObject* const stock = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"MyFractureManager")))
                m.Event(*stock, u"ReturnPartActor", &piece);
        bones = nullptr, Field<ScriptObject*>(m, piece, u"BaseFracturedMeshActor") = nullptr;
        const ScriptArray& components = Field<ScriptArray>(m, piece, u"Components");
        for (int32_t i = 0; i < components.count; i++)
            if (As(m, At(components, i), u"Engine.AudioComponent")) // 825BE1AC: all of them stop
                throw NotWritten("the sounds of something that has shattered");
        TakeTime(m, state, piece, true);
    }

    void MakeFragments(ScriptMachine& m, EngineState& state, ScriptObject& stock)
    {
        constexpr float kFar = 249036.796875f; // -32244:20444: where nobody comes
        constexpr float kShare = 1.0f;         // function 888: a setting of the platform, 837C0B08
        const int32_t count = int32_t(std::floor(kShare * float(Field<int32_t>(m, stock, u"FSMPartPoolSize"))));
        ScriptArray &all = Field<ScriptArray>(m, stock, u"PartPool"), &free = Field<ScriptArray>(m, stock, u"FreeParts");
        const ObjectVariable &one = ElementOf(m, stock, u"PartPool"), &other = ElementOf(m, stock, u"FreeParts");
        if (all.count != count)
            ResizeArray(one, all, 0), ResizeArray(one, all, count);
        ScriptObject* const cls = Persons::ClassObject(m, m.Program().Find(u"Engine.FracturedStaticMeshPart"));
        for (int32_t i = 0; i < all.count; i++)
        {
            if (At(all, i))
                continue;
            ScriptObject* const piece = MakeActor(m, state, cls, &stock, {}, { kFar, kFar, kFar }, {}, nullptr, false, nullptr);
            if (!piece)
                continue;
            Field<float>(m, *piece, u"LifeSpan") = 0.0f;
            PutFragmentBack(m, state, *piece, false);
            Field<int32_t>(m, *piece, u"PartPoolIndex") = i;
            reinterpret_cast<ScriptObject**>(all.data)[i] = piece;
            ResizeArray(other, free, free.count + 1);
            reinterpret_cast<int32_t*>(free.data)[free.count - 1] = i;
        }
    }

    // 825BD590: how much each piece of an actor's mesh bears
    void ResetPieceHealth(ScriptMachine& m, ScriptObject& actor)
    {
        ScriptArray& health = Field<ScriptArray>(m, actor, u"ChunkHealth");
        ResizeArray(ElementOf(m, actor, u"ChunkHealth"), health, 0);
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, actor, u"FracturedStaticMeshComponent"));
        if (!shape)
            throw ScriptError("something that breaks without a component"); // lwz r11,472(r31) / lwz r3,504(r11)
        if (ScriptObject* const mesh = Field<ScriptObject*>(m, *shape, u"StaticMesh"); mesh && Is(m, *mesh, u"Engine.FracturedStaticMesh"))
            throw NotWritten("the health of a mesh's pieces");
        // Without a mesh that breaks, there are no pieces: 825B87B8 gives 0 for it.
    }

    void RegisterFragments(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.FracturedStaticMeshActor.ResetVisibility", [](NativeCall& call) { // 825AA490, function 900: 825BCD80
            ScriptMachine& m = call.machine;
            if (Is(m, *call.self, u"Engine.FracturedStaticMeshPart")) // bl 0x825cb8c0 / cmplwi cr6,r3,0 / bne: a single piece shows what it was made for
                return;
            ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *call.self, u"FracturedStaticMeshComponent"));
            if (!shape)
                throw ScriptError("something that breaks without a component");
            ScriptObject* const mesh = Field<ScriptObject*>(m, *shape, u"StaticMesh");
            if ((mesh && Is(m, *mesh, u"Engine.FracturedStaticMesh")) || Field<ScriptArray>(m, *shape, u"VisibleFragments").count)
                throw NotWritten("which pieces of a mesh are seen");
            // Otherwise it has no pieces before and after: 825B8BD0 compares both lists and returns
        });
        machine.Register(u"Engine.FracturedStaticMeshActor.ResetHealth", [](NativeCall& call) { ResetPieceHealth(call.machine, *call.self); }); // 825699F8
        machine.Register(u"Engine.FractureManager.CreateFSMParts", [&state](NativeCall& call) { MakeFragments(call.machine, state, *call.self); });                                // 825AA4B0
        machine.Register(u"Engine.FracturedStaticMeshPart.RecyclePart", [&state](NativeCall& call) { PutFragmentBack(call.machine, state, *call.self, call.Get<bool>(0)); }); // 82569E70
    }
}
