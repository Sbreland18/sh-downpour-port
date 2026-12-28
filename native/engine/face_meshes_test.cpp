// Somebody whose face moves, with people and things made here (no game data): how it goes with the sound, what it turns and paints, and what scripts can ask for.

#include "character_states_people.h"

#include "bone_meshes.h"
#include "face_files.h"
#include "face_meshes.h"
#include "sounds.h"

namespace
{
    using namespace Native::Persons;
    struct FaceTests : People
    {
        using People::People;

        // A head with a jaw and an eye. "open" turns the jaw, "red" is a number of the first material.
        struct Head
        {
            EngineState state;
            ScriptObject *info = nullptr, *person = nullptr, *mesh = nullptr, *skin = nullptr, *asset = nullptr, *set = nullptr, *voice = nullptr, *material = nullptr, *words = nullptr, *cry = nullptr;
            std::shared_ptr<FaceActor> face;
        };
        ScriptObject* speaker = nullptr; // whose voice everybody has
        static constexpr float kHalf = 0.70710678f;

        static FaceNode node(const char* called)
        {
            FaceNode n;
            n.name = called, n.least = -10, n.most = 10, n.one_over_least = -0.1f, n.one_over_most = 0.1f;
            return n;
        }
        static FaceAnimation line(const char* called, float begins, float ends, uint32_t sound)
        {
            FaceAnimation a;
            a.name = called, a.begins = begins, a.ends = ends, a.sound = sound, a.curves.resize(1);
            a.curves[0].name = "open", a.curves[0].kind = 1, a.curves[0].keys = { { begins, 0, 0, 0 }, { ends, 1, 0, 0 } };
            return a;
        }

