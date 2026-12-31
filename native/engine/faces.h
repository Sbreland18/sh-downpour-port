#pragma once
// Faces that move (FaceFX, archive version 1731, by OC3 Entertainment, whose library is part of the original's program).
//
// A face's file holds the bones of a head, and nodes: "open", "smile", "blink". A node's number says how far each bone is
// turned towards the pose that the bone has for it. Animations are curves for some of the nodes; links between nodes give
// the others their numbers. A program can lead a node, too, through its register.

#include "vector_math.h"

#include <cstdint>
#include <list>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Native
{
    class ScriptObject;

    // How a name is kept: without spaces, bars and double quotes. 83029CA8. Capitals matter.
    std::string FaceName(const std::u16string& text);

    struct FaceCurve
    {
        struct Key
        {
            float time, value, slope_in, slope_out;
        };
        std::string name; // of the node that it leads
        uint32_t kind = 0; // 0: bends as the slopes say, 1: straight lines
        std::vector<Key> keys;
        int32_t last = -1; // between which keys it was found last. The search begins there, which matters where keys are out of order.

        float At(float time); // 83030628
    };

    struct FaceAnimation
    {
        std::string name;
        std::vector<FaceCurve> curves;
        float begins = 0, ends = 0;     // 8302A598
        uint32_t sound = 0xFFFFFFFF; // which of the asset's or set's ReferencedSoundCues, if any
    };

    struct FaceGroup
    {
        std::string name;
        std::vector<FaceAnimation> animations;
        const ScriptObject* owner = nullptr; // the Engine.FaceFXAsset or FaceFXAnimSet that it is from
    };

    struct FaceNode
    {
        enum Kind : uint32_t { kPlain = 0, kChange = 1, kTime = 2, kBones = 4, kMaterial = 6, kShape = 7 };
        enum Join : uint32_t { kSum, kProduct, kMost, kLeast };
        struct Link
        {
            uint32_t from = 0, function = 0;
            std::vector<float> numbers;
        };
        struct Property
        {
            std::string name;
            int32_t number = 0;
            float real = 0;
            std::vector<std::string> texts;
        };
        uint32_t kind = kPlain;
        std::string name;
        float least = 0, one_over_least = 0, most = 1, one_over_most = 1;
        uint32_t joins = kSum;
        std::vector<Link> links;
        std::vector<Property> properties;

        float value = 0;     // now
        float led = 0;       // by an animation, until the next time
        float asked = 0;     // by its register
        uint32_t how = 0;    // and how that counts: 0 is added, 1 multiplied, 2 in place of the rest
    };

    struct FacePose
    {
        Vector place;
        Quaternion turn;
    };

    struct FaceBone
    {
        std::string name;
        FacePose rest;
        Quaternion back; // undoes the turn at rest
        std::vector<std::pair<uint32_t, FacePose>> poses; // for each of these nodes, at its 1
        int32_t bone = kNone; // of the mesh
        static constexpr int32_t kNone = 0x7FFFFFFF;
    };

    // What a program asks of a node. It goes from one number to another in some time, and may then go to a second one.
    struct FaceRegister
    {
        enum How : int32_t { kAdd, kMultiply, kReplace, kNot, kNothingNext = -1 };
        float value = 0; // the node's
        float from = 0, to = 0, then = 0, now = 0;
        float speed = 0, next_speed = 0; // one over the seconds; 0: at once
        float since = -2147483648.0f, changes_by = 0; // the latter: what a kChange node was before
        int32_t how = kNot, next = 6;
        bool begun = false;
    };

    struct FaceActor
    {
        std::string name;
        std::vector<FaceBone> bones;
        std::vector<FaceNode> nodes;
        std::unordered_map<std::string, uint32_t> by_name; // the nodes
        FaceGroup own;
        std::vector<FaceGroup> groups;
        std::list<FaceGroup> mounted; // of animation sets
        bool found = false; // the mesh's bones have been looked for. Whoever wears the same face has the same nodes, and the bones of the first mesh.

        int32_t NodeNamed(const std::string& name) const; // -1: none
        FaceGroup* GroupNamed(const std::string& name);   // among the mounted ones first
        void Work(float time, std::vector<FaceRegister>& registers, bool& before); // 830315C8: every node's value from the others', the animation's and the registers'
    };

    struct FaceSet
    {
        std::string name, actor;
        FaceGroup group;
    };

    // The contents of RawFaceFXActorBytes and RawFaceFXAnimSetBytes. FormatError for anything else.
    FaceActor ReadFace(std::span<const uint8_t> bytes, const ScriptObject* owner);
    FaceSet ReadFaceSet(std::span<const uint8_t> bytes, const ScriptObject* owner);

    // The face of one mesh
    struct WornFace
    {
        enum State : int32_t { kSoundBegins = 0, kPlays = 1, kRests = 2 };
        std::shared_ptr<FaceActor> actor;
        std::string animation, group;
        FaceAnimation* plays = nullptr;
        double since = kNever; // when the animation began
        float at = float(kNever); // where in it that is
        float waits = float(kNever); // how long the sound waits at first, for what the animation does before its 0
        bool sounds = false;   // the sound has been started
        bool at_once = false;  // it doesn't wait
        int32_t state = kRests;
        std::vector<FaceRegister> registers; // one for each node
        bool changed = false;  // the kChange nodes know what was before
        static constexpr double kNever = -2147483648.0;

        void Wear(std::shared_ptr<FaceActor> face); // 8302D038
        bool Play(const std::string& animation, const std::string& group, bool at_once); // 8302CA88
        void Show(const std::string& animation, const std::string& group, float after); // 8302CE00: how the face is some time after the animation begins
        void Stop();                                // 8302C0A8
        int32_t Tick(double time, float heard);     // 8302C498: `heard` is where the sound is, or less than 0. kSoundBegins once for every animation.
        bool Ask(const std::string& node, float to, float seconds, float then, float next_seconds, int32_t how, int32_t next); // 8302C1B0; whether there is one
        float Answer(const std::string& node) const; // 8302C440: 0 for none
    };

    // How the bone stands now, from the values of the nodes. 8270C360 has it twice, with other last digits.
    FacePose PoseOfFaceBone(const FaceActor& face, const FaceBone& bone, bool alone);
}
