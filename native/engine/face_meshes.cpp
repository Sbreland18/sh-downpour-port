#include "face_meshes.h"

#include "bone_meshes.h"
#include "fields.h"
#include "level_steps.h"
#include "poses.h"
#include "sequences.h"
#include "sounds.h"

#include <algorithm>

namespace Native
{
    namespace
    {
        std::shared_ptr<FaceActor> FaceOf(ScriptMachine& m, EngineState& state, ScriptObject* asset)
        {
            if (!asset || !Field<uint32_t>(m, *asset, u"FaceFXActor"))
                return nullptr;
            const auto it = FacesOf(state).faces.find(asset);
            if (it == FacesOf(state).faces.end())
                throw NotWritten("a face whose file has not been read");
            return it->second;
        }
        FaceSet* SetOf(ScriptMachine& m, EngineState& state, ScriptObject* set)
        {
            if (!set || !Field<uint32_t>(m, *set, u"InternalFaceFXAnimSet"))
                return nullptr;
            const auto it = FacesOf(state).sets.find(set);
            if (it == FacesOf(state).sets.end())
                throw NotWritten("animations of faces whose file has not been read");
            return it->second.get();
        }
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& c) { return Field<ScriptObject*>(m, c, u"SkeletalMesh"); }

        // How far the sound is, or -1 if it does not lead the face
        float Heard(ScriptMachine& m, ScriptObject* sound)
        {
            if (!sound || !Field<ScriptObject*>(m, *sound, u"SoundCue") || Field<float>(m, *sound, u"PlaybackTime") == 0.0f || Field<bool>(m, *sound, u"bFinished"))
                return -1.0f;
            return Field<float>(m, *sound, u"CurrentPitchMultiplier") * Field<float>(m, *sound, u"PlaybackTime");
        }

        void GoOn(ScriptMachine& m, EngineState& state, ScriptObject& c, WornFace& face)
        {
            ScriptObject* const sound = Field<ScriptObject*>(m, c, u"CachedFaceFXAudioComp");
            ScriptObject* const owner = Field<ScriptObject*>(m, c, u"Owner");
            ScriptObject* const world = owner ? Field<ScriptObject*>(m, *owner, u"WorldInfo") : nullptr;
            if (!world)
                throw NotWritten("a face outside the world, which goes by the PC's clock");
            switch (face.Tick(double(Field<float>(m, *world, u"AudioTimeSeconds")), Heard(m, sound)))
            {
            case WornFace::kSoundBegins:
                if (sound && Field<ScriptObject*>(m, *sound, u"SoundCue"))
                {
                    Field<float>(m, *sound, u"SubtitlePriority") = 10000.0f;
                    StartSound(m, state, *sound);
                }
                break;
            case WornFace::kRests:
                if (!sound || Field<bool>(m, *sound, u"bFinished"))
                    StopFace(m, state, c);
                break;
            default: break;
            }
        }

        void FindBones(ScriptMachine& m, const EngineState& state, FaceActor& face, ScriptObject& mesh)
        {
            const auto& bones = SkeletonOf(state, &mesh).bones;
            for (FaceBone& b : face.bones)
            {
                const ScriptName name = m.NameFrom({ b.name.begin(), b.name.end() });
                b.bone = FaceBone::kNone;
                for (size_t i = 0; i < bones.size() && name != ScriptName{}; i++)
                    if (bones[i] == name)
                        b.bone = int32_t(i);
            }
            face.found = true;
        }