        auto somebody() -> std::unique_ptr<Head>
        {
            auto p = std::make_unique<Head>();
            p->state.playing = true;
            for (const auto& [to, cls] : { std::pair(&p->info, u"Engine.WorldInfo"), std::pair(&p->person, u"Engine.Pawn"), std::pair(&p->mesh, u"Engine.SkeletalMeshComponent"), std::pair(&p->skin, u"Engine.SkeletalMesh"), std::pair(&p->asset, u"Engine.FaceFXAsset"),
                     std::pair(&p->set, u"Engine.FaceFXAnimSet"), std::pair(&p->voice, u"Engine.AudioComponent"), std::pair(&p->material, u"Engine.MaterialInstanceConstant"), std::pair(&p->words, u"Engine.SoundCue"), std::pair(&p->cry, u"Engine.SoundCue") })
                *to = &make(cls);
            in(*p->person, u"WorldInfo") = p->info, in(*p->mesh, u"Owner") = p->person, in(*p->mesh, u"SkeletalMesh") = p->skin, in(*p->skin, u"FaceFXAsset") = p->asset;
            count(*p->asset, u"FaceFXActor") = count(*p->set, u"InternalFaceFXAnimSet") = 1;
            put(*p->skin, u"Materials", p->material), put(*p->asset, u"ReferencedSoundCues", p->words), put(*p->set, u"ReferencedSoundCues", nullptr), put(*p->set, u"ReferencedSoundCues", p->cry);
            Skeleton& bones = p->state.skeletons[p->skin];
            bones.bones = { name(u"Root"), name(u"Jaw"), name(u"Eye") }, bones.parents = { 0, 0, 0 };
            ResizeArray(ElementOf(machine, *p->mesh, u"LocalAtoms"), list(*p->mesh, u"LocalAtoms"), 3);
            for (int32_t i = 0; i < 3; i++)
                atom(*p, i) = { { 0, 0, 0, 1 }, { 100, 200, 300 }, 2 };

            FaceActor made;
            made.nodes = { node("open"), node("red") };
            made.nodes[1].kind = FaceNode::kMaterial, made.nodes[1].links = { { 0, 1, { 2 } } }, made.nodes[1].properties = { { "Material_Slot_Id", 0, 0, {} }, { "Parameter_Name", 0, 0, { "Redness" } } };
            made.by_name = { { "open", 0 }, { "red", 1 } };
            FaceBone jaw;
            jaw.name = "Jaw", jaw.rest = { { 1, 2, 3 }, { 0, 0, 0, 1 } }, jaw.back = { 0, 0, 0, 1 }, jaw.poses = { { 0, { { 10, 20, 30 }, { 0, kHalf, 0, kHalf } } } };
            made.bones = { jaw, jaw };
            made.bones[1].name = "Nobody's";
            made.own.name = "own", made.own.owner = p->asset, made.own.animations = { line("talk", 0, 2, 0), line("silent", 0, 2, 0xFFFFFFFF), line("lost", 0, 2, 7) };
            p->face = std::make_shared<FaceActor>(made);
            FacesOf(p->state).faces[p->asset] = p->face;
            FaceSet more;
            more.group.name = "more", more.group.owner = p->set, more.group.animations = { line("cry", 0, 1, 1) };
            FacesOf(p->state).sets[p->set] = std::make_shared<FaceSet>(more);
            WearFace(machine, p->state, *p->mesh);
            return p;
        }
        auto atom(Head& p, int32_t i) -> BoneAtom& { return reinterpret_cast<BoneAtom*>(list(*p.mesh, u"LocalAtoms").data)[i]; }
        static bool Turned(const BoneAtom& a, const Quaternion& turn, const Vector& where) { return Near(a.turn.x, turn.x) && Near(a.turn.y, turn.y) && Near(a.turn.z, turn.z) && Near(a.turn.w, turn.w) && Near(a.place, where); }
        auto redness(Head& p, ScriptObject* material = nullptr) -> float
        {
            ScriptObject& o = material ? *material : *p.material;
            return list(o, u"ScalarParameterValues").count == 1 && at(o, u"ScalarParameterValues", 0).Get<ScriptName>(u"ParameterName") == name(u"Redness") ? at(o, u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") : -1;
        }
        auto goes(Head& p, float time) { real(*p.info, u"AudioTimeSeconds") = time, MoveFace(machine, p.state, *p.mesh, true); }
        auto worn(Head& p) -> WornFace& { return *FaceOn(p.state, *p.mesh); }

        void Wearing()
        {
            auto p = somebody();
            Expect(FaceOn(p->state, *p->mesh) && worn(*p).actor == p->face && worn(*p).registers.size() == 2 && count(*p->mesh, u"FaceFXActorInstance") == 1, "a mesh with a face wears it");
            worn(*p).state = WornFace::kPlays, WearFace(machine, p->state, *p->mesh);
            Expect(worn(*p).state == WornFace::kPlays, "who wears it already keeps it as it is");
            auto other = std::make_shared<FaceActor>(*p->face);
            FacesOf(p->state).faces[p->asset] = other, WearFace(machine, p->state, *p->mesh);
            Expect(worn(*p).actor == other, "another one is put on");
            in(*p->skin, u"FaceFXAsset") = nullptr, WearFace(machine, p->state, *p->mesh);
            Expect(!FaceOn(p->state, *p->mesh) && !count(*p->mesh, u"FaceFXActorInstance"), "a mesh without a face has none");
            MoveFace(machine, p->state, *p->mesh, true), StopFace(machine, p->state, *p->mesh);
            Expect(!PlayFace(machine, p->state, *p->mesh, nullptr, u"talk", u"own", nullptr), "and nothing to play");
            ScriptObject& empty = make(u"Engine.FaceFXAsset");
            in(*p->skin, u"FaceFXAsset") = &empty, WearFace(machine, p->state, *p->mesh);
            Expect(!FaceOn(p->state, *p->mesh), "one without a file is none"), count(empty, u"FaceFXActor") = 1;
            Expect(fails([&] { WearFace(machine, p->state, *p->mesh); }, "has not been read"), "one whose file nobody has read is refused");
            in(*p->mesh, u"SkeletalMesh") = nullptr, WearFace(machine, p->state, *p->mesh);
            Expect(!FaceOn(p->state, *p->mesh), "no mesh, no face");
        }

        void Moving()
        {
            auto p = somebody();
            ScriptObject& mesh = *p->mesh;
            goes(*p, 10);
            Expect(Turned(atom(*p, 1), { 0, 0, 0, 1 }, { 100, 200, 300 }) && !p->face->found && redness(*p) == -1, "a face that rests changes nothing");
            MoveFace(machine, p->state, mesh, false);
            Expect(p->face->found && p->face->bones[0].bone == 1 && p->face->bones[1].bone == FaceBone::kNone && redness(*p) == 0, "one that does not go on in time shows how it is now, on the bones with its names");
            Expect(Turned(atom(*p, 1), { 0, 0, 0, 1 }, { 1, -2, 3 }) && atom(*p, 1).scale == 1 && atom(*p, 0).place.x == 100 && atom(*p, 2).place.x == 100, "in place of the animations, with the other hand");

            Expect(PlayFace(machine, p->state, mesh, nullptr, u"silent", u"own", nullptr), "it plays an animation");
            goes(*p, 10), goes(*p, 11);
            // Half of the way: the place and a turn of 45 degrees about y, which the other hand turns around
            const float s = std::sin(0.39269908f), c = std::cos(0.39269908f);
            Expect(Turned(atom(*p, 1), { 0, -s, 0, c }, { 6, -12, 18 }) && redness(*p) == 1, "the jaw goes along, and the colour of the skin");
            byte(mesh, u"FaceFXBlendMode") = 1, atom(*p, 1) = { { kHalf, 0, 0, kHalf }, { 100, 200, 300 }, 2 };
            goes(*p, 11);
            const Quaternion both = Turned(Quaternion{ 0, -s, 0, c }, Quaternion{ kHalf, 0, 0, kHalf });
            Expect(Turned(atom(*p, 1), both, { 105, 190, 315 }) && atom(*p, 1).scale == 2, "or it is added to what the animations say");
            goes(*p, 12);
            Expect(worn(*p).state == WornFace::kRests, "until it is over");

            in(mesh, u"Owner") = nullptr, PlayFace(machine, p->state, mesh, nullptr, u"silent", u"own", nullptr);
            Expect(fails([&] { goes(*p, 13); }, "clock"), "a face outside the world is not written");
            in(mesh, u"Owner") = p->person;
            list(mesh, u"LocalAtoms").count = 1;
            Expect(fails([&] { goes(*p, 13); }, "other bones"), "nor one for other bones"), list(mesh, u"LocalAtoms").count = 3;
            p->face->nodes[0].kind = FaceNode::kShape;
            Expect(fails([&] { goes(*p, 13); }, "shape"), "nor one that changes the shape of its mesh"), p->face->nodes[0].kind = FaceNode::kPlain;
            p->face->nodes[1].properties[1].texts.clear();
            Expect(fails([&] { goes(*p, 13); }, "without its material"), "a node must say what it changes");
            p->face->nodes[1].properties.pop_back();
            Expect(fails([&] { goes(*p, 13); }, "without its material"), "and where");
        }
        static Quaternion Turned(const Quaternion& a, const Quaternion& b) { return Native::Turned(a, b); }

        void Painting()
        {
            auto p = somebody();
            ScriptObject &mesh = *p->mesh, &plain = make(u"Engine.MaterialInterface");
            const auto shows = [&] { MoveFace(machine, p->state, mesh, false); };
            reinterpret_cast<ScriptObject**>(list(*p->skin, u"Materials").data)[0] = &plain;
            yes(mesh, u"bDisableFaceFXMaterialInstanceCreation") = true, shows();
            Expect(list(mesh, u"Materials").count == 0, "a material that cannot change stays if the mesh says so");
            yes(mesh, u"bDisableFaceFXMaterialInstanceCreation") = false, p->face->nodes[1].properties[0].number = 1, shows();
            Expect(list(mesh, u"Materials").count == 0, "and where there is none, none is made");
            p->face->nodes[1].properties[0].number = 0, shows();
            ScriptObject* const own = list(mesh, u"Materials").count == 1 ? reinterpret_cast<ScriptObject**>(list(mesh, u"Materials").data)[0] : nullptr;
            Expect(own && in(*own, u"Parent") == &plain && redness(*p, own) == 0 && yes(mesh, u"bNeedsReattach"), "else the mesh gets one of its own that can");
            shows();
            Expect(own && list(mesh, u"Materials").count == 1 && reinterpret_cast<ScriptObject**>(list(mesh, u"Materials").data)[0] == own, "once");
        }

        void Speaking()
        {
            auto p = somebody();
            ScriptObject &mesh = *p->mesh, &voice = *p->voice;
            speaker = p->voice;
            in(voice, u"SoundCue") = p->cry, in(voice, u"CueFirstNode") = p->cry, yes(voice, u"bWasPlaying") = true, count(*p->cry, u"CurrentPlayCount") = 1;
            const auto plays = [&](const char16_t* animation, ScriptObject* given = nullptr) { return PlayFace(machine, p->state, mesh, nullptr, animation, u"own", given); };
            Expect(plays(u"talk") && in(mesh, u"CachedFaceFXAudioComp") == p->voice && in(voice, u"SoundCue") == p->words && yes(voice, u"bFinished") && !yes(voice, u"bWasPlaying") && count(*p->cry, u"CurrentPlayCount") == 0,
                "whoever speaks is silent at first, and will say what belongs to the animation");
            real(voice, u"CurrentPitchMultiplier") = 1;
            goes(*p, 10);
            Expect(yes(voice, u"bWasPlaying") && !yes(voice, u"bFinished") && real(voice, u"SubtitlePriority") == 10000 && count(*p->words, u"CurrentPlayCount") == 1, "which begins with it");
            real(voice, u"PlaybackTime") = 0.5f, real(voice, u"CurrentPitchMultiplier") = 1.5f, goes(*p, 10.1f);
            Expect(worn(*p).at == 0.75f, "the face goes with what is heard");
            real(voice, u"PlaybackTime") = 0, goes(*p, 10.25f);
            const float without = worn(*p).at;
            real(voice, u"PlaybackTime") = 0.5f, yes(voice, u"bFinished") = true, goes(*p, 10.5f);
            Expect(Near(without, 0.9f) && Near(worn(*p).at, 1.15f), "or, when nothing is, with the time");
            yes(voice, u"bFinished") = false, real(voice, u"PlaybackTime") = 2, goes(*p, 11);
            Expect(worn(*p).state == WornFace::kRests && in(mesh, u"CachedFaceFXAudioComp") == p->voice && !yes(voice, u"bFinished"), "a voice goes on when the animation is over");
            plays(u"talk"), real(voice, u"CurrentPitchMultiplier") = 1, goes(*p, 20), yes(voice, u"bFinished") = true, count(mesh, u"bDisableFaceFxTick") = 1, goes(*p, 23);
            Expect(worn(*p).state == WornFace::kRests && !in(mesh, u"CachedFaceFXAudioComp") && !in(voice, u"SoundCue") && !count(mesh, u"bDisableFaceFxTick"), "one that has ended is given back");

            Expect(plays(u"talk", p->cry) && in(voice, u"SoundCue") == p->cry, "a sound that is given comes first");
            Expect(plays(u"silent") && !in(voice, u"SoundCue") && plays(u"lost") && !in(voice, u"SoundCue"), "some animations have none");
            real(voice, u"SubtitlePriority") = 1, yes(voice, u"bWasPlaying") = false, goes(*p, 30);
            Expect(!yes(voice, u"bWasPlaying") && real(voice, u"SubtitlePriority") == 1, "then nothing begins");
            yes(voice, u"bWasPlaying") = true, yes(voice, u"bFinished") = false;
            Expect(!plays(u"nothing") && worn(*p).state == WornFace::kRests && yes(voice, u"bFinished") && !yes(voice, u"bWasPlaying") && !in(mesh, u"CachedFaceFXAudioComp"), "no such animation, and it stops");

            speaker = nullptr;
            Expect(plays(u"talk") && !in(mesh, u"CachedFaceFXAudioComp"), "who has no voice only moves the face"), goes(*p, 40), goes(*p, 43);
            Expect(worn(*p).state == WornFace::kRests, "until the end");
            speaker = p->voice, in(mesh, u"Owner") = nullptr;
            Expect(plays(u"talk") && !in(mesh, u"CachedFaceFXAudioComp"), "so does what belongs to nobody");
        }

        void Sets()
        {
            auto p = somebody();
            ScriptObject &mesh = *p->mesh, &asset = *p->asset;
            speaker = p->voice;
            Expect(!PlayFace(machine, p->state, mesh, nullptr, u"cry", u"more", nullptr), "an animation of a set is not there");
            Expect(PlayFace(machine, p->state, mesh, p->set, u"cry", u"more", nullptr) && p->face->mounted.size() == 1 && in(*p->voice, u"SoundCue") == p->cry, "until the set is added; its sounds are its own");
            MountFaceSet(machine, p->state, asset, p->set), MountFaceSet(machine, p->state, asset, nullptr);
            Expect(p->face->mounted.size() == 1, "once");
            ScriptObject& other = make(u"Engine.SkeletalMeshComponent");
            in(other, u"SkeletalMesh") = p->skin, in(other, u"Owner") = p->person, WearFace(machine, p->state, other), PlayFace(machine, p->state, other, nullptr, u"silent", u"own", nullptr);
            TakeFaceSetAway(machine, p->state, asset, nullptr);
            Expect(p->face->mounted.size() == 1 && worn(*p).state == WornFace::kPlays, "no set, nothing to take away");
            TakeFaceSetAway(machine, p->state, asset, p->set);
            Expect(p->face->mounted.empty() && worn(*p).state == WornFace::kRests && FaceOn(p->state, other)->state == WornFace::kPlays, "with the set go its animations, but no others");
            TakeFaceSetAway(machine, p->state, asset, p->set);
            Expect(FaceOn(p->state, other)->state == WornFace::kPlays, "it can only go once");
            ScriptObject& unread = make(u"Engine.FaceFXAnimSet");
            MountFaceSet(machine, p->state, asset, &unread), count(unread, u"InternalFaceFXAnimSet") = 1;
            Expect(p->face->mounted.empty() && fails([&] { MountFaceSet(machine, p->state, asset, &unread); }, "has not been read"), "a set whose file nobody has read is refused");
        }

        // What scripts call
        template <typename R = int32_t, typename... V> auto call(ScriptObject& o, const char16_t* function, const V&... values) -> R
        {
            const ScriptFunction* const f = machine.FindFunction(o, name(function));
            R result{};
            machine.Event(o, *f, [&](std::byte* block) {
                size_t k = 0;
                const auto give = [&]<typename T>(const T& value) { *reinterpret_cast<T*>(block + f->parameters[k++]->offset) = value; };
                (give(values), ...);
            }, {}, f->result ? reinterpret_cast<std::byte*>(&result) : nullptr);
            return result;
        }
        void Scripts()
        {
            auto p = somebody();
            RegisterFaces(machine, p->state);
            speaker = p->voice;
            ScriptObject &mesh = *p->mesh, &bare = make(u"Engine.SkeletalMeshComponent");
            using Text = std::u16string;
            ScriptObject* const none = nullptr;
            const bool before = call<bool>(mesh, u"IsPlayingFaceFXAnim"), began = call<bool>(mesh, u"PlayFaceFXAnim", p->set, Text(u"cry"), Text(u"more"), none), now = call<bool>(mesh, u"IsPlayingFaceFXAnim");
            call(mesh, u"StopFaceFXAnim");
            Expect(!before && began && now && !call<bool>(mesh, u"IsPlayingFaceFXAnim") && !call<bool>(bare, u"IsPlayingFaceFXAnim"), "scripts let a face play and stop");
            call(*p->asset, u"UnmountFaceFXAnimSet", p->set);
            const size_t away = p->face->mounted.size();
            call(*p->asset, u"MountFaceFXAnimSet", p->set);
            Expect(!away && p->face->mounted.size() == 1, "and take sets of animations away and add them");

            const auto asks = [&](ScriptObject& c, const char16_t* what, float value, uint8_t how, float seconds) { call(c, u"SetFaceFXRegister", Text(what), value, how, seconds); };
            const FaceRegister& open = worn(*p).registers[0];
            asks(mesh, u"open", 3, 0, 2);
            Expect(open.to == 0 && call<float>(mesh, u"GetFaceFXRegister", Text(u"open")) == 0, "a node is only led by programs once it is said to be");
            call(mesh, u"DeclareFaceFXRegister", Text(u"open")), call(mesh, u"DeclareFaceFXRegister", Text(u"Open"));
            Expect(FacesOf(p->state).registers.size() == 1, "which is once for all, however it is written");
            asks(bare, u"open", 3, 0, 2), asks(mesh, u"red", 3, 0, 2), asks(mesh, u"open", 3, 0, 2);
            Expect(open.to == 3 && open.speed == 0.5f && open.how == FaceRegister::kAdd && open.next == FaceRegister::kNothingNext && worn(*p).registers[1].to == 0, "then it goes to a number");
            asks(mesh, u"open", 3, 1, 2);
            const bool multiplies = open.how == FaceRegister::kMultiply;
            asks(mesh, u"open", 3, 2, 2);
            const bool replaces = open.how == FaceRegister::kReplace;
            asks(mesh, u"open", 3, 3, 2);
            Expect(multiplies && replaces && open.how == FaceRegister::kAdd, "in one of three ways");
            call(mesh, u"SetFaceFXRegisterEx", Text(u"open"), uint8_t(2), 4.0f, 0.5f, 6.0f, 0.25f), call(bare, u"SetFaceFXRegisterEx", Text(u"open"), uint8_t(1), 1.0f, 1.0f, 1.0f, 1.0f);
            Expect(open.to == 4 && open.speed == 2 && open.then == 6 && open.next_speed == 4 && open.how == FaceRegister::kReplace && open.next == FaceRegister::kReplace, "or to one after another");
            worn(*p).registers[0].value = 8;
            Expect(call<float>(mesh, u"GetFaceFXRegister", Text(u"open")) == 8 && call<float>(bare, u"GetFaceFXRegister", Text(u"open")) == 0, "and they can ask where it is");
        }

        void Run()
        {
            machine.Register(u"Engine.Actor.GetFaceFXAudioComponent", [&](NativeCall& call) { call.Return(speaker); });
            Wearing(), Moving(), Painting(), Speaking(), Sets(), Scripts();
        }
    };
}

int main() { return RunTest<FaceTests>(); }
