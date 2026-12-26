// Steps about people and the scene around them: whether the player looks at something, switching people on and off, and small ones.

#include "ai_orders.h"
#include "components.h"
#include "level_steps.h"
#include "player_camera.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "text.h"

#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject* PawnOf(ScriptMachine& m, ScriptObject* controller) { return controller ? Field<ScriptObject*>(m, *controller, u"Pawn") : nullptr; }

        // 8234FF38: where something turned like this looks
        Vector Ahead(const Rotator& turn)
        {
            const Matrix axes = Matrix::FromRotationAndOrigin(turn, {});
            return { axes.m[0][0], axes.m[0][1], axes.m[0][2] };
        }

        enum class From : uint8_t // SeqCond_PlayerInRange.E_DirectionSpecifier
        {
            CameraOrLamp,
            Camera,
            Person,
            Capture, // a camera that shows its picture somewhere in the level
            Lamp,
            UVLamp,
        };

        // Whether a place is close enough and in front: below one distance within one angle, below another within another. 82B145A0,
        // and 82B14398 for `flat`: the height counts only by itself.
        bool IsInRange(const Members& range, const Vector& what, const Vector& eye, const Vector& ahead, bool flat)
        {
            const float x = what.x - eye.x, y = what.y - eye.y, z = what.z - eye.z;
            if (flat && std::fabs(z) > range.Get<float>(u"m_MaxDistZ"))
                return false;
            const auto one = [](float length, Vector v) -> Vector {
                if (length == 1.0f)
                    return v;
                if (length < 0x1.5798eep-27f)
                    return {};
                const float by = float(1.0 / std::sqrt(double(length)));
                return { v.x * by, v.y * by, v.z * by };
            };
            const float far_flat = MulAdd(y, y, x * x), distance = flat ? far_flat : MulAdd(z, z, far_flat);
            const float length = flat ? MulAdd(ahead.x, ahead.x, ahead.y * ahead.y) : MulAdd(ahead.z, ahead.z, MulAdd(ahead.x, ahead.x, ahead.y * ahead.y));
            const Vector way = one(distance, { x, y, flat ? 0.0f : z }), look = one(length, { ahead.x, ahead.y, flat ? 0.0f : ahead.z });
            float same = flat ? MulAdd(way.y, look.y, way.x * look.x) : MulAdd(way.x, look.x, MulAdd(way.z, look.z, way.y * look.y));
            same = same < -1.0f ? -1.0f : !(same < 1.0f) ? 1.0f : same;
            const float angle = float(Acos(same)) * 0x1.ca5dc2p+5f;
            const float close = range.Get<float>(u"m_1stDistXY"), distant = range.Get<float>(u"m_2ndDistXY");
            if (distance < close * close)
                return angle < range.Get<float>(u"m_1stDefAngle") * 0.5f;
            return distance < distant * distant && angle < range.Get<float>(u"m_2ndDefAngle") * 0.5f;
        }

        // 82C25A88: the player's lamp for traces, and whether it is in the hand
        ScriptObject* LampOf(ScriptMachine& m, ScriptObject& player, bool& in_hand)
        {
            const auto lamp = [&](ScriptObject* thing) { return As(m, thing, u"SHGame.SHInventory_GadgetFlashUV"); };
            if (ScriptObject* hands = Field<ScriptObject*>(m, player, u"m_InventoryController"))
            {
                const ScriptArray& held = Field<ScriptArray>(m, *hands, u"m_AttachPoints");
                if (held.count > 0)
                    if (ScriptObject* one = lamp(InList(m, *hands, u"m_AttachPoints", held, 0).Get<ScriptObject*>(u"m_Item")))
                    {
                        in_hand = true;
                        return one;
                    }
            }
            if (ScriptObject* bag = Field<ScriptObject*>(m, player, u"m_InventoryManager"))
            {
                const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
                for (int32_t i = 0; i < slots.count; i++)
                    if (ScriptObject* one = lamp(InList(m, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item")))
                        return one;
            }
            return nullptr;
        }

        // 82B026B8, 82712090: where the lamp's light comes from. Without a mark for it on the mesh that is nowhere.
        void LightOf(ScriptMachine& m, EngineState& state, ScriptObject& lamp, Vector& place, Vector& ahead)
        {
            place = {}, ahead = Ahead({});
            ScriptObject* component = Field<ScriptObject*>(m, lamp, u"m_Mesh");
            if (!component)
                throw NotWritten("a lamp without a mesh");
            ScriptObject* mesh = Field<ScriptObject*>(m, *component, u"SkeletalMesh");
            if (!mesh)
                return;
            const ScriptName name = m.NameFrom(u"ConeAndLight");
            const ScriptArray& sockets = Field<ScriptArray>(m, *mesh, u"Sockets");
            for (int32_t i = 0; i < sockets.count; i++)
                if (ScriptObject* socket = At(sockets, i); socket && Field<ScriptName>(m, *socket, u"SocketName") == name)
                {
                    const int32_t bone = BoneNamed(state, mesh, Field<ScriptName>(m, *socket, u"BoneName"));
                    if (bone < 0)
                        return;
                    const Matrix at = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *socket, u"RelativeRotation"), Field<Vector>(m, *socket, u"RelativeLocation")) * BoneInWorld(m, *component, bone);
                    place = { at.m[3][0], at.m[3][1], at.m[3][2] }, ahead = Ahead(at.ToRotator());
                    return;
                }
        }

        // 82C0B890: Player or Capture2D is who has to look at Object.
        void StartLooking(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            ScriptObject* const who = targets.count ? At(targets, 0) : nullptr;
            ScriptObject *&player = Field<ScriptObject*>(m, op, u"Player"), *&capture = Field<ScriptObject*>(m, op, u"Capture2D");
            ScriptObject *const controller = As(m, who, u"Engine.Controller"), *const camera = As(m, who, u"Engine.SceneCapture2DActor");
            if (controller)
                player = As(m, PawnOf(m, controller), u"SHGame.SHPlayerPawn");
            else if (camera)
                capture = camera;
            if ((!controller && !camera) || (!player && !capture) || !Field<ScriptObject*>(m, op, u"Object"))
            {
                m.Warn(!controller && !camera ? "PlayerInRange: nobody who could look" : "PlayerInRange: nobody who looks, or nothing to look at");
                return FireIf(m, op, 3);
            }
            Field<bool>(m, op, u"StopLinkCalled") = false;
            if (HasImpulse(m, op, 0))
            {
                Field<bool>(m, op, u"CheckEnabled") = true, Field<bool>(m, op, u"InRange") = false;
                Field<float>(m, op, u"Time") = Field<float>(m, op, u"CheckInterval") = 0.0f;
            }
            else if (HasImpulse(m, op, 1))
                Field<bool>(m, op, u"StopLinkCalled") = true, Field<bool>(m, op, u"CheckEnabled") = false;
        }

        // How far between its widest and its narrowest view a camera is, against the step's own number
        bool IsZoomed(float view, float least, float most, float ratio) { return !((1.0f - (view - least) / (most - least)) * 100.0f < ratio); }

        // 82C0BA08: whether the step ends now
        bool GoOnLooking(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds)
        {
            bool &enabled = Field<bool>(m, op, u"CheckEnabled"), &in_range = Field<bool>(m, op, u"InRange");
            float &time = Field<float>(m, op, u"Time"), &wait = Field<float>(m, op, u"CheckInterval");
            const float needed = Field<float>(m, op, u"LookAtTime");
            const auto go_on = [&] {
                if (in_range)
                    time += seconds;
                return !(time < needed);
            };
            if (HasImpulse(m, op, 1))
                Field<bool>(m, op, u"StopLinkCalled") = true, enabled = false;
            if (!enabled)
                return true;
            if (wait > 0.0f)
            {
                wait -= seconds;
                return go_on();
            }
            const From from = Field<From>(m, op, u"DirectionSpecifier");
            ScriptObject*& player = Field<ScriptObject*>(m, op, u"Player");
            ScriptObject* const capture = Field<ScriptObject*>(m, op, u"Capture2D");
            if (from != From::Capture)
            {
                const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
                ScriptObject* controller = targets.count ? As(m, At(targets, 0), u"Engine.Controller") : nullptr;
                if (!controller)
                    throw NotWritten("looking without a controller");
                player = As(m, PawnOf(m, controller), u"SHGame.SHPlayerPawn");
            }
            if (!player && !capture)
            {
                enabled = false;
                return true;
            }
            const float interval = 0x1.333334p-2f;
            wait = needed - interval >= 0.0f ? interval : needed;

            const bool must_zoom = Field<bool>(m, op, u"MustZoom");
            ScriptObject *eye = nullptr; // the camera of the level that the player looks through, or their own
            bool own = false, zoomed = false;
            if (from != From::Capture)
            {
                ScriptObject* controller = player ? As(m, Field<ScriptObject*>(m, *player, u"Controller"), u"Engine.PlayerController") : nullptr;
                ScriptObject* camera = controller ? As(m, Field<ScriptObject*>(m, *controller, u"PlayerCamera"), u"SHGame.SHPlayerCamera") : nullptr;
                if (!camera)
                    throw NotWritten("looking without a camera");
                if (ScriptObject* other = As(m, Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target"), u"SHGame.SHCameraActor"))
                {
                    eye = other;
                    zoomed = IsZoomed(Field<float>(m, *other, u"FOVAngle"), Field<float>(m, *other, u"MinZoomAngle"), Field<float>(m, *other, u"MaxZoomAngle"), Field<float>(m, op, u"ZoomRatio"));
                }
                else
                {
                    eye = camera, own = true;
                    ScriptObject* mode = ActiveMode(m, *camera);
                    if (!mode)
                        throw NotWritten("looking with a camera without a mode");
                    zoomed = Field<ScriptObject*>(m, *mode, u"NormalMode") != nullptr; // so this one is the zoomed one
                }
            }
            else
            {
                ScriptObject* one = As(m, capture, u"SHGame.SHSceneCapture2DActor");
                if (one && Field<bool>(m, *one, u"bEnableFocus"))
                {
                    if (ScriptObject* picture = As(m, Field<ScriptObject*>(m, *one, u"SceneCapture"), u"Engine.SceneCapture2DComponent"))
                        zoomed = IsZoomed(Field<float>(m, *picture, u"FieldOfView"), Field<float>(m, *one, u"FocusMinAngle"), Field<float>(m, *one, u"FocusMaxAngle"), Field<float>(m, op, u"ZoomRatio"));
                }
                else if (must_zoom && !one)
                    m.Warn("PlayerInRange: this camera cannot zoom, but it has to");
            }
            if (must_zoom && !zoomed)
            {
                in_range = false, time = 0.0f;
                return false;
            }

            bool in_hand = false;
            ScriptObject* const lamp = player ? LampOf(m, *player, in_hand) : nullptr;
            const bool lit = lamp && Field<bool>(m, *lamp, u"m_Enabled");
            Vector place, ahead;
            const auto of = [&](ScriptObject* actor) {
                if (!actor)
                    throw NotWritten("looking from nowhere");
                place = Field<Vector>(m, *actor, u"Location"), ahead = Ahead(Field<Rotator>(m, *actor, u"Rotation"));
            };
            switch (from)
            {
            case From::CameraOrLamp:
                if (own && in_hand && lit)
                    LightOf(m, state, *lamp, place, ahead);
                else
                    of(eye);
                break;
            case From::Camera: of(eye); break;
            case From::Person: of(player); break;
            case From::Capture: of(capture); break;
            case From::Lamp:
            case From::UVLamp:
                if (!lit || Field<uint8_t>(m, *lamp, u"LightState") != (from == From::Lamp ? 1 : 2))
                    return false;
                LightOf(m, state, *lamp, place, ahead);
                break;
            default: throw NotWritten("looking from an unknown place");
            }
            ScriptObject* what = Field<ScriptObject*>(m, op, u"Object");
            if (!what)
                throw NotWritten("looking at nothing");
            in_range = IsInRange(Inside(m, op, u"RangeNew"), Field<Vector>(m, *what, u"Location"), place, ahead, from == From::Person);
            if (!in_range)
            {
                // A glimpse is enough to end the step, unless it goes on asking
                const double least = Field<bool>(m, op, u"PlayerGlimpse") ? 0x1.a36e2eb1c432dp-14 : 0.0;
                if (!Field<bool>(m, op, u"ContinuousCheck") && !(double(time) < least) && time < needed)
                {
                    enabled = false;
                    return true;
                }
                time = 0.0f;
            }
            return go_on();
        }

        // 82C0C040
        void EndLooking(ScriptMachine& m, ScriptObject& op)
        {
            const float time = Field<float>(m, op, u"Time");
            const bool looks = Field<ScriptObject*>(m, op, u"Player") || Field<ScriptObject*>(m, op, u"Capture2D");
            FireIf(m, op, Field<bool>(m, op, u"StopLinkCalled") ? 2 : !(time < Field<float>(m, op, u"LookAtTime")) ? 1 : looks ? 0 : 3);
            Field<float>(m, op, u"PublishedTime") = time;
        }

        // 82C10198: people appear and act, or vanish and rest: the targets, or without any those who live around the player
        void SwitchPeople(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            const ScriptArray& people = Field<ScriptArray>(m, op, u"PawnList");
            ResizeArray(ElementOf(m, op, u"PawnList"), Field<ScriptArray>(m, op, u"PawnList"), 0);
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            const auto person = [&](ScriptObject* o) { return As(m, o, u"SHGame.SHPawn"); };
            if (targets.count == 0)
            {
                ScriptObject* player = nullptr;
                for (ScriptObject* one : Players(m, state))
                    if (!player && Is(m, *one, u"SHGame.SHPlayerController"))
                        player = person(PawnOf(m, one));
                if (!player)
                    return FireIf(m, op, 1);
                const Vector centre = Field<Vector>(m, *player, u"Location"); // 82B93FB0
                const float radius = Field<float>(m, op, u"Radius");
                for (ScriptObject* one = Field<ScriptObject*>(m, *WorldInfo(state), u"PawnList"); one; one = Field<ScriptObject*>(m, *one, u"NextPawn"))
                {
                    const Vector at = Field<Vector>(m, *one, u"Location");
                    const float x = at.x - centre.x, y = at.y - centre.y, z = at.z - centre.z;
                    if (one == player || (MulAdd(y, y, MulAdd(z, z, x * x)) > radius * radius && radius != -1.0f))
                        continue;
                    if (person(one) && Field<int32_t>(m, *one, u"Health") > 0)
                        Append(m, op, u"PawnList", one);
                }
            }
            for (int32_t i = 0; i < targets.count; i++)
            {
                ScriptObject* one = person(At(targets, i));
                if (!one)
                    one = person(PawnOf(m, As(m, At(targets, i), u"Engine.Controller")));
                if (one)
                    Append(m, op, u"PawnList", one);
            }
            if (people.count > 0)
            {
                bool& on = Field<bool>(m, op, u"bSetOn");
                on = HasImpulse(m, op, 0) || (!HasImpulse(m, op, 1) && !on);
                for (int32_t i = 0; i < people.count; i++)
                {
                    ScriptObject& one = *At(people, i);
                    ScriptObject* mesh = Field<ScriptObject*>(m, one, u"Mesh");
                    if (!mesh)
                        throw NotWritten("switching a person without a mesh");
                    Field<bool>(m, *mesh, u"bCastHiddenShadow") = on;
                    if (Field<bool>(m, one, u"bHidden") == on)
                    {
                        Field<bool>(m, one, u"bHidden") = !on, Field<bool>(m, one, u"bNetDirty") = true;
                        MarkActor(m, state, one, Change::Everything);
                    }
                    ScriptObject& request = MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlSetAI"); // 82B128C8
                    Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr;
                    Field<bool>(m, request, u"m_Value") = on;
                    GiveOrder(m, one, request);
                    Field<bool>(m, one, u"m_DoNotTick") = !on;
                    SetCollisionType(m, state, one, on ? Field<uint8_t>(m, op, u"CollisionType") : 1);
                }
            }
            FireIf(m, op, 0);
        }

        // 82B1CF08: which of its parts a place where people do something uses. Not while somebody is there.
        bool ChoosePart(ScriptMachine& m, ScriptObject& place, int32_t part)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, place, u"m_CompList");
            if (part < 0 || part >= parts.count || Field<ScriptObject*>(m, place, u"m_CurrInteraction"))
                return false;
            int32_t& now = Field<int32_t>(m, place, u"m_ActiveCompIndex");
            if (now != part && (now < 0 || now >= parts.count))
                throw NotWritten("a place for people without a part in use");
            now = part; // the parts' functions 296 and 292 have nothing against it
            return true;
        }

        void ChooseParts(ScriptMachine& m, ScriptObject& op) // 82C12E38
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            bool all = true;
            for (int32_t i = targets.count; i-- > 0;)
                if (ScriptObject* place = As(m, At(targets, i), u"SHGame.ActionPoint2"))
                    all = ChoosePart(m, *place, Field<int32_t>(m, op, u"m_CompIndex")) && all;
            FireIf(m, op, all ? 0 : 1);
        }

        void LookForWords(ScriptMachine& m, ScriptObject& op) // 82C0C230, 82C0C2A8
        {
            for (int32_t i = 0; i < Outputs(m, op); i++)
                Output(m, op, i).Get<bool>(u"bHasImpulse") = false;
            const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups");
            const auto fire = [&](const std::u16string& name) { // 82BFA610: the first output of that name in the first group
                if (!groups.count)
                    return;
                const Members group = InList(m, op, u"Groups", groups, 0);
                const int32_t first = group.Get<int32_t>(u"m_OLinkFirst"), count = group.Get<int32_t>(u"m_OLinksNum");
                for (int32_t i = first; i < first + count; i++)
                    if (Folded(Output(m, op, i).Get<std::u16string>(u"LinkDesc")) == Folded(name))
                        return FireIf(m, op, i);
            };
            const ScriptArray &known = Field<ScriptArray>(m, op, u"Keywords"), &wanted = Field<ScriptArray>(m, op, u"UserKeywords");
            const auto word = [](const ScriptArray& list, int32_t i) { return reinterpret_cast<const ScriptName*>(list.data)[i]; };
            bool any = false;
            for (int32_t i = 0; i < wanted.count; i++)
                for (int32_t k = 0; k < known.count; k++)
                    if (word(known, k) == word(wanted, i))
                    {
                        fire(m.World().Names().Text(word(wanted, i)));
                        any = true;
                        break;
                    }
            if (!any)
                fire(u"No match!");
        }

        bool WaitForTexts(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82C71F48
        {
            int32_t& waited = Field<int32_t>(m, op, u"TicksWaited");
            if (state.texts_on_the_way > 0)
            {
                waited = 0;
                return false;
            }
            if (++waited < Field<int32_t>(m, op, u"TicksToWait"))
                return false;
            FireIf(m, op, 0);
            return true;
        }
    }

    bool ActivateSceneStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82C0B890: StartLooking(m, op); return true;
        case 0x82C10198: SwitchPeople(m, state, op); return true;
        case 0x82C12E38: ChooseParts(m, op); return true;
        case 0x82C0C230: LookForWords(m, op); return true;
        case 0x826E6DD0: // ForceGarbageCollection
            for (ScriptObject* player : Players(m, state))
                m.Event(*player, u"ClientForceGarbageCollection");
            return true;
        default: return false;
        }
    }

    std::optional<bool> UpdateSceneStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        switch (function)
        {
        case 0x82C0BA08: return GoOnLooking(m, state, op, seconds);
        case 0x82C71F48: return WaitForTexts(m, state, op);
        case 0x826E6E70: return !state.clear_up; // ForceGarbageCollection
        default: return std::nullopt;
        }
    }

    bool DeactivateSceneStep(ScriptMachine& m, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82C0C040: EndLooking(m, op); return true;
        default: return false;
        }
    }
}