        // 82937A80: the mesh's material there, if its values can change. Else the mesh gets one of its own that can.
        ScriptObject* MaterialToChange(ScriptMachine& m, EngineState& state, ScriptObject& c, int32_t i)
        {
            ScriptObject* const now = MaterialOf(m, c, i);
            if (now && Steps::Is(m, *now, u"Engine.MaterialInstanceConstant"))
                return now;
            const ScriptArray& own = Field<ScriptArray>(m, *MeshOf(m, c), u"Materials");
            if (i < 0 || i >= own.count || !reinterpret_cast<ScriptObject**>(own.data)[i] || Field<bool>(m, c, u"bDisableFaceFXMaterialInstanceCreation"))
                return nullptr;
            ScriptObject* const made = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), &c, {}, nullptr);
            if (!made)
                throw ScriptError("a material that cannot be made");
            Field<ScriptObject*>(m, *made, u"Parent") = MaterialOf(m, c, i); // 82424E80
            PaintMesh(m, state, c, i, made);
            return made;
        }

        void ShowNodes(ScriptMachine& m, EngineState& state, ScriptObject& c, const FaceActor& face)
        {
            for (const FaceNode& n : face.nodes)
                if (n.kind == FaceNode::kMaterial)
                {
                    if (n.properties.size() < 2 || n.properties[1].texts.empty())
                        throw ScriptError("a face's node without its material");
                    const std::string& name = n.properties[1].texts[0];
                    if (ScriptObject* const material = MaterialToChange(m, state, c, n.properties[0].number))
                        SetMaterialNumber(m, *material, m.NameFrom({ name.begin(), name.end() }), n.value);
                }
                else if (n.kind == FaceNode::kShape)
                    throw NotWritten("a face that changes the shape of its mesh"); // none in the game
        }

        void TurnBones(ScriptMachine& m, ScriptObject& c, const FaceActor& face)
        {
            const ScriptArray& list = Field<ScriptArray>(m, c, u"LocalAtoms");
            const bool alone = Field<uint8_t>(m, c, u"FaceFXBlendMode") != 1; // 1: on top of what the animations say
            for (const FaceBone& b : face.bones)
            {
                if (b.bone == FaceBone::kNone)
                    continue;
                if (b.bone >= list.count)
                    throw ScriptError("a face for a mesh with other bones");
                BoneAtom& atom = reinterpret_cast<BoneAtom*>(list.data)[b.bone];
                const FacePose now = PoseOfFaceBone(face, b, alone);
                const Quaternion turn{ now.turn.x, -now.turn.y, now.turn.z, now.turn.w }; // the file has the other handedness
                const Vector place{ now.place.x, -now.place.y, now.place.z };
                if (alone)
                {
                    atom = { turn, place, 1.0f };
                    continue;
                }
                const Vector& rest = b.rest.place;
                atom.place = { atom.place.x + (place.x - rest.x), atom.place.y + (place.y - -rest.y), atom.place.z + (place.z - rest.z) };
                const Quaternion& q = b.rest.turn;
                const Quaternion change = Turned(turn, Quaternion{ -q.x, q.y, -q.z, q.w });
                if (change.w * change.w < 1.0f)
                    atom.turn = Turned(change, atom.turn);
            }
        }
    }

    Faces& FacesOf(EngineState& state)
    {
        if (!state.faces)
            state.faces = std::make_shared<Faces>();
        return *state.faces;
    }

    WornFace* FaceOn(EngineState& state, const ScriptObject& mesh)
    {
        auto& worn = FacesOf(state).worn;
        const auto it = worn.find(&mesh);
        return it == worn.end() ? nullptr : &it->second;
    }

    void WearFace(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        ScriptObject* const mesh = MeshOf(m, c);
        const std::shared_ptr<FaceActor> face = mesh ? FaceOf(m, state, Field<ScriptObject*>(m, *mesh, u"FaceFXAsset")) : nullptr;
        if (!face)
            return TakeFaceOff(m, state, c);
        if (WornFace& worn = FacesOf(state).worn[&c]; worn.actor != face)
            worn.Wear(face);
        Field<uint32_t>(m, c, u"FaceFXActorInstance") = 1; // the original's pointer to it
    }

    void TakeFaceOff(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        FacesOf(state).worn.erase(&c);
        Field<uint32_t>(m, c, u"FaceFXActorInstance") = 0;
    }

    void MoveFace(ScriptMachine& m, EngineState& state, ScriptObject& c, bool goes_on)
    {
        WornFace* const worn = FaceOn(state, c);
        if (!worn || !worn->actor || (worn->state == WornFace::kRests && goes_on)) // who only stands still keeps its last look
            return;
        FaceActor& face = *worn->actor;
        if (goes_on && worn->state != WornFace::kRests)
            GoOn(m, state, c, *worn);
        if (!face.found)
            FindBones(m, state, face, *MeshOf(m, c));
        ShowNodes(m, state, c, face);
        TurnBones(m, c, face);
    }

    bool PlayFace(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* set, const std::u16string& animation, const std::u16string& group, ScriptObject* given)
    {
        WornFace* const face = FaceOn(state, c);
        if (!face)
            return false;
        if (ScriptObject* const mesh = MeshOf(m, c); set && mesh)
            if (ScriptObject* const asset = Field<ScriptObject*>(m, *mesh, u"FaceFXAsset"))
                MountFaceSet(m, state, *asset, set);
        if (!face->Play(FaceName(animation), FaceName(group), false))
        {
            StopFace(m, state, c);
            return false;
        }
        if (ScriptObject* const owner = Field<ScriptObject*>(m, c, u"Owner"))
        {
            const FaceAnimation& plays = *face->plays;
            const ScriptObject* const from = face->actor->GroupNamed(face->group)->owner;
            const ScriptFunction* const f = m.FindFunction(*owner, m.NameFrom(u"GetFaceFXAudioComponent"));
            if (!f || !f->result || f->result->element_size != sizeof(ScriptObject*))
                throw ScriptError("a face whose owner has nothing that speaks");
            ScriptObject* sound = nullptr;
            m.Event(*owner, *f, {}, {}, reinterpret_cast<std::byte*>(&sound));
            sound = m.Use(sound);
            Field<ScriptObject*>(m, c, u"CachedFaceFXAudioComp") = sound;
            if (!given && plays.sound != 0xFFFFFFFF && from)
            {
                const ScriptArray& sounds = Field<ScriptArray>(m, const_cast<ScriptObject&>(*from), u"ReferencedSoundCues");
                if (plays.sound < uint32_t(sounds.count))
                    given = m.Use(reinterpret_cast<ScriptObject**>(sounds.data)[plays.sound]);
            }
            if (sound)
            {
                HaltSound(m, state, *sound);
                Field<ScriptObject*>(m, *sound, u"SoundCue") = given;
            }
        }
        return true;
    }

    std::optional<std::u16string> GroupOfFaceSet(ScriptMachine& m, EngineState& state, ScriptObject& set)
    {
        const FaceSet* const animations = SetOf(m, state, &set);
        if (!animations)
            return {};
        return std::u16string(animations->group.name.begin(), animations->group.name.end());
    }

    void ShowFaceAt(ScriptMachine& m, EngineState& state, ScriptObject& c, const std::u16string& animation, const std::u16string& group, float time)
    {
        WornFace* const face = FaceOn(state, c);
        if (!face)
            return;
        Field<int32_t>(m, c, u"bDisableFaceFxTick") = 1;
        face->Show(FaceName(animation), FaceName(group), time);
    }

    void StopFace(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (WornFace* const face = FaceOn(state, c))
        {
            if (ScriptObject* const sound = Field<ScriptObject*>(m, c, u"CachedFaceFXAudioComp"))
            {
                HaltSound(m, state, *sound);
                Field<ScriptObject*>(m, *sound, u"SoundCue") = nullptr;
                Field<ScriptObject*>(m, c, u"CachedFaceFXAudioComp") = nullptr;
            }
            face->Stop();
        }
        Field<int32_t>(m, c, u"bDisableFaceFxTick") = 0;
    }

    // The original also notes who has which set, for when one of them is removed from memory; and in the editor in MountedFaceFXAnimSets.
    void MountFaceSet(ScriptMachine& m, EngineState& state, ScriptObject& asset, ScriptObject* set)
    {
        const std::shared_ptr<FaceActor> face = FaceOf(m, state, &asset);
        const FaceSet* const animations = SetOf(m, state, set);
        if (face && animations && !face->GroupNamed(animations->group.name))
            face->mounted.push_back(animations->group);
    }

    void TakeFaceSetAway(ScriptMachine& m, EngineState& state, ScriptObject& asset, ScriptObject* set)
    {
        const std::shared_ptr<FaceActor> face = FaceOf(m, state, &asset);
        const FaceSet* const animations = SetOf(m, state, set);
        if (!face || !animations)
            return;
        const std::string& name = animations->group.name;
        const auto it = std::find_if(face->mounted.begin(), face->mounted.end(), [&](const FaceGroup& g) { return g.name == name; });
        if (it == face->mounted.end())
            return;
        for (auto& [mesh, worn] : FacesOf(state).worn)
            if (worn.actor == face && worn.state != WornFace::kRests && worn.group == name)
                worn.Stop();
        face->mounted.erase(it);
    }

    void RegisterFaces(ScriptMachine& machine, EngineState& state)
    {
        // What a node is called whom a script calls so, if programs may lead it. 82937C78
        const auto led = [&state](NativeCall& call) -> const std::string* {
            const ScriptName name = call.machine.NameFrom(call.Get<std::u16string>(0));
            for (const auto& [known, node] : FacesOf(state).registers)
                if (known == name)
                    return &node;
            return nullptr;
        };
        const auto way = [](uint8_t how) { return how == 1 ? FaceRegister::kMultiply : how == 2 ? FaceRegister::kReplace : FaceRegister::kAdd; };
        machine.Register(u"Engine.SkeletalMeshComponent.PlayFaceFXAnim", [&state](NativeCall& call) {
            call.Return(PlayFace(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<std::u16string>(1), call.Get<std::u16string>(2), call.Get<ScriptObject*>(3)));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.StopFaceFXAnim", [&state](NativeCall& call) { StopFace(call.machine, state, *call.self); });
        machine.Register(u"Engine.SkeletalMeshComponent.IsPlayingFaceFXAnim", [&state](NativeCall& call) {
            const WornFace* const face = FaceOn(state, *call.self);
            call.Return(face && face->state != WornFace::kRests);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.DeclareFaceFXRegister", [&state, led](NativeCall& call) { // 82937CE8
            if (led(call))
                return;
            const ScriptName name = call.machine.NameFrom(call.Get<std::u16string>(0));
            FacesOf(state).registers.emplace_back(name, FaceName(call.machine.World().Names().Text(name)));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.GetFaceFXRegister", [&state, led](NativeCall& call) {
            const WornFace* const face = FaceOn(state, *call.self);
            const std::string* const node = face ? led(call) : nullptr;
            call.Return(node ? face->Answer(*node) : 0.0f);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.SetFaceFXRegister", [&state, led, way](NativeCall& call) {
            WornFace* const face = FaceOn(state, *call.self);
            if (const std::string* const node = face ? led(call) : nullptr)
                face->Ask(*node, call.Get<float>(1), call.Get<float>(3), 0, 0, way(call.Get<uint8_t>(2)), FaceRegister::kNothingNext);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.SetFaceFXRegisterEx", [&state, led, way](NativeCall& call) {
            WornFace* const face = FaceOn(state, *call.self);
            if (const std::string* const node = face ? led(call) : nullptr)
                face->Ask(*node, call.Get<float>(2), call.Get<float>(3), call.Get<float>(4), call.Get<float>(5), way(call.Get<uint8_t>(1)), way(call.Get<uint8_t>(1)));
        });
        machine.Register(u"Engine.FaceFXAsset.MountFaceFXAnimSet", [&state](NativeCall& call) { MountFaceSet(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); });
        machine.Register(u"Engine.FaceFXAsset.UnmountFaceFXAnimSet", [&state](NativeCall& call) { TakeFaceSetAway(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); });
    }
}
