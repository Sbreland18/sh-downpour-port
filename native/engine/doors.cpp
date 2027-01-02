// Doors. Their animations are the children of one list in the mesh's tree, by number; a door moves when the list goes to another child.

#include "doors.h"

#include "animation_trees.h"
#include "animation_turns.h"
#include "animations.h"
#include "bone_meshes.h"
#include "components.h"
#include "level_steps.h"
#include "pickups.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "text.h"
#include "tree_copies.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Wing : uint8_t // SHGame.Door.EWingState
        {
            kOpenToMin,
            kOpenToMax,
            kClosed,
            kAjar,
        };
        enum Lock : uint8_t // ELockState
        {
            kLocked,
            kUnlocked,
        };
        enum Movement : int32_t // the children of the list; for each the one to the far side follows
        {
            kPeeks = 0,
            kOpensFurther = 2, // after somebody has looked through
            kOpens = 4,
            kPeeksNoMore = 6,
            kStaysClosed = 8,
            kClosesFrom = 8, // somebody with a person's animation: front left, front right, back left, back right
            kCloses = 12,
        };

        uint8_t& WingOf(ScriptMachine& m, ScriptObject& door) { return Field<uint8_t>(m, door, u"WingState"); }
        uint8_t& LockOf(ScriptMachine& m, ScriptObject& door) { return Field<uint8_t>(m, door, u"LockState"); }
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& door) { return Field<ScriptObject*>(m, door, u"SkeletalMeshComponent"); }

        // Who does something with it now
        ScriptObject* UserOf(ScriptMachine& m, ScriptObject& door)
        {
            ScriptObject* use = Field<ScriptObject*>(m, door, u"m_CurrInteraction");
            return use ? Field<ScriptObject*>(m, *use, u"m_Instigator") : nullptr;
        }
        void Tell(ScriptMachine& m, EngineState& state, ScriptObject& door, const char16_t* event) { RaiseEvents(m, state, door, event, UserOf(m, door), 0); }

        // 824E9ED0: a node of a tree by its name
        ScriptObject* NodeNamed(ScriptMachine& m, ScriptObject& mesh, ScriptName name)
        {
            const ScriptArray& known = Field<ScriptArray>(m, mesh, u"AnimTickArray");
            if (known.count <= 0)
                throw NotWritten("a door whose animations have not begun");
            for (int32_t i = 0; i < known.count; i++)
                if (ScriptObject* node = At(known, i); Field<ScriptName>(m, *node, u"NodeName") == name)
                    return node;
            return nullptr;
        }

        // 82B33EB8: the list that moves the door
        ScriptObject* ListOf(ScriptMachine& m, EngineState& state, ScriptObject* mesh, ScriptName name)
        {
            if (!mesh)
                return m.Warn("a door without a mesh"), nullptr;
            const ScriptObject* const& tree = Field<ScriptObject*>(m, *mesh, u"Animations");
            if (!tree)
            {
                if (ScriptObject* pattern = Field<ScriptObject*>(m, *mesh, u"AnimTreeTemplate"))
                    GiveTree(m, state, *mesh, pattern);
                // 82B33F1C: cmplwi cr6,r3,0; beq cr6,82B33F40. The wrong way round: it gives up when the tree is there now.
                if (tree)
                    return m.Warn("a door that had no animations until now"), nullptr;
            }
            ScriptObject* node = tree ? NodeNamed(m, *mesh, name) : nullptr;
            if (!node)
                return m.Warn("a door's animations lack the node that moves it"), nullptr;
            if (!Is(m, *node, u"Engine.AnimNodeBlendList"))
                return m.Warn("the node that moves a door is no list"), nullptr;
            return node;
        }
        ScriptObject* ListOf(ScriptMachine& m, EngineState& state, ScriptObject& door) { return ListOf(m, state, MeshOf(m, door), Field<ScriptName>(m, door, u"NodeName")); }

        // One of the list's animations, found in the mesh's sets if it has not been yet
        ScriptObject* AnimationOf(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& list, int32_t which)
        {
            const ScriptArray& all = Field<ScriptArray>(m, list, u"Children");
            if (which >= all.count)
                throw NotWritten("a door with fewer animations");
            ScriptObject* node = As(m, InList(m, list, u"Children", all, which).Get<ScriptObject*>(u"Anim"), u"Engine.AnimNodeSequence");
            if (node && !Field<ScriptObject*>(m, *node, u"AnimSeq"))
                BeginNode(m, state, mesh, *node);
            return node;
        }
        float LengthOf(ScriptMachine& m, ScriptObject& node) { return Field<float>(m, *Field<ScriptObject*>(m, node, u"AnimSeq"), u"SequenceLength"); }

        // Puts it at the end of a movement at once
        void PutAtEnd(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& list, int32_t which, bool notifies = true)
        {
            ScriptObject* node = AnimationOf(m, state, mesh, list, which);
            if (!node || !Field<ScriptObject*>(m, *node, u"AnimSeq"))
                return;
            const float end = LengthOf(m, *node);
            ChooseChild(m, state, list, which, 0.0f);
            SetSequencePosition(m, state, *node, end, notifies);
            StopAnimation(m, state, *node);
        }

        // 82B34518: starts a movement
        void Move(ScriptMachine& m, EngineState& state, ScriptObject& door, int32_t which)
        {
            ScriptObject* const mesh = MeshOf(m, door);
            if (!mesh)
                return m.Warn("a door that cannot move without a mesh");
            ScriptObject* const tree = Field<ScriptObject*>(m, *mesh, u"Animations");
            if (!tree)
                return m.Warn("a door that cannot move without animations");
            if (!NodeNamed(m, *mesh, Field<ScriptName>(m, door, u"NodeName")))
                return m.Warn("a door that cannot move without its node");
            if (ScriptObject* list = ListOf(m, state, door))
                return ChooseChild(m, state, *list, which, 0.0f);
            m.Warn("a door that cannot move without a list");
        }
        int32_t Side(ScriptMachine& m, ScriptObject& door) { return Field<bool>(m, door, u"OpenToMin") ? 0 : 1; }

        // 82B29978: a level's script opens it. `at_once`: it is open from the beginning.
        void Open(ScriptMachine& m, EngineState& state, ScriptObject& door, bool to_min, bool at_once = false)
        {
            Field<bool>(m, door, u"OpenToMin") = to_min;
            if (at_once)
            {
                if (ScriptObject* const list = ListOf(m, state, door))
                    PutAtEnd(m, state, *MeshOf(m, door), *list, kOpens + Side(m, door), false);
                Field<bool>(m, door, u"UsedByPlayer") = true;
                return;
            }
            Move(m, state, door, kOpens + Side(m, door));
            WingOf(m, door) = to_min ? kOpenToMin : kOpenToMax;
            Field<bool>(m, door, u"UsedByPlayer") = true;
        }

        // 82B29740: whether it was open
        bool Close(ScriptMachine& m, EngineState& state, ScriptObject& door)
        {
            if (WingOf(m, door) == kClosed || WingOf(m, door) > kAjar)
                return false;
            Tell(m, state, door, u"SHGame.SeqEvent_Door_Close");
            m.Warn("a door closes");
            WingOf(m, door) = kClosed;
            return true;
        }

        // 82B26F48: a point beside the bone that is the door
        Vector BesideDoor(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& p)
        {
            const int32_t bone = BoneNamed(state, Field<ScriptObject*>(m, component, u"SkeletalMesh"), m.NameFrom(u"Door"));
            const Matrix at = BoneInWorld(m, component, bone);
            const auto& t = at.m;
            return { MulAdd(p.x, t[0][0], MulAdd(t[1][0], p.y, t[2][0] * p.z)) + t[3][0], MulAdd(t[2][1], p.z, MulAdd(t[0][1], p.x, t[1][1] * p.y)) + t[3][1],
                MulAdd(t[2][2], p.z, MulAdd(t[0][2], p.x, t[1][2] * p.y)) + t[3][2] };
        }

        // 82B2A4C8, 82B27370: what plays one of its sounds. A new one if it has none yet.
        ScriptObject& SoundFor(ScriptMachine& m, EngineState& state, ScriptObject& door, ScriptObject* cue)
        {
            const auto is = [&](const char16_t* name) { return Field<ScriptObject*>(m, door, name) == cue; };
            const char16_t* const where = is(u"SoundClose") ? u"AudioComponentClose" : is(u"SoundLatch") ? u"AudioComponentLatch" : is(u"SoundRelease") ? u"AudioComponentRelease" : u"AudioComponent";
            if (ScriptObject* sound = Field<ScriptObject*>(m, door, where))
                return *sound;
            ScriptObject* sound = m.MakeObject(m.Program().Find(u"SHGame.SHAudioComponent"), &door, {}, nullptr);
            if (!sound)
                throw ScriptError("a sound that cannot be made");
            Field<ScriptObject*>(m, *sound, u"SoundCue") = cue;
            Field<bool>(m, *sound, u"bUseOwnerLocation") = Field<bool>(m, *sound, u"bAutoDestroy") = true, Field<bool>(m, *sound, u"bAutoPlay") = false;
            AttachToActor(m, state, door, sound);
            Field<ScriptObject*>(m, door, where) = sound;
            return *sound;
        }
        // 82B27768
        void Play(ScriptMachine& m, EngineState& state, ScriptObject& door, ScriptObject* cue)
        {
            ScriptObject& sound = SoundFor(m, state, door, cue);
            if (!cue)
                return;
            m.Warn("a door is heard");
            if (Field<bool>(m, sound, u"bWasPlaying") && !Field<bool>(m, sound, u"bFinished"))
                HaltSound(m, state, sound);
            Field<ScriptDelegate>(m, sound, u"__OnAudioFinished__Delegate") = { &door, m.NameFrom(u"OnAudioFinished") };
            ScriptObject* const mesh = MeshOf(m, door);
            if (!mesh)
                throw NotWritten("the sound of a door without a mesh");
            Matrix centre;
            const Vector place = SocketOnMesh(m, state, *mesh, u"DoorSocketCenter", centre) ? Vector{ centre.m[3][0], centre.m[3][1], centre.m[3][2] } : Field<Vector>(m, door, u"Location");
            Field<bool>(m, sound, u"bAutoDestroy") = false;
            HaltSound(m, state, sound);
            Field<ScriptObject*>(m, sound, u"SoundCue") = cue;
            Field<Vector>(m, sound, u"Location") = place;
            Field<bool>(m, sound, u"bAutoDestroy") = true;
            StartSound(m, state, sound);
        }

        // Functions 984 (82B297E8) and 988 (82B298B0)
        bool Turn(ScriptMachine& m, EngineState& state, ScriptObject& door, Lock to, bool sounds)
        {
            if (WingOf(m, door) != kClosed || (LockOf(m, door) == kLocked) == (to == kLocked))
                return false;
            Tell(m, state, door, to == kLocked ? u"SHGame.SeqEvent_Door_Lock" : u"SHGame.SeqEvent_Door_Unlock");
            m.Warn("a door is locked or unlocked");
            LockOf(m, door) = to;
            if (sounds)
                Play(m, state, door, Field<ScriptObject*>(m, door, to == kLocked ? u"SoundLock" : u"SoundUnlock"));
            return true;
        }

        bool IsOpen(ScriptMachine& m, ScriptObject& door) { return WingOf(m, door) == kOpenToMin || WingOf(m, door) == kOpenToMax; }           // 82B28F50
        bool IsImpassable(ScriptMachine& m, ScriptObject& door)                                                                                // 82B28F80
        {
            if (!Field<bool>(m, door, u"AllowUnlock") && LockOf(m, door) == kLocked)
                return true;
            return !Field<bool>(m, door, u"AllowOpen") && !IsOpen(m, door);
        }

        // 82B27AA8: whether it opens to the side away from somebody
        bool OpensToMin(ScriptMachine& m, ScriptObject& door, ScriptObject* person)
        {
            Vector way;
            if (person)
            {
                const Vector &from = Field<Vector>(m, door, u"Location"), &at = Field<Vector>(m, *person, u"Location");
                way = { at.x - from.x, at.y - from.y, at.z - from.z };
                way.Normalize(0x1.5798eep-27f);
            }
            const Vector& normal = Field<Vector>(m, door, u"DirNormal");
            return MulAdd(normal.x, way.x, MulAdd(normal.z, way.z, normal.y * way.y)) < 0.0f;
        }

        // 82B29F00: whether a place is so near to the handle that somebody there can close the door
        bool IsAtHandle(ScriptMachine& m, const EngineState& state, ScriptObject& door, const Vector& who)
        {
            ScriptObject* const component = MeshOf(m, door);
            ScriptObject* const mesh = component ? Field<ScriptObject*>(m, *component, u"SkeletalMesh") : nullptr;
            ScriptObject* const socket = SocketNamed(m, mesh, u"DoorHandleFront");
            if (!socket)
                return false;
            const Vector handle = BesideDoor(m, state, *component, Field<Vector>(m, *socket, u"RelativeLocation")), &hinge = Field<Vector>(m, door, u"Location");
            const float x = handle.x - hinge.x, y = handle.y - hinge.y, none = hinge.z - hinge.z;
            const float width = std::sqrt(MulAdd(x, x, MulAdd(none, none, y * y)));
            const Matrix in = WorldToActor(m, door);
            const auto& t = in.m;
            const Vector there{ MulAdd(t[0][0], who.x, MulAdd(t[2][0], who.z, t[1][0] * who.y)) + t[3][0], MulAdd(t[1][1], who.y, MulAdd(t[2][1], who.z, t[0][1] * who.x)) + t[3][1],
                MulAdd(t[1][2], who.y, MulAdd(t[2][2], who.z, t[0][2] * who.x)) + t[3][2] };
            const Vector ahead{ Field<bool>(m, door, u"OpenToMin") ? -width : width, -width, 0.0f };
            const LookRange range{ std::sqrt(MulAdd(ahead.y, ahead.y, ahead.x * ahead.x)), 105.0f, 0.0f, 0.0f, 100.0f };
            return IsInRange(range, there, {}, ahead, true);
        }

        // 82C64FF0: the first player's body
        ScriptObject* Player(ScriptMachine& m, EngineState& state)
        {
            for (ScriptObject* one : Players(m, state))
                if (ScriptObject* person = As(m, Field<ScriptObject*>(m, *one, u"Pawn"), u"SHGame.SHPawn"))
                    return person;
            return nullptr;
        }

        // 82B28DA0: whether the player could do something with it
        bool CanInteract(ScriptMachine& m, EngineState& state, ScriptObject& door)
        {
            const auto may = [&](const char16_t* what) { return Field<bool>(m, door, what); };
            const auto near_by = [&] {
                ScriptObject* const person = Player(m, state);
                return IsAtHandle(m, state, door, Field<Vector>(m, person ? *person : door, u"Location"));
            };
            if (Field<ScriptObject*>(m, door, u"m_CurrInteraction") || (may(u"AllowCheck") && !may(u"WasChecked")))
                return true;
            const uint8_t wing = WingOf(m, door), lock = LockOf(m, door);
            if (wing == kClosed && lock == kUnlocked)
            {
                if (may(u"AllowPeek") || may(u"AllowOpen"))
                    return true;
            }
            else if (wing == kAjar)
            {
                if (may(u"AllowOpen") || near_by())
                    return true;
            }
            else if (may(u"AllowClose") && wing != kClosed && (may(u"UsedByPlayer") || near_by()))
                return true;
            return wing == kClosed && ((may(u"AllowLock") && lock == kUnlocked) || (may(u"AllowUnlock") && lock == kLocked));
        }

        bool Check(ScriptMachine& m, EngineState& state, ScriptObject& door) // 82B29038
        {
            Tell(m, state, door, u"SHGame.SeqEvent_Door_Check");
            m.Warn("a door is tried");
            return Field<bool>(m, door, u"WasChecked") = true;
        }

        bool Peek(ScriptMachine& m, EngineState& state, ScriptObject& door) // 82B290B0
        {
            if (WingOf(m, door) != kClosed || LockOf(m, door) != kUnlocked)
                return false;
            Tell(m, state, door, u"SHGame.SeqEvent_Door_Peek");
            m.Warn("a door is looked through");
            WingOf(m, door) = kAjar;
            Field<bool>(m, door, u"OpenToMin") = OpensToMin(m, door, UserOf(m, door));
            return true;
        }

        // 82B27430: the door goes where AnimationProgress says
        void Follow(ScriptMachine& m, EngineState& state, ScriptObject& door, bool notifies)
        {
            ScriptObject* const list = ListOf(m, state, door);
            if (!list)
                return;
            ScriptObject& mesh = *MeshOf(m, door);
            const int32_t which = kPeeks + Side(m, door);
            ScriptObject* const node = AnimationOf(m, state, mesh, *list, which);
            if (!node || !Field<ScriptObject*>(m, *node, u"AnimSeq"))
                return m.Warn("a door that lacks the animation to look through");
            if (which != Field<int32_t>(m, *list, u"ActiveChildIndex"))
                ChooseChild(m, state, *list, which, 0.0f);

            float& last = Field<float>(m, door, u"LastAnimTime");
            const float now = LengthOf(m, *node) * Field<float>(m, door, u"AnimationProgress");
            const bool peeks = Field<bool>(m, door, u"IsPeeking");
            const float latch = Field<float>(m, door, u"TimeNotifyPlayDoorLatch"), shut = Field<float>(m, door, u"TimeNotifyPlayDoorClose");
            ScriptObject* cue = nullptr;
            if (now > last && latch > last && latch < now)
                cue = Field<ScriptObject*>(m, door, u"SoundLatch");
            if (now < last && peeks && shut < last && shut > now)
                cue = Field<ScriptObject*>(m, door, u"SoundClose");
            Play(m, state, door, cue);
            Field<bool>(m, door, u"PeekingForward") = now > last;
            if (peeks)
            {
                ScriptObject* squeak = Field<ScriptObject*>(m, door, u"SoundEffectDoorPeek");
                if (!squeak)
                    throw NotWritten("a door that is looked through without its sound");
                m.Warn("how fast a door moves");
                Field<float>(m, *squeak, u"DesiredSpeed") = now - last;
            }
            last = now;

            const float before = Field<float>(m, *node, u"PreviousTime");
            SetSequencePosition(m, state, *node, now, notifies);
            Field<float>(m, *node, u"PreviousTime") = before;
            StopAnimation(m, state, *node);
            LeadBones(m, state, mesh, true, true);
        }
        void Go(ScriptMachine& m, EngineState& state, ScriptObject& door, float progress, bool now, bool notifies) // 82B27418
        {
            Field<float>(m, door, u"AnimationProgress") = progress;
            if (now)
                Follow(m, state, door, notifies);
        }

        // 82B280F0: when in its movements each sound comes. It also looks for a note PeekNotify, but in the list itself, which is no animation, so that it never finds one.
        void FindMoments(ScriptMachine& m, EngineState& state, ScriptObject& door)
        {
            static constexpr struct
            {
                const char16_t *full, *brief, *moment;
            } kSounds[] = { { u"PlayDoorCheck", u"Check", u"TimeNotifyPlayDoorCheck" }, { u"PlayDoorClose", u"Close", u"TimeNotifyPlayDoorClose" }, { u"PlayDoorLatch", u"Latch", u"TimeNotifyPlayDoorLatch" },
                { u"PlayDoorLock", u"Lock", u"TimeNotifyPlayDoorLock" }, { u"PlayDoorOpen", u"Open", u"TimeNotifyPlayDoorOpen" }, { u"PlayDoorPeek", u"Peek", u"TimeNotifyPlayDoorPeek" },
                { u"PlayDoorRelease", u"Release", u"TimeNotifyPlayDoorRelease" }, { u"PlayDoorSlam", u"Slam", u"TimeNotifyPlayDoorSlam" }, { u"PlayDoorUnlock", u"Unlock", u"TimeNotifyPlayDoorUnlock" } };
            ScriptObject* const list = ListOf(m, state, door);
            if (!list)
                return;
            const ScriptArray& children = Field<ScriptArray>(m, *list, u"Children");
            for (int32_t i = 0; i < children.count; i++)
            {
                ScriptObject* const node = As(m, m.Use(InList(m, *list, u"Children", children, i).Get<ScriptObject*>(u"Anim")), u"Engine.AnimNodeSequence");
                ScriptObject* const animation = node ? m.Use(Field<ScriptObject*>(m, *node, u"AnimSeq")) : nullptr;
                if (!animation)
                    continue;
                const ScriptArray& notes = Field<ScriptArray>(m, *animation, u"Notifies");
                for (int32_t k = 0; k < notes.count; k++)
                {
                    const Members note = InList(m, *animation, u"Notifies", notes, k);
                    ScriptObject* const what = As(m, m.Use(note.Get<ScriptObject*>(u"Notify")), u"SHGame.SHInteractionAnimNotify");
                    const std::u16string name = Folded(m.World().Names().Text(what ? Field<ScriptName>(m, *what, u"Id") : note.Get<ScriptName>(u"Comment")));
                    m.Warn("a moment of a door's animation");
                    for (const auto& sound : kSounds)
                        if (name == Folded(sound.full) || name == Folded(sound.brief))
                        {
                            Field<float>(m, door, sound.moment) = note.Get<float>(u"Time");
                            m.Warn("when a door is heard");
                            break;
                        }
                }
            }
        }

        void StartPeeking(ScriptMachine& m, EngineState& state, ScriptObject& door) // 82B27960
        {
            if (!Field<bool>(m, door, u"AllowPeek"))
                return m.Warn("a door that nobody may look through");
            ScriptObject* const squeak = Field<ScriptObject*>(m, door, u"SoundEffectDoorPeek");
            if (!squeak)
                throw NotWritten("a door that is looked through without its sound");
            const float slow = Inside(m, *squeak, u"HighSpeedDefinition").Get<float>(u"MaxSpeed");
            Field<uint8_t>(m, *squeak, u"DesiredState") = 3;
            Field<float>(m, *squeak, u"CurrentSpeed") = Field<float>(m, *squeak, u"DesiredSpeed") = slow;
            Field<bool>(m, door, u"IsPeeking") = true;
            Go(m, state, door, 0.0f, false, false);
            Follow(m, state, door, true);
        }

        void StopPeeking(ScriptMachine& m, ScriptObject& door) // 82B27A18
        {
            if (!Field<bool>(m, door, u"AllowPeek"))
                return m.Warn("a door that nobody may look through");
            ScriptObject* const squeak = Field<ScriptObject*>(m, door, u"SoundEffectDoorPeek");
            if (!squeak)
                throw NotWritten("a door that is looked through without its sound");
            if (Field<uint8_t>(m, *squeak, u"CurrentState") == 3)
                Field<uint8_t>(m, *squeak, u"DesiredState") = double(Field<float>(m, *squeak, u"StopTimeInterval")) > 0x1.a36e2eb1c432dp-14 ? 2 : 1;
            Field<bool>(m, door, u"IsPeeking") = false;
        }

        // What squeaks while somebody moves it: one sound for each kind of speed
        enum Squeak : uint8_t
        {
            kSilent = 1,
            kEnding,
            kSqueaks,
        };
        constexpr const char16_t* kSqueaks_[] = { u"HighSpeedSound", u"LowSpeedSound" };
        bool IsHeard(ScriptMachine& m, ScriptObject& sound) { return Field<bool>(m, sound, u"bWasPlaying") && !Field<bool>(m, sound, u"bFinished"); }

        // 82C68F00
        void SqueakAt(ScriptMachine& m, EngineState& state, ScriptObject& squeak, float speed)
        {
            const float pitch = speed < 0.0f ? Field<float>(m, squeak, u"ReverseDirPitch") : 1.0f;
            speed = std::fabs(speed);
            for (const auto& [name, definition, only_below] : { std::tuple(u"HighSpeedSound", u"HighSpeedDefinition", false), std::tuple(u"LowSpeedSound", u"LowSpeedDefinition", true) })
            {
                ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, squeak, name));
                const Members d = Inside(m, squeak, definition);
                const float least = d.Get<float>(u"MinSpeed"), most = d.Get<float>(u"MaxSpeed");
                if (speed < least || (only_below && speed > most))
                {
                    if (sound && IsHeard(m, *sound))
                        HaltSound(m, state, *sound);
                    continue;
                }
                if (!sound)
                    continue;
                const float part = ((speed < most ? speed : most) - least) / (most - least);
                const auto between = [&](const char16_t* from, const char16_t* to) { return MulAdd(d.Get<float>(to) - d.Get<float>(from), part, d.Get<float>(from)); };
                Field<float>(m, *sound, u"PitchMultiplier") = between(u"MinPitch", u"maxPitch") * pitch;
                Field<float>(m, *sound, u"VolumeMultiplier") = between(u"MinVolume", u"MaxVolume");
                if (!IsHeard(m, *sound))
                    StartSound(m, state, *sound);
            }
        }

        // 82C68B90
        void TickSqueak(ScriptMachine& m, EngineState& state, ScriptObject& squeak, float seconds)
        {
            uint8_t &now = Field<uint8_t>(m, squeak, u"CurrentState"), &next = Field<uint8_t>(m, squeak, u"DesiredState");
            float &speed = Field<float>(m, squeak, u"CurrentSpeed"), &left = Field<float>(m, squeak, u"StopTimer");
            const auto fade = [&] {
                for (const char16_t* name : kSqueaks_)
                    if (ScriptObject* sound = m.Use(Field<ScriptObject*>(m, squeak, name)))
                        FadeSoundOut(m, state, *sound, 0.1f, 0.0f);
            };
            const auto go = [&] { SqueakAt(m, state, squeak, speed = Field<float>(m, squeak, u"DesiredSpeed")); };
            if (next != now)
            {
                if (next == kSqueaks)
                {
                    for (const auto& [name, cue] : { std::pair(u"HighSpeedSound", u"HighSpeedSoundCue"), std::pair(u"LowSpeedSound", u"LowSpeedSoundCue") })
                        if (ScriptObject*& sound = Field<ScriptObject*>(m, squeak, name); !sound) // 82C68E08
                        {
                            ScriptObject* made = MakeSound(m, state, Field<ScriptObject*>(m, squeak, cue), Field<ScriptObject*>(m, squeak, u"Owner"), false, true);
                            if (made)
                                for (const char16_t* flag : { u"bUseOwnerLocation", u"bStopWhenOwnerDestroyed", u"bAllowSpatialization" })
                                    Field<bool>(m, *made, flag) = true;
                            else
                                m.Warn("a door that squeaks without a sound");
                            Field<ScriptObject*>(m, squeak, name) = made;
                        }
                    go();
                }
                else if (next == kEnding)
                    left = Field<float>(m, squeak, u"StopTimeInterval");
                else if (next == kSilent)
                    fade(), speed = 0.0f;
                now = next;
            }
            else if (now == kSqueaks)
                go();
            else if (now == kEnding)
            {
                left -= seconds;
                if (left > 0.0f)
                    return;
                left = 0.0f;
                fade();
                now = next = kSilent;
            }
            else if (now == kSilent)
            {
                const auto over = [&](const char16_t* name) {
                    ScriptObject* sound = m.Use(Field<ScriptObject*>(m, squeak, name));
                    return sound && !IsHeard(m, *sound);
                };
                if (over(kSqueaks_[0]) || over(kSqueaks_[1]))
                    for (const char16_t* name : kSqueaks_)
                        if (ScriptObject* sound = Field<ScriptObject*>(m, squeak, name))
                        {
                            HaltSound(m, state, *sound);
                            DetachFromAny(m, state, *sound);
                            Field<ScriptObject*>(m, squeak, name) = nullptr;
                        }
            }
        }

        // 82B93FB0, as a door asks: whether somebody else who lives is within a distance
        bool IsSomebodyNear(ScriptMachine& m, const EngineState& state, const Vector& place, const ScriptObject* but, float distance)
        {
            for (ScriptObject* one = Field<ScriptObject*>(m, *WorldInfo(state), u"PawnList"); one; one = Field<ScriptObject*>(m, *one, u"NextPawn"))
            {
                const Vector at = Field<Vector>(m, *one, u"Location");
                const float x = at.x - place.x, y = at.y - place.y, z = at.z - place.z;
                if (one == but || (MulAdd(y, y, MulAdd(z, z, x * x)) > distance * distance && distance != -1.0f))
                    continue;
                if (Is(m, *one, u"SHGame.SHPawn") && Field<int32_t>(m, *one, u"Health") > 0)
                    return true;
            }
            return false;
        }

        constexpr const char16_t* kSaved[] = { u"UsedByPlayer", u"AllowCheck", u"AllowPeek", u"AllowOpen", u"AllowClose", u"AllowLock", u"AllowUnlock", u"OpenToMin" };

        ScriptObject& SavedIn(ScriptMachine& m, ScriptObject* what)
        {
            ScriptObject* data = As(m, what, u"SHGame.DoorSaveData");
            if (!data)
                throw ScriptError("a door that is saved as something else");
            return *data;
        }
        void Save(ScriptMachine& m, ScriptObject& door, ScriptObject* to) // 82B2B990
        {
            ScriptObject& data = SavedIn(m, to);
            for (const char16_t* name : kSaved)
                Field<bool>(m, data, name) = Field<bool>(m, door, name);
            Field<uint8_t>(m, data, u"LockState") = LockOf(m, door), Field<uint8_t>(m, data, u"WingState") = WingOf(m, door);
        }
        void Load(ScriptMachine& m, EngineState& state, ScriptObject& door, ScriptObject* from) // 82B2B828
        {
            ScriptObject& data = SavedIn(m, from);
            for (const char16_t* name : kSaved)
                Field<bool>(m, door, name) = Field<bool>(m, data, name);
            LockOf(m, door) = Field<uint8_t>(m, data, u"LockState"), WingOf(m, door) = Field<uint8_t>(m, data, u"WingState");
            if (WingOf(m, door) >= kAjar)
                return;
            // 82B271D8
            ScriptObject* const mesh = MeshOf(m, door);
            const ScriptName name = Field<ScriptName>(m, door, u"NodeName");
            if (!mesh)
                return m.Warn("a door that cannot be put in its place without a mesh");
            if (ScriptObject* list = ListOf(m, state, mesh, name))
                PutAtEnd(m, state, *mesh, *list, (IsOpen(m, door) ? kOpens : kStaysClosed) + Side(m, door));
        }
    }

    void TickDoor(ScriptMachine& m, EngineState& state, ScriptObject& door, float seconds)
    {
        ScriptObject* const squeak = m.Use(Field<ScriptObject*>(m, door, u"SoundEffectDoorPeek"));
        if (!squeak)
            throw NotWritten("a door without what squeaks");
        TickSqueak(m, state, *squeak, seconds);
        if (Field<bool>(m, door, u"IsPeeking")) // whoever looks through it says how fast it moves, each frame anew
        {
            m.Warn("a door that is looked through");
            Field<float>(m, *squeak, u"DesiredSpeed") = 0.0f;
            return;
        }
        if (!Field<bool>(m, door, u"Autoclose") || !IsOpen(m, door))
            return;
        ScriptObject* const player = Player(m, state);
        float& left = Field<float>(m, door, u"AutocloseTimer");
        if (!player || (left -= seconds) > 0.0f)
            return;
        const Vector &here = Field<Vector>(m, door, u"Location"), &there = Field<Vector>(m, *player, u"Location");
        const float x = here.x - there.x, y = here.y - there.y, z = here.z - there.z, distance = Field<float>(m, door, u"AutoCloseDist");
        if (!(MulAdd(y, y, MulAdd(z, z, x * x)) < distance * distance) && !IsSomebodyNear(m, state, here, player, distance) && Close(m, state, door))
            Move(m, state, door, kCloses + Side(m, door));
        left = Field<float>(m, door, u"AutocloseTimeout");
    }

    bool IsDoorOpen(ScriptMachine& m, ScriptObject& door) { return IsOpen(m, door); }

    void InitDoor(ScriptMachine& m, EngineState& state, ScriptObject& door)
    {
        constexpr int32_t kQuarter = 16383; // nearly a quarter of a turn
        constexpr Vector kUp{ 0.0f, 0.0f, 1.0f };
        KeepInSaves(m, state, door, u"SHGame.DoorSaveData");
        const auto part = [&](ScriptObject& of, const char16_t* name) -> ScriptObject*& { return Field<ScriptObject*>(m, of, name); };
        const auto needed = [&](ScriptObject* one) -> ScriptObject& { return one ? *m.Use(one) : throw ScriptError("a door without a part that it needs to begin"); };
        for (const char16_t* sound : { u"AudioComponent", u"AudioComponentLatch", u"AudioComponentRelease", u"AudioComponentClose" })
            part(door, sound) = nullptr;
        ScriptObject& squeak = needed(part(door, u"SoundEffectDoorPeek"));
        part(squeak, u"HighSpeedSoundCue") = part(door, u"SoundPeek"), part(squeak, u"LowSpeedSoundCue") = part(door, u"SoundPeekLoop"), part(squeak, u"Owner") = &door;
        for (const char16_t* none : { u"StopTimer", u"CurrentSpeed", u"DesiredSpeed" })
            Field<float>(m, squeak, none) = 0.0f;
        Field<uint8_t>(m, squeak, u"CurrentState") = Field<uint8_t>(m, squeak, u"DesiredState") = kSilent;
        ScriptObject& mesh = needed(MeshOf(m, door));
        BeginNode(m, state, mesh, needed(part(mesh, u"Animations")));
        FindMoments(m, state, door);

        // Where its leaf goes: a step to the side of where it stands, as it sees it itself
        const Matrix to_world = ActorToWorld(m, door), from_world = WorldToActor(m, door);
        const auto &w = from_world.m, &t = to_world.m;
        const Vector at = Field<Vector>(m, door, u"Location");
        const float x = MulAdd(at.x, w[0][0], MulAdd(w[2][0], at.z, w[1][0] * at.y)) + w[3][0], y = MulAdd(w[1][1], at.y, MulAdd(w[0][1], at.x, w[2][1] * at.z)) + w[3][1] - 1.0f,
                    z = MulAdd(w[1][2], at.y, MulAdd(w[0][2], at.x, w[2][2] * at.z)) + w[3][2];
        const Vector centre{ MulAdd(t[1][0], y, MulAdd(t[0][0], x, t[2][0] * z)) + t[3][0] - at.x, MulAdd(t[0][1], x, MulAdd(t[2][1], z, t[1][1] * y)) + t[3][1] - at.y,
                             MulAdd(t[0][2], x, MulAdd(t[2][2], z, t[1][2] * y)) + t[3][2] - at.z };
        Field<Vector>(m, door, u"DirCenter") = centre;
        Field<Vector>(m, door, u"DirOpenMin") = Field<Vector>(m, door, u"DirNormal") = TurnedAbout(centre, -kQuarter, kUp);
        Field<Vector>(m, door, u"DirOpenMax") = TurnedAbout(centre, kQuarter, kUp);

        const ScriptName bone = Field<ScriptName>(m, door, u"BoneName");
        const ScriptObject* const shape = part(mesh, u"SkeletalMesh");
        Field<int32_t>(m, door, u"DoorBoneIndex") = bone != ScriptName{} && shape ? BoneNamed(state, shape, bone) : -1;
        ScriptArray& fixed = Field<ScriptArray>(m, door, u"BonesToFix");
        ResizeArray(ElementOf(m, door, u"BonesToFix"), fixed, 0), ResizeArray(ElementOf(m, door, u"BonesToFix"), fixed, 1);
        *reinterpret_cast<ScriptName*>(fixed.data) = bone;
        SetCollisionType(m, state, door, 2);

        switch (const uint8_t wing = Field<uint8_t>(m, door, u"DefaultWingState"); wing)
        {
        case kOpenToMin:
        case kOpenToMax:
        {
            const bool to_min = wing == kOpenToMin;
            WingOf(m, door) = kClosed;
            if (LockOf(m, door) == kLocked)
                m.Warn("a door that is open and locked");
            else
            {
                Tell(m, state, door, u"SHGame.SeqEvent_Door_Open");
                WingOf(m, door) = wing;
                if (Field<bool>(m, door, u"Autoclose"))
                    Field<float>(m, door, u"AutocloseTimer") = Field<float>(m, door, u"AutocloseTimeout");
            }
            Open(m, state, door, to_min, true);
            break;
        }
        case kClosed:
            WingOf(m, door) = kClosed;
            Go(m, state, door, 0.0f, false, false);
            Follow(m, state, door, true);
            break;
        case kAjar:
            WingOf(m, door) = kClosed;
            Peek(m, state, door);
            break;
        }
        switch (const uint8_t lock = Field<uint8_t>(m, door, u"DefaultLockState"); lock)
        {
        case kLocked:
            LockOf(m, door) = kUnlocked;
            Turn(m, state, door, kLocked, false);
            break;
        case kUnlocked:
        case 2:
            LockOf(m, door) = lock;
            break;
        }

        TickTree(m, state, mesh, 0.0f);
        PoseMesh(m, state, mesh, 0.0f);
        EnterInteractions(m, state, door);
        Field<bool>(m, door, u"IsPeeking") = false;
        SetPhysics(m, state, door, 0);
        WakeBodies(m, state, mesh, false); // function 452
    }

    void SwitchDoors(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        const auto each = [&](const auto& what) {
            for (int32_t i = 0; i < Field<ScriptArray>(m, op, u"Targets").count; i++)
                if (ScriptObject* door = As(m, At(Field<ScriptArray>(m, op, u"Targets"), i), u"SHGame.Door"))
                    what(*door);
        };
        for (int32_t i = 0; i < std::min(Links(m, op, u"InputLinks").count, 4); i++)
        {
            if (!HasImpulse(m, op, i))
                continue;
            if (i == 0)
                each([&](ScriptObject& door) {
                    const bool to_min = Field<uint8_t>(m, op, u"OpenType") == 0;
                    if (WingOf(m, door) != kClosed)
                        return;
                    if (LockOf(m, door) == kLocked)
                        m.Warn("a locked door opens only with its animation");
                    else
                    {
                        Tell(m, state, door, u"SHGame.SeqEvent_Door_Open");
                        m.Warn("a door opens");
                        WingOf(m, door) = to_min ? kOpenToMin : kOpenToMax;
                        if (Field<bool>(m, door, u"Autoclose"))
                            Field<float>(m, door, u"AutocloseTimer") = Field<float>(m, door, u"AutocloseTimeout");
                    }
                    Open(m, state, door, to_min);
                });
            else if (i == 1)
                each([&](ScriptObject& door) {
                    if (Close(m, state, door))
                        Move(m, state, door, kCloses + Side(m, door));
                });
            else
                each([&](ScriptObject& door) { Turn(m, state, door, i == 2 ? kLocked : kUnlocked, !Field<bool>(m, op, u"Silent")); });
        }
        CallTargets(m, state, op);
    }

    int32_t PictureOfDoor(ScriptMachine& m, EngineState& state, ScriptObject& door, bool even_not_used)
    {
        if (!CanInteract(m, state, door))
            return IsOpen(m, door) ? 0 : 4;
        const bool used = Field<bool>(m, door, u"UsedByPlayer");
        if (!used && !even_not_used)
            return 0;
        return IsOpen(m, door) ? 2 : LockOf(m, door) == kLocked ? 3 : IsImpassable(m, door) ? 4 : used;
    }

    Vector MiddleOfDoor(ScriptMachine& m, const EngineState& state, ScriptObject& door)
    {
        ScriptObject* const component = MeshOf(m, door);
        if (!component)
            throw NotWritten("the place of a door without a mesh");
        ScriptObject* const mesh = Field<ScriptObject*>(m, *component, u"SkeletalMesh");
        for (const char16_t* name : { u"DoorIcon", u"DoorSocketCenter" })
            if (ScriptObject* point = SocketNamed(m, mesh, name))
                return BesideDoor(m, state, *component, Field<Vector>(m, *point, u"RelativeLocation"));
        const Matrix bone = BoneInWorld(m, *component, Field<int32_t>(m, door, u"DoorBoneIndex"));
        return { bone.m[3][0], bone.m[3][1], bone.m[3][2] };
    }

    Vector IconOfDoor(ScriptMachine& m, const EngineState& state, ScriptObject& door)
    {
        ScriptObject* const component = MeshOf(m, door);
        ScriptObject* const icon = component ? SocketNamed(m, Field<ScriptObject*>(m, *component, u"SkeletalMesh"), u"DoorIcon") : nullptr;
        if (!icon)
            return MiddleOfDoor(m, state, door);
        const Vector &at = Field<Vector>(m, door, u"Location"), &centre = Field<Vector>(m, door, u"DirCenter");
        const float out = Field<Vector>(m, *icon, u"RelativeLocation").y;
        return { at.x + -centre.x * out, at.y + -centre.y * out, at.z + -centre.z * out };
    }

    bool DoorOpensToMin(ScriptMachine& m, ScriptObject& door, ScriptObject* person) { return OpensToMin(m, door, person); }
    bool IsAtDoorHandle(ScriptMachine& m, const EngineState& state, ScriptObject& door, const Vector& who) { return IsAtHandle(m, state, door, who); }
    uint8_t SideToCloseDoor(ScriptMachine& m, ScriptObject& door, ScriptObject* person)
    {
        const bool to_min = OpensToMin(m, door, person);
        return Field<bool>(m, door, u"OpenToMin") ? (to_min ? 4 : 1) : (to_min ? 2 : 3);
    }

    bool IsDoorLocked(ScriptMachine& m, ScriptObject& door) { return LockOf(m, door) == kLocked; }
    void MoveDoor(ScriptMachine& m, EngineState& state, ScriptObject& door, float progress) { Go(m, state, door, progress, true, true); }
    void CheckDoor(ScriptMachine& m, EngineState& state, ScriptObject& door) { Check(m, state, door); }
    void CloseDoor(ScriptMachine& m, EngineState& state, ScriptObject& door) { Close(m, state, door); }
    void TurnLock(ScriptMachine& m, EngineState& state, ScriptObject& door, bool locks, bool sounds) { Turn(m, state, door, locks ? kLocked : kUnlocked, sounds); }
    void ShutDoorQuietly(ScriptMachine& m, EngineState& state, ScriptObject& door)
    {
        Go(m, state, door, 0.0f, true, false);
        if (bool& known = Field<bool>(m, door, u"NotifiesInited"); !known)
            FindMoments(m, state, door), known = true;
    }
    void SoundOfLock(ScriptMachine& m, EngineState& state, ScriptObject& door, bool locks) { Play(m, state, door, Field<ScriptObject*>(m, door, locks ? u"SoundLock" : u"SoundUnlock")); }
    void LookThroughDoor(ScriptMachine& m, EngineState& state, ScriptObject& door, bool begins)
    {
        if (begins)
            StartPeeking(m, state, door);
        else
            StopPeeking(m, door);
    }

    bool IsReadyBehindDoor(ScriptMachine& m, EngineState& state, ScriptObject& door)
    {
        ScriptObject* const info = WorldInfo(state);
        if (!info)
            throw ScriptError("a door without a world");
        // 8269FE78: the parts of the world, and whether they can be seen. It leaves out one that is called like the world itself; there is none.
        std::vector<std::pair<std::u16string, bool>> known;
        const ScriptArray& parts = Field<ScriptArray>(m, *info, u"StreamingLevels");
        for (int32_t i = 0; i < parts.count; i++)
        {
            ScriptObject* const part = At(parts, i);
            if (!part || (Is(m, *part, u"Engine.LevelStreamingAlwaysLoaded") && Field<bool>(m, *part, u"bIsProceduralBuildingLODLevel")))
                continue;
            const ScriptName name = Field<ScriptName>(m, *part, u"PackageName");
            if (name == ScriptName{})
                continue;
            const ScriptObject* const level = Field<bool>(m, *part, u"bHasUnloadRequestPending") ? nullptr : Field<ScriptObject*>(m, *part, u"LoadedLevel");
            known.push_back({ Folded(m.World().Names().Text(name)), level && std::ranges::any_of(state.levels, [&](const Level& l) { return l.object == level && !l.leaving; }) });
        }
        if (ScriptObject* engine = As(m, state.engine, u"Engine.GameEngine"))
        {
            const ScriptArray& coming = Field<ScriptArray>(m, *engine, u"LevelsToLoadForPendingMapChange");
            for (int32_t i = 0; i < coming.count; i++)
                known.push_back({ Folded(m.World().Names().Text(reinterpret_cast<const ScriptName*>(coming.data)[i])), false });
        }
        const ScriptArray& behind = Field<ScriptArray>(m, door, u"StreamingLevels");
        for (int32_t i = 0; i < behind.count; i++)
        {
            const std::u16string name = Folded(reinterpret_cast<const std::u16string*>(behind.data)[i]);
            bool found = false;
            for (const auto& [part, there] : known)
                if (part == name)
                {
                    if (!there)
                        return false;
                    found = true;
                }
            if (!found)
                m.Warn("a door with a part of the world behind it that is none");
        }
        return true;
    }

    void SoundOfDoor(ScriptMachine& m, EngineState& state, ScriptObject& door, ScriptName what)
    {
        // 82B2A180. A door that has no such sound still gets what would play it.
        static constexpr std::array<const char16_t*, 3> kSounds[] = { { u"PlayDoorCheck", u"Check", u"SoundCheck" }, { u"PlayDoorClose", u"Close", u"SoundClose" }, { u"PlayDoorLatch", u"Latch", u"SoundLatch" },
            { u"PlayDoorLock", u"Lock", u"SoundLock" }, { u"PlayDoorOpen", u"Open", u"SoundOpen" }, { u"PlayDoorSlam", u"Slam", u"SoundSlam" }, { u"PlayDoorRelease", u"Release", u"SoundRelease" },
            { u"PlayDoorUnlock", u"Unlock", u"SoundUnlock" } };
        const std::u16string text = Folded(m.World().Names().Text(what));
        ScriptObject* cue = nullptr;
        for (const auto& [name, short_name, sound] : kSounds)
            if (text == Folded(name) || text == Folded(short_name))
                cue = Field<ScriptObject*>(m, door, sound);
        Play(m, state, door, cue);
    }

    void DoorHearsNote(ScriptMachine& m, EngineState& state, ScriptObject& door, ScriptName what)
    {
        if (Field<ScriptName>(m, door, u"NodeName") == ScriptName{})
            return;
        SoundOfDoor(m, state, door, what);
        const auto is = [&](const char16_t* name) { return what == m.NameFrom(name); };
        if (is(u"NotifyOpenStart"))
            Move(m, state, door, kOpens + Side(m, door));
        else if (is(u"NotifyPeekStart"))
            Move(m, state, door, kPeeks + Side(m, door));
        else if (is(u"NotifyOpenFromPeekStart"))
        {
            Move(m, state, door, kOpensFurther + Side(m, door));
            WingOf(m, door) = Side(m, door) ? kOpenToMax : kOpenToMin;
            if (Field<bool>(m, door, u"Autoclose"))
                Field<float>(m, door, u"AutocloseTimer") = Field<float>(m, door, u"AutocloseTimeout");
        }
        else if (is(u"NotifyUnpeekStart"))
            Move(m, state, door, kPeeksNoMore + Side(m, door));
        else
            for (int32_t i = 0; const char16_t* side : { u"NotifyCloseFrontLeft", u"NotifyCloseFrontRight", u"NotifyCloseBackLeft", u"NotifyCloseBackRight" })
            {
                if (is(side))
                    return Move(m, state, door, kClosesFrom + i);
                i++;
            }
    }

    void RegisterDoors(ScriptMachine& machine, EngineState& state)
    {
        const auto add = [&](const std::u16string& name, auto what) { machine.Register(u"SHGame.Door." + name, [&state, what](NativeCall& call) { what(call, call.machine, state, *call.self); }); };
        add(u"CanInteract", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& door) { call.Return(CanInteract(m, s, door)); });
        add(u"StartPeeking", [](NativeCall&, ScriptMachine& m, EngineState& s, ScriptObject& door) { StartPeeking(m, s, door); });
        add(u"StopPeeking", [](NativeCall&, ScriptMachine& m, EngineState&, ScriptObject& door) { StopPeeking(m, door); });
        add(u"IsOpen", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(IsOpen(m, door)); });
        add(u"IsLocked", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(LockOf(m, door) == kLocked); }); // 82B28F70
        add(u"IsImpassable", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(IsImpassable(m, door)); });
        add(u"WasUsedByPlayer", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(bool(Field<bool>(m, door, u"UsedByPlayer"))); });      // 82B29018
        add(u"WasSeenByPlayer", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(bool(Field<bool>(m, door, u"PlayerInteracted"))); });  // 82B29028
        add(u"Check", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& door) { call.Return(Check(m, s, door)); });
        add(u"Peek", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& door) { call.Return(Peek(m, s, door)); });
        add(u"Lock", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& door) { call.Return(Turn(m, s, door, kLocked, call.Get<bool>(0))); });
        add(u"Unlock", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& door) { call.Return(Turn(m, s, door, kUnlocked, call.Get<bool>(0))); });
        add(u"ShouldOpenToMin", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(OpensToMin(m, door, call.Get<ScriptObject*>(0))); });
        add(u"SetAnimationProgress", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& door) { Go(m, s, door, call.Get<float>(0), call.Get(1, false), call.Get(2, false)); });
        add(u"GetAnimationProgress", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(float(Field<float>(m, door, u"AnimationProgress"))); }); // 82B27958
        add(u"GetCloseDefinition", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { call.Return(SideToCloseDoor(m, door, call.Get<ScriptObject*>(0))); });
        add(u"Save", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& door) { Save(m, door, call.Get<ScriptObject*>(0)); });
        add(u"Load", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& door) { Load(m, s, door, call.Get<ScriptObject*>(0)); });
        // VERIFIED_NOOP: 82A0BD40 is a single blr.
        add(u"OnAudioFinished", [](NativeCall&, ScriptMachine&, EngineState&, ScriptObject&) {});
    }
}
