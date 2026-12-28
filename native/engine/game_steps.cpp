// More steps that change something in the game: pictures over the screen, what hangs on what, what people carry, values that outlast a
// level, damage, and the light around people.

#include "aims.h"
#include "blow_hits.h"
#include "ai_orders.h"
#include "character_parts.h"
#include "components.h"
#include "gadgets.h"
#include "hands.h"
#include "level_steps.h"
#include "lightning.h"
#include "light_environments.h"
#include "pickup_places.h"
#include "reach.h"
#include "scalar_math.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "statistics.h"
#include "teleport.h"
#include "text.h"
#include "thinking.h"
#include "value_text.h"
#include "weapon_breaks.h"
#include "weather.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        std::vector<ScriptObject*> Listed(ScriptMachine& m, ScriptObject& o, const char16_t* list) // as they are now
        {
            const ScriptArray& all = Field<ScriptArray>(m, o, list);
            std::vector<ScriptObject*> found;
            for (int32_t i = 0; i < all.count; i++)
                found.push_back(At(all, i));
            return found;
        }

        ScriptObject* OfController(ScriptMachine& m, ScriptObject* o) // 826E8CE0: the pawn of a controller; anything else as it is
        {
            ScriptObject* const controller = As(m, o, u"Engine.Controller");
            return controller ? Field<ScriptObject*>(m, *controller, u"Pawn") : o;
        }
        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject* o) { return As(m, OfController(m, o), u"SHGame.SHPawn"); } // 82ADA748
        ScriptObject* PersonIn(ScriptMachine& m, ScriptObject& op, const char16_t* name) { return PersonOf(m, Field<ScriptObject*>(m, op, name)); }

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something is missing for a level script's step");
            return *one;
        }
        ScriptObject& Bag(ScriptMachine& m, ScriptObject& person) { return Needed(Field<ScriptObject*>(m, person, u"m_InventoryManager")); }

        // ---- Pictures over the screen ----

        ScriptObject* PicturesOfTarget(ScriptMachine& m, EngineState& state, ScriptObject* target) // 82A0F580: of a player, or of the first
        {
            ScriptObject* const player = As(m, target, u"Engine.PlayerController");
            ScriptObject* const seen = player ? As(m, Field<ScriptObject*>(m, *player, u"Player"), u"Engine.LocalPlayer") : nullptr;
            return seen ? PicturesOf(m, *seen) : PicturesOnScreen(m, state);
        }

        ScriptObject* DefaultPicture(ScriptMachine& m, EngineState& state) // 8257C590
        {
            if (state.world)
                if (ScriptObject* const own = Field<ScriptObject*>(m, *WorldInfo(state), u"WorldPostProcessChain"))
                    return own;
            ScriptObject* const usual = Field<ScriptObject*>(m, *state.engine, u"DefaultPostProcess");
            if (!usual && !Field<std::u16string>(m, *state.engine, u"DefaultPostProcessName").empty())
                throw NotWritten("loading the usual picture over the screen");
            return usual;
        }

        // 82A5B088: which one belongs to the input that something arrived at; the last input stands for the usual one
        ScriptObject* PictureAsked(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const int32_t others = Links(m, op, u"InputLinks").count - 1;
            const ScriptArray& pictures = Field<ScriptArray>(m, op, u"PostProcesses");
            if (pictures.count != others)
                return nullptr; // the original notes it in its log
            if (HasImpulse(m, op, 0))
                return Field<uint8_t>(m, op, u"PostProcessChannel") == 0 && state.engine ? DefaultPicture(m, state) : nullptr;
            for (int32_t i = 0; i < others; i++)
                if (HasImpulse(m, op, i + 1))
                    return At(pictures, i);
            return nullptr;
        }

        bool ChangePicture(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* target) // 82A5AF98
        {
            ScriptObject* const pictures = PicturesOfTarget(m, state, target);
            ScriptObject* const chain = pictures ? PictureAsked(m, state, op) : nullptr;
            if (!chain)
                return false;
            SwapPicture(m, state, *pictures, *chain, Field<float>(m, op, u"GlobalBlendTime"));
            Field<ScriptObject*>(m, op, u"ActivatedPostProcess") = chain;
            return true;
        }

        bool AddPicture(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* target) // 82A5B498
        {
            ScriptObject* const pictures = PicturesOfTarget(m, state, target);
            const Members item = Inside(m, op, u"PostProcess");
            ScriptObject* const chain = item.Get<ScriptObject*>(u"PostProcess");
            if (!pictures || !chain)
                return false;
            ShowPicture(m, state, *pictures, chain, Field<float>(m, op, u"GlobalBlendTime"), false, false, item.Get<int32_t>(u"Priority") + 1);
            Field<ScriptObject*>(m, op, u"ActivatedPostProcess") = chain;
            return true;
        }

        bool DropPicture(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* target) // 82A5B520
        {
            ScriptObject* const pictures = PicturesOfTarget(m, state, target);
            ScriptObject* const chain = pictures ? Inside(m, op, u"PostProcess").Get<ScriptObject*>(u"PostProcess") : nullptr;
            if (!chain)
                return false;
            EndPicture(m, state, *pictures, chain);
            Field<ScriptObject*>(m, op, u"ActivatedPostProcess") = nullptr;
            return true;
        }

        // 82A5AC00, 82A5B190: for the players among the targets, or for all that sit at this machine
        void ForPlayers(ScriptMachine& m, EngineState& state, ScriptObject& op, bool (*change)(ScriptMachine&, EngineState&, ScriptObject&, ScriptObject*))
        {
            bool any = false;
            if (const std::vector<ScriptObject*> targets = Listed(m, op, u"Targets"); !targets.empty())
                for (ScriptObject* target : targets)
                    any |= change(m, state, op, target);
            else if (state.engine)
                for (ScriptObject* player : Listed(m, *state.engine, u"GamePlayers"))
                    if (As(m, player, u"Engine.LocalPlayer"))
                        any |= change(m, state, op, Field<ScriptObject*>(m, *player, u"Actor"));
            if (!any)
                Field<uint8_t>(m, op, u"CurrentState") = 1;
        }

        // ---- What hangs on what ----

        // 826E2060: each event at the step's link waits at each of the actors from now on, as a copy of its own
        void AttachToEvent(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const bool controllers = Field<bool>(m, op, u"bPreferController");
            std::vector<ScriptObject*> actors, events;
            const auto add = [](std::vector<ScriptObject*>& to, ScriptObject* one) {
                if (std::find(to.begin(), to.end(), one) == to.end())
                    to.push_back(one);
            };
            const std::u16string name = u"Attachee";
            for (ScriptObject** place : Objects(m, state, op, &name))
                if (ScriptObject* actor = As(m, *place, u"Engine.Actor"))
                {
                    ScriptObject* other = nullptr;
                    if (!controllers && Is(m, *actor, u"Engine.Controller"))
                        other = Field<ScriptObject*>(m, *actor, u"Pawn");
                    else if (controllers && Is(m, *actor, u"Engine.Pawn"))
                        other = Field<ScriptObject*>(m, *actor, u"Controller");
                    add(actors, other ? other : actor);
                }
            const ScriptArray& links = Links(m, op, u"EventLinks");
            if (links.count < 1)
                throw ScriptError("a step for events without a link for them");
            const ScriptArray linked = InList(m, op, u"EventLinks", links, 0).Get<ScriptArray>(u"LinkedEvents");
            for (int32_t i = 0; i < linked.count; i++)
                if (At(linked, i))
                    add(events, At(linked, i));
            if (actors.empty() || events.empty())
                return;
            ScriptObject& graph = Needed(Field<ScriptObject*>(m, op, u"ParentSequence"));
            for (ScriptObject* actor : actors)
                for (ScriptObject* event : events)
                {
                    const DefinitionId kind = m.Use(event)->type->id;
                    const std::u16string path = m.Program().Path(kind);
                    const ScriptName name_of_copy = m.World().FreeName(kind, &graph, path.substr(path.rfind(u'.') + 1) + u"_AttachDup");
                    ScriptObject& copy = Needed(m.MakeObject(kind, &graph, m.World().Names().Text(name_of_copy), event, 0, nullptr, true));
                    AppendNew(m, graph, u"SequenceObjects", &copy); // 826D7FF8
                    Field<ScriptObject*>(m, copy, u"ParentSequence") = &graph;
                    Append(m, *event, u"DuplicateEvts", &copy);
                    Field<ScriptObject*>(m, copy, u"Originator") = actor;
                    Append(m, *actor, u"GeneratedEvents", &copy);
                    m.Tell(*actor, u"ReceivedNewEvent", &copy);
                }
        }

        // 82C0C620: hangs actors on a point of somebody's mesh, or takes them off
        void AttachToSocket(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            ScriptObject* target = As(m, Field<ScriptObject*>(m, op, u"m_Target"), u"Engine.Actor"); // 82C0C718
            if (target && Is(m, *target, u"Engine.Controller"))
                target = Field<ScriptObject*>(m, *target, u"Pawn");
            if (!target)
                return;
            const std::vector<ScriptObject*> actors = Listed(m, op, u"m_Actors");
            if (HasImpulse(m, op, 0)) // 82C0C850
            {
                const ScriptName socket = Field<ScriptName>(m, op, u"m_Socket");
                const std::u16string name = m.World().Names().Text(socket);
                const std::vector<ScriptObject*> parts = Listed(m, *target, u"Components");
                const auto fits = std::find_if(parts.rbegin(), parts.rend(), [&](ScriptObject* part) {
                    ScriptObject* const mesh = As(m, part, u"Engine.SkeletalMeshComponent");
                    ScriptObject* const shape = mesh ? Field<ScriptObject*>(m, *mesh, u"SkeletalMesh") : nullptr;
                    return shape && SocketNamed(m, shape, name.c_str());
                });
                if (fits != parts.rend())
                    for (size_t i = actors.size(); i-- > 0;)
                        if (ScriptObject* actor = As(m, actors[i], u"Engine.Actor"); actor && !IsLeaving(m, *actor))
                            SetBase(m, state, *actor, target, {}, *fits, socket, false);
            }
            else // 82C0C9E0
                for (size_t i = actors.size(); i-- > 0;)
                    if (ScriptObject* actor = As(m, actors[i], u"Engine.Actor"); actor && Field<ScriptObject*>(m, *actor, u"Base") == target)
                        SetBase(m, state, *actor, nullptr, {}, nullptr, {}, false);
            FireIf(m, op, 0);
        }

        // 82C0FFD0: something is put where the player looks, turned towards them
        void PutBeforePlayer(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const what = As(m, Field<ScriptObject*>(m, op, u"Target"), u"Engine.Actor");
            ScriptObject* const player = As(m, Field<ScriptObject*>(m, op, u"Player"), u"SHGame.SHPlayerController");
            ScriptObject* const camera = player ? Field<ScriptObject*>(m, *player, u"PlayerCamera") : nullptr;
            ScriptObject* const seat = player ? Field<ScriptObject*>(m, *player, u"Player") : nullptr;
            if (camera && seat && Field<ScriptObject*>(m, *seat, u"Actor") && what)
            {
                const auto ahead = [&] {
                    Vector way = Persons::Ahead(Field<Rotator>(m, *camera, u"Rotation"));
                    way.z = 0.0f;
                    return way;
                };
                Vector way = ahead();
                way.Normalize();
                const float distance = Field<float>(m, op, u"DistanceFromPlayer");
                const Vector from = Field<Vector>(m, Needed(Field<ScriptObject*>(m, *player, u"Pawn")), u"Location");
                const Vector to{ from.x + way.x * distance, from.y + way.y * distance, from.z + distance * way.z + Field<float>(m, op, u"HeightOffset") };
                const bool fits = PlaceActor(m, state, *what, to);
                if (fits)
                {
                    way = ahead();
                    way.x = -way.x, way.y = -way.y;
                    way.Normalize();
                    MoveActor(m, state, *what, {}, ToRotator(way));
                }
                FireNamed(m, op, fits ? u"Finished" : u"Failed");
            }
            CallTargets(m, state, op);
        }

        // ---- What people carry ----

        bool CanGo(ScriptMachine& m, ScriptObject& item) // function 304 of a thing: 82B0EBD8 for a weapon
        {
            return !Is(m, item, u"SHGame.SHInventory_Weapon") || Inside(m, Needed(Field<ScriptObject*>(m, item, u"m_WeaponSpec")), u"m_10Basic").Get<bool>(u"m_Removable");
        }
        Members Slot(ScriptMachine& m, ScriptObject& bag, int32_t i) { return InList(m, bag, u"m_Slots", Field<ScriptArray>(m, bag, u"m_Slots"), i); }
        const std::u16string& IdOf(ScriptMachine& m, ScriptObject& item) { return Inside(m, Needed(Field<ScriptObject*>(m, item, u"m_Definition")), u"m_Data").Get<std::u16string>(u"m_ID"); }

        void TakeThing(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFD2E8
        {
            CallTargets(m, state, op);
            ScriptObject* const person = PersonIn(m, op, u"m_Pawn");
            if (!person)
                return;
            ScriptObject& bag = Bag(m, *person);
            const int32_t at = PlaceInBag(m, bag, Field<std::u16string>(m, op, u"m_ItemID"));
            const bool goes = at != -1 && CanGo(m, Needed(Slot(m, bag, at).Get<ScriptObject*>(u"m_Item")));
            if (goes)
                TakeOutOfBag(m, state, bag, at, Field<bool>(m, op, u"m_RemoveAll"));
            FireIf(m, op, goes ? 0 : 1);
        }

        void TakeKinds(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFD450
        {
            CallTargets(m, state, op);
            if (ScriptObject* const person = PersonIn(m, op, u"m_Pawn"))
            {
                std::vector<ScriptObject*> things;
                const std::vector<ScriptObject*> kinds = Listed(m, op, u"m_Classes");
                ScriptObject* const bag = Field<ScriptObject*>(m, *person, u"m_InventoryManager");
                for (size_t k = kinds.size(); k-- > 0;) // 82AFC018
                    for (int32_t i = bag ? Field<ScriptArray>(m, *bag, u"m_Slots").count : 0; i-- > 0;)
                    {
                        ScriptObject& thing = Needed(Slot(m, *bag, i).Get<ScriptObject*>(u"m_Item"));
                        if (!kinds[k] || m.Program().IsA(m.Use(&thing)->type->id, kinds[k]->stored))
                            things.push_back(&thing);
                    }
                for (size_t i = things.size(); i-- > 0;)
                    if (CanGo(m, *things[i]))
                    {
                        const std::u16string id = IdOf(m, *things[i]);
                        for (int32_t at = PlaceInBag(m, *bag, id); at != -1; at = PlaceInBag(m, *bag, id))
                            TakeOutOfBag(m, state, *bag, at, true);
                    }
            }
            FireIf(m, op, 0);
        }

        // 82B11268: how many of a thing somebody shall have, for how hard the game is
        int32_t EnoughOf(ScriptMachine& m, EngineState& state, const std::u16string& id)
        {
            ScriptObject& table = Needed(Field<ScriptObject*>(m, Needed(state.pickups), u"m_SupplyTable"));
            const ScriptArray& all = Field<ScriptArray>(m, table, u"m_Records");
            constexpr const char16_t* kEnough[] = { u"m_OnEasy", u"m_OnNormal", u"m_OnHard" };
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo"); // 82B93250
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, table, u"m_Records", all, i); Folded(one.Get<std::u16string>(u"m_ID")) == Folded(id))
                {
                    if (const uint8_t difficulty = game ? GameDifficulty(m, state, *game) : 0; difficulty < std::size(kEnough))
                        return one.Get<int32_t>(kEnough[difficulty]);
                    break;
                }
            return 999999;
        }
        template <typename F> void EachPlace(ScriptMachine& m, ScriptObject& op, const F& with)
        {
            for (int32_t i = Field<ScriptArray>(m, op, u"Targets").count; i-- > 0;)
                if (ScriptObject* const place = As(m, At(Field<ScriptArray>(m, op, u"Targets"), i), u"SHGame.SHPickupFactory"))
                    with(*place);
        }
        void LayOutWhatIsMissing(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFD670: once, and only what somebody has too few of
        {
            CallTargets(m, state, op);
            if (Field<int32_t>(m, op, u"ActivateCount") > 1)
                return;
            ScriptObject* const person = PersonIn(m, op, u"m_Pawn");
            if (!person)
                return;
            EachPlace(m, op, [&](ScriptObject& place) {
                const std::u16string id = Inside(m, Needed(Field<ScriptObject*>(m, place, u"m_ItemDef")), u"m_Data").Get<std::u16string>(u"m_ID");
                ScriptObject& bag = Bag(m, *person);
                const int32_t slot = PlaceInBag(m, bag, id);
                const int32_t has = slot == -1 ? 0 : InList(m, bag, u"m_Slots", Field<ScriptArray>(m, bag, u"m_Slots"), slot).Get<int32_t>(u"m_Amount");
                if (has < EnoughOf(m, state, id))
                    AppearIn(m, state, place, 1, false);
            });
            FireIf(m, op, 0);
        }
        ScriptObject* MakeAskedFor(ScriptMachine& m, EngineState& state, ScriptObject& op) // function 440 of an SHGame.SeqAct_AddInventory
        {
            if (!op.type->by_name.contains({ m.World().Names().Index(u"m_Data"), 0 }))
                return nullptr;
            const Members data = Inside(m, op, u"m_Data");
            const auto one = [&](const char16_t* name) { return m.Use(data.Get<ScriptObject*>(name)); };
            ScriptObject* const definition = one(u"m_ItemDef");
            if (Is(m, op, u"SHGame.SeqAct_AddInventory_Weapon")) // 82BFBF28
                return MakeWeapon(m, state, nullptr, definition, one(u"m_WeaponSpec"), &Needed(one(u"m_WeaponClass")));
            if (Is(m, op, u"SHGame.SeqAct_AddInventory_Ammo")) // 82BFBED0
                return MakeCartridges(m, state, definition, one(u"m_AmmoDef"));
            if (Is(m, op, u"SHGame.SeqAct_AddInventory_Gadget")) // 82BFBEE8
                return MakeGadget(m, state, nullptr, definition, one(u"m_GadgetClass"));
            if (Is(m, op, u"SHGame.SeqAct_AddInventory_Medikit")) // 82BFBF00
                return MakeMedicine(m, state, nullptr, definition, one(u"m_MedikitDef"));
            return MakeThing(m, state, m.Program().Find(u"SHGame.SHInventory_Puzzle"), nullptr, definition); // 82BFBF18
        }
        void GiveThing(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFBD20
        {
            CallTargets(m, state, op);
            ScriptObject* const person = PersonIn(m, op, u"m_Pawn");
            if (ScriptObject* const thing = person ? MakeAskedFor(m, state, op) : nullptr)
            {
                ScriptObject& bag = Bag(m, *person);
                const Members data = Inside(m, Needed(Field<ScriptObject*>(m, *thing, u"m_Definition")), u"m_Data");
                bool gets = true;
                if (Is(m, op, u"SHGame.SeqAct_AddInventory_Weapon")) // 82BFBF48: whoever holds one already needs a place for it on the body
                {
                    ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryController"));
                    const ScriptArray* const points = hands ? &Field<ScriptArray>(m, *hands, u"m_AttachPoints") : nullptr;
                    if (points && points->count > 0 && InList(m, *hands, u"m_AttachPoints", *points, 0).Get<ScriptObject*>(u"m_Weapon"))
                        gets = !(data.Get<ScriptName>(u"m_LinkSocket") == ScriptName{});
                }
                else if (Field<bool>(m, op, u"m_Ignore")) // 82BFBE70: if there is one already
                    gets = PlaceInBag(m, bag, data.Get<std::u16string>(u"m_ID")) == -1;
                if (gets)
                    PutInBag(m, state, &bag, thing, Field<bool>(m, op, u"m_Notify"));
            }
            FireIf(m, op, 0);
        }

        constexpr float kBefore = 80.0f; // so far from a person lies what was put away for now
        void PutThingsDown(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFD0A8
        {
            CallTargets(m, state, op);
            ScriptObject* const person = PersonIn(m, op, u"m_Pawn");
            ScriptObject* const hands = person ? m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryController")) : nullptr;
            if (hands)
            {
                const auto id = [&](ScriptObject& item) { return Inside(m, Needed(m.Use(Field<ScriptObject*>(m, item, u"m_Definition"))), u"m_Data").Get<std::u16string>(u"m_ID"); };
                const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints");
                ScriptObject* const held = points.count > 0 ? m.Use(InList(m, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Item")) : nullptr;
                ScriptObject* const mesh = held ? m.Use(Field<ScriptObject*>(m, *held, u"m_Mesh")) : nullptr;
                if (Field<bool>(m, op, u"m_DropCurrent") && mesh)
                {
                    ScriptObject& bag = Bag(m, *person);
                    const Matrix place = Field<Matrix>(m, *mesh, u"LocalToWorld");
                    PutDownAt(m, state, *hands, id(*held), true, { place.m[3][0], place.m[3][1], place.m[3][2] }, place.ToRotator());
                    if (ScriptObject* const hidden = m.Use(Field<ScriptObject*>(m, bag, u"m_Hidden"))) // before the person
                    {
                        const Matrix axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), {}); // 8234FF38
                        const Vector& at = Field<Vector>(m, *person, u"Location");
                        PutDownAt(m, state, *hands, id(*hidden), true, { at.x + axes.m[0][0] * kBefore, at.y + axes.m[0][1] * kBefore, at.z + axes.m[0][2] * kBefore }, {});
                    }
                }
                for (int32_t i = 0, count = Field<ScriptArray>(m, op, u"m_RecList").count; i < count; i++)
                {
                    const Members one = InList(m, op, u"m_RecList", Field<ScriptArray>(m, op, u"m_RecList"), i);
                    if (ScriptObject* const there = m.Use(one.Get<ScriptObject*>(u"m_Proxy")))
                        PutDownAt(m, state, *hands, one.Get<std::u16string>(u"m_ItemID"), one.Get<bool>(u"m_Dynamic"), Field<Vector>(m, *there, u"Location"), Field<Rotator>(m, *there, u"Rotation"));
                }
            }
            FireIf(m, op, 0);
        }

        void SwitchTheirLamp(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFC488: the player's lamp for traces
        {
            CallTargets(m, state, op);
            enum Which : uint8_t
            {
                kPlain,
                kUltraviolet,
                kAny,
            };
            const auto which = Field<uint8_t>(m, op, u"LightType");
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            ScriptObject* const who = targets.count > 0 ? At(targets, 0) : nullptr;
            ScriptObject* player = nullptr;
            if (who)
            {
                ScriptObject* const controller = As(m, who, u"Engine.Controller");
                if (!controller)
                    throw ScriptError("the lamp of somebody without a controller");
                player = As(m, m.Use(Field<ScriptObject*>(m, *controller, u"Pawn")), u"SHGame.SHPlayerPawn");
            }
            bool in_hand = false;
            ScriptObject* const lamp = player ? LampOf(m, *player, in_hand) : nullptr;
            const uint8_t can = lamp ? Field<uint8_t>(m, *lamp, u"LightType") : 0; // the same three
            const bool plain = can == kPlain || can == kAny, ultraviolet = can == kUltraviolet || can == kAny;
            if (!lamp || (which == kPlain && !plain) || (which == kUltraviolet && !ultraviolet) || (which == kAny && !plain && !ultraviolet))
                return FireIf(m, op, 1);
            const bool sound = Field<bool>(m, op, u"bPlaySwitchSound");
            if (HasImpulse(m, op, 0))
                StartFlicker(m, *lamp, Field<float>(m, op, u"FlickerTime"), Field<int32_t>(m, op, u"FlickerFrequency"));
            else if (HasImpulse(m, op, 1))
                StopFlicker(m, *lamp);
            if (HasImpulse(m, op, 2))
                SwitchLamp(m, state, *lamp, Field<bool>(m, op, u"bForceSwitchOn") || state.lamp_was_on, sound);
            else if (HasImpulse(m, op, 3))
                state.lamp_was_on = Field<bool>(m, *lamp, u"m_Enabled"), SwitchLamp(m, state, *lamp, false, sound);
            const char* const kNot = "Flashlight: lamps are not taken into the hand or put away here";
            if (HasImpulse(m, op, 4))
            {
                if (which != kPlain && which <= kAny)
                    m.Warn(kNot);
            }
            else if (HasImpulse(m, op, 5))
            {
                if (which != kPlain && which <= kAny)
                    m.Warn(kNot);
                if (in_hand) // 82BF8280
                {
                    ScriptObject& request = MakeThought(m, state, u"SHGame.SHAIServiceRequestInput"); // 82BF7060
                    Field<ScriptName>(m, request, u"m_ID") = m.NameFrom(u"ThrowOrDrop");
                    Field<std::u16string>(m, request, u"m_Detail").clear();
                    Inside(m, request, u"m_ContextDependentVariable").Get<ScriptObject*>(u"Object") = nullptr;
                    GiveOrder(m, *player, request);
                }
            }
            if (HasImpulse(m, op, 6))
            {
                const uint8_t shines = Field<uint8_t>(m, *lamp, u"LightState");
                if (!Field<bool>(m, *lamp, u"m_Enabled") || (which == kPlain && shines != 1) || (which == kUltraviolet && shines != 2))
                    return FireIf(m, op, 1);
            }
            FireIf(m, op, 0);
        }

        void CountCartridges(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFC858
        {
            Field<int32_t>(m, op, u"m_Ammo") = 0;
            CallTargets(m, state, op);
            ScriptObject* const person = PersonIn(m, op, u"m_Target");
            if (!person)
                return;
            Field<int32_t>(m, op, u"m_Ammo") = CartridgesFor(m, Bag(m, *person), Field<uint8_t>(m, op, u"m_GunType"));
            FireIf(m, op, 0);
        }

        void NameInHand(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFC950: what somebody holds, by the name of the hand
        {
            static constexpr const char16_t* kHands[] = { u"RightHand", u"LeftHand", u"Jaw", u"MeleeSpecA", u"MeleeSpecB", u"MeleeSpecC" };
            CallTargets(m, state, op);
            ScriptObject* const person = PersonIn(m, op, u"m_Pawn");
            std::u16string& id = Field<std::u16string>(m, op, u"m_ItemID");
            id.clear();
            if (person)
            {
                const uint8_t which = Field<uint8_t>(m, op, u"m_ItemAPoint");
                if (which >= std::size(kHands))
                    throw ScriptError("a hand that there is not");
                const ScriptName hand = m.NameFrom(kHands[which]);
                const ScriptArray& names = Field<ScriptArray>(m, *person, u"m_ItemsAttachement");
                int32_t i = 0;
                while (i < names.count && InList(m, *person, u"m_ItemsAttachement", names, i).Get<ScriptName>(u"m_Socket") != hand)
                    i++;
                ScriptObject* const hands = i < names.count ? Field<ScriptObject*>(m, *person, u"m_InventoryController") : nullptr;
                const ScriptArray* const points = hands ? &Field<ScriptArray>(m, *hands, u"m_AttachPoints") : nullptr;
                if (points && i < points->count)
                    if (ScriptObject* const item = InList(m, *hands, u"m_AttachPoints", *points, i).Get<ScriptObject*>(u"m_Item"))
                        id = IdOf(m, *item);
            }
            FireIf(m, op, 0);
        }

        // 82BFDE70: whether something in a room is one of the things, or a person carries one of them
        bool IsOrHasThing(ScriptMachine& m, ScriptObject& op, ScriptObject& actor)
        {
            const ScriptArray& wanted = Field<ScriptArray>(m, op, u"m_ItemID");
            const auto id = [&](int32_t i) -> const std::u16string& { return reinterpret_cast<const std::u16string*>(wanted.data)[i]; };
            const auto is_wanted = [&](const std::u16string& one) {
                for (int32_t i = 0; i < wanted.count; i++)
                    if (CompareText(id(i), one) == 0)
                        return true;
                return false;
            };
            if (Is(m, actor, u"SHGame.SHPickup"))
                return is_wanted(IdOf(m, Needed(Field<ScriptObject*>(m, actor, u"m_Item"))));
            if (Is(m, actor, u"SHGame.SHPickupFactory"))
                return Field<uint8_t>(m, actor, u"m_State") == 2 && is_wanted(Inside(m, Needed(Field<ScriptObject*>(m, actor, u"m_ItemDef")), u"m_Data").Get<std::u16string>(u"m_ID"));
            if (!Is(m, actor, u"SHGame.SHPawn"))
                return false;
            const bool player = As(m, Field<ScriptObject*>(m, actor, u"Controller"), u"Engine.PlayerController") != nullptr; // function 460
            if (!Field<bool>(m, op, player ? u"m_CheckPlayer" : u"m_CheckMonster"))
                return false;
            for (int32_t i = wanted.count; i-- > 0;)
                if (PlaceInBag(m, Bag(m, actor), id(i)) != -1)
                    return true;
            return false;
        }
        void FindThingInRoom(ScriptMachine& m, ScriptObject& op) // 82BFDCA0
        {
            ScriptObject* const room = As(m, Field<ScriptObject*>(m, op, u"m_Volume"), u"Engine.Volume");
            bool found = false;
            if (room)
                for (int32_t i = Field<ScriptArray>(m, *room, u"Touching").count; i-- > 0 && !found;)
                    if (ScriptObject* const actor = At(Field<ScriptArray>(m, *room, u"Touching"), i); actor && !IsLeaving(m, *actor))
                        found = IsOrHasThing(m, op, *actor);
            FireIf(m, op, found ? 0 : 1);
        }

        int32_t WearFrom(ScriptMachine& m, EngineState& state, int32_t amount, int32_t percent, ScriptObject& weapon) // 82BFC010
        {
            const auto whole = [](float value) { return WholeNumber(float(std::floor(double(value)))); };
            if (percent > 0)
            {
                const Members basic = Inside(m, Needed(Field<ScriptObject*>(m, weapon, u"m_WeaponSpec")), u"m_10Basic");
                const float lasts = float(Field<int32_t>(m, Needed(basic.Get<ScriptObject*>(u"m_Definition")), u"m_Durability"));
                const float part = float(percent) * 0.01f;
                amount = whole(MulAdd(part, float(WholeNumber(lasts * basic.Get<float>(u"m_DurabilityCoef"))), 0.5f));
            }
            if (ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo"))
            {
                const uint8_t difficulty = GameDifficulty(m, state, *game);
                if (difficulty >= 3)
                    throw ScriptError("a difficulty without a factor for how weapons wear off");
                const ObjectVariable& factors = *game->type->by_name.at({ m.World().Names().Index(u"m_WeaponDurabilityMultiplier"), 0 });
                amount = whole(MulAdd(float(amount), reinterpret_cast<const float*>(game->data + factors.offset)[difficulty], 0.5f));
            }
            return amount;
        }
        void WearOffWeapon(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82BFC1F8
        {
            CallTargets(m, state, op);
            ScriptObject* const person = PersonIn(m, op, u"m_Pawn");
            if (!person)
                return;
            if (ScriptObject* const hands = Field<ScriptObject*>(m, *person, u"m_InventoryController"))
            {
                const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints");
                ScriptObject* const weapon = points.count > 0 ? InList(m, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Weapon") : nullptr;
                const int32_t amount = weapon ? WearFrom(m, state, Field<int32_t>(m, op, u"m_DamageVal"), Field<int32_t>(m, op, u"m_DamagePct"), *weapon) : 0;
                if (Broken left; amount > 0 && WearWeapon(m, state, *weapon, { float(amount), {}, {} }, left)) // 82AF3620
                    ChangeWeapon(m, state, *hands, 0, left.weapon ? 1 : 2, left.weapon, left.model);
            }
            FireIf(m, op, 0);
        }

        // ---- What people go through and look like ----

        void DealDamage(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82C71CB0
        {
            CallTargets(m, state, op);
            ScriptObject* const person = PersonIn(m, op, u"Instigator");
            ScriptObject* const by = person ? Field<ScriptObject*>(m, *person, u"Controller") : nullptr;
            const std::u16string name = u"Target";
            std::vector<ScriptObject*> hurt;
            for (ScriptObject** target : Objects(m, state, op, &name))
                hurt.push_back(*target);
            for (ScriptObject* target : hurt)
                if (ScriptObject* const whom = PersonOf(m, target))
                    Persons::HurtPerson(m, state, *whom, [&](const Members& harm) { // function 1448
                        const Members told = Inside(m, op, u"DamageInfo");
                        CopyValues(harm.Type(), harm.Data(), told.Data());
                        harm.Get<ScriptObject*>(u"m_Instigator") = by;
                    });
        }

        // The person that a target stands for in the steps about looks: 82ADA748, or that of the player's controller
        ScriptObject* PersonShown(ScriptMachine& m, ScriptObject* target)
        {
            if (ScriptObject* const player = As(m, target, u"SHGame.SHPlayerController"))
                target = Field<ScriptObject*>(m, *player, u"Pawn");
            return As(m, target, u"SHGame.SHPawn");
        }
        void SetNumbers(ScriptMachine& m, ScriptObject& op, const std::vector<ScriptObject*>& materials)
        {
            const ScriptArray& values = Field<ScriptArray>(m, op, u"Parameters");
            for (ScriptObject* one : materials)
                if (ScriptObject* const material = As(m, one, u"Engine.MaterialInstanceConstant"))
                    for (int32_t i = 0; i < values.count; i++)
                    {
                        const Members value = InList(m, op, u"Parameters", values, i);
                        SetMaterialNumber(m, *material, value.Get<ScriptName>(u"ParamName"), value.Get<float>(u"ScalarValue"));
                    }
        }
        // ---- What the game keeps for the whole level ----

        ScriptObject& Effects(ScriptMachine& m, EngineState& state) // 82BFEA20
        {
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo");
            return Needed(game ? Field<ScriptObject*>(m, *game, u"SHSpecialEffects") : nullptr);
        }

        // 82BFE808 and function 440, 82BFE478: lightning begins, ends, or strikes once
        void SwitchLightning(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (!Is(m, op, u"SHGame.SeqAct_ToggleSceneLightning"))
                throw NotWritten("rain that a level script lets fall");
            CallTargets(m, state, op);
            if (HasImpulse(m, op, 0))
            {
                const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
                const Members settings = Inside(m, op, u"SceneRainLightningSettings");
                std::vector<ScriptObject*> lights;
                for (int32_t i = 0; i < targets.count; i++)
                    if (ScriptObject* const lamp = As(m, At(targets, i), u"Engine.Light"))
                        for (ScriptObject* const part : Listed(m, *lamp, u"Components"))
                            if (ScriptObject* const light = As(m, part, u"Engine.LightComponent"))
                            {
                                Field<float>(m, *light, u"Brightness") = settings.Get<float>(u"LightsIntensity");
                                lights.push_back(light);
                            }
                StartLightning(m, state, Effects(m, state), Field<ScriptArray>(m, op, u"SceneRainLightningTextures"), Field<ScriptObject*>(m, op, u"SceneRainLightningSound"), settings.Get<float>(u"LightningDelayDuration"), lights);
            }
            else if (HasImpulse(m, op, 1))
                StopLightning(m, state, Effects(m, state));
            else if (HasImpulse(m, op, 2))
                if (ScriptObject* const lightning = m.Use(Field<ScriptObject*>(m, Effects(m, state), u"SceneRainLightning")))
                    ForceLightning(m, *lightning);
        }

        void SetWind(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82C0E568
        {
            SetUsualWind(m, Effects(m, state), Field<float>(m, op, u"WindStrength"));
            FireIf(m, op, 0);
            CallTargets(m, state, op);
        }

        // One of a list goes, and the last one takes its place. 82C36EB0
        void TakeOut(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t i)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            const ObjectVariable& element = ElementOf(m, o, list);
            if (const int32_t last = all.count - 1; i != last)
                CopyValue(element, all.data + size_t(i) * element.element_size, all.data + size_t(last) * element.element_size);
            ResizeArray(element, all, all.count - 1);
        }

        void ForgetFootSteps(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82C12020
        {
            CallTargets(m, state, op);
            if (!state.foot_steps)
                return; // the original notes it in its log
            ScriptObject& traces = *state.foot_steps;
            const std::vector<ScriptObject*> targets = Listed(m, op, u"Targets");
            for (size_t k = targets.size(); k-- > 0;)
                if (ScriptObject* const person = PersonOf(m, targets[k])) // 82C2DF58
                {
                    const ScriptArray& records = Field<ScriptArray>(m, traces, u"m_FootStepRecords");
                    for (int32_t i = records.count; i-- > 0;)
                        if (InList(m, traces, u"m_FootStepRecords", records, i).Get<ScriptObject*>(u"m_Mesh") == Field<ScriptObject*>(m, *person, u"Mesh"))
                            TakeOut(m, traces, u"m_FootStepRecords", i);
                }
            FireIf(m, op, 0);
        }

        int32_t PuddleOf(ScriptMachine& m, ScriptObject& traces, const ScriptObject* decal) // or -1
        {
            const ScriptArray& all = Field<ScriptArray>(m, traces, u"m_Splashes");
            for (int32_t i = 0; i < all.count; i++)
                if (InList(m, traces, u"m_Splashes", all, i).Get<ScriptObject*>(u"m_Decal") == decal)
                    return i;
            return -1;
        }

        void AddPuddle(ScriptMachine& m, ScriptObject& traces, ScriptObject& actor, float width, float height) // 82C2E3F8
        {
            ScriptObject* const decal = Field<ScriptObject*>(m, actor, u"Decal");
            if (!decal || IsLeaving(m, actor) || PuddleOf(m, traces, decal) >= 0)
                return;
            ScriptArray& all = Field<ScriptArray>(m, traces, u"m_Splashes");
            InsertInArray(ElementOf(m, traces, u"m_Splashes"), all, all.count, 1);
            const Members puddle = InList(m, traces, u"m_Splashes", all, all.count - 1);
            puddle.Get<ScriptObject*>(u"m_Decal") = decal;
            puddle.Get<float>(u"m_RemainingTime") = 1000000.0f;
            puddle.Get<Vector>(u"m_Dim") = { 15.0f, width * 0.5f, height * 0.5f };
            puddle.Get<Matrix>(u"m_Matrix") = ActorToWorld(m, actor);
            puddle.Get<int32_t>(u"m_Flags") = 1;
        }

        // 82C12120: feet splash where these marks lie, or no longer
        void ChangePuddles(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            if (!state.foot_steps)
                return;
            ScriptObject& traces = *state.foot_steps;
            const bool adds = HasImpulse(m, op, 0);
            const ScriptArray& data = Field<ScriptArray>(m, op, u"m_Data");
            for (int32_t i = 0; i < data.count; i++)
            {
                const Members one = InList(m, op, u"m_Data", data, i);
                ScriptObject* const actor = m.Use(one.Get<ScriptObject*>(u"m_Actor"));
                ScriptObject* const decal = actor ? Field<ScriptObject*>(m, *actor, u"Decal") : nullptr;
                if (adds && actor)
                {
                    const float width = LessMul(std::fabs(one.Get<float>(u"m_ShrinkW")), 2.0f, Field<float>(m, Needed(decal), u"Width"));
                    const float height = LessMul(std::fabs(one.Get<float>(u"m_ShrinkH")), 2.0f, Field<float>(m, *decal, u"Height"));
                    if (width > 0.0f && height > 0.0f)
                        AddPuddle(m, traces, *actor, width, height);
                }
                else if (decal)
                    if (const int32_t known = PuddleOf(m, traces, decal); known >= 0)
                        TakeOut(m, traces, u"m_Splashes", known);
            }
            FireIf(m, op, adds ? 0 : 1);
        }

        void SetNumbersOfPeople(ScriptMachine& m, ScriptObject& op) // 82C0E5D8
        {
            for (ScriptObject* target : Listed(m, op, u"Targets"))
            {
                ScriptObject* const person = PersonShown(m, target);
                if (ScriptObject* const mesh = person ? Field<ScriptObject*>(m, *person, u"Mesh") : nullptr)
                    SetNumbers(m, op, Listed(m, *mesh, u"Materials"));
                else if (ScriptObject* const thing = As(m, target, u"Engine.SkeletalMeshActor"))
                {
                    ScriptObject* const own = Field<ScriptObject*>(m, *thing, u"SkeletalMeshComponent");
                    ScriptObject* const shape = own ? Field<ScriptObject*>(m, *own, u"SkeletalMesh") : nullptr;
                    if (!shape)
                        continue;
                    SetNumbers(m, op, Listed(m, *own, u"Materials"));
                    SetNumbers(m, op, Listed(m, *shape, u"Materials"));
                }
            }
        }
        void SetPictureOfPeople(ScriptMachine& m, ScriptObject& op) // 82C0E860
        {
            for (ScriptObject* target : Listed(m, op, u"Targets"))
                if (ScriptObject* const person = PersonShown(m, target))
                    if (ScriptObject* const mesh = Field<ScriptObject*>(m, *person, u"Mesh"))
                        for (ScriptObject* one : Listed(m, *mesh, u"Materials"))
                            if (ScriptObject* const material = As(m, one, u"Engine.MaterialInstanceConstant"))
                                SetMaterialTexture(m, *material, Field<ScriptName>(m, op, u"ParamName"), Field<ScriptObject*>(m, op, u"NewTexture"));
        }

        // 82C0D1F0: the light around people gets the values that the step has other than its class
        void ChangeLight(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const Members own = Inside(m, op, u"UserSettings");
            const Members usual = Inside(m, *m.DefaultObject(m.World().Refer(op.type->id.package, op.type->id.object)), u"UserSettings");
            for (ScriptObject* target : Listed(m, op, u"Targets"))
            {
                ScriptObject* const person = PersonShown(m, target);
                if (!person)
                    continue;
                ScriptObject& light = Needed(Field<ScriptObject*>(m, *person, u"LightEnvironment"));
                SwitchLight(m, state, light, Field<bool>(m, op, u"Enabled"));
                using Colour = std::array<float, 4>;
                for (const char16_t* name : { u"AmbientShadowColor", u"AmbientGlow", u"MaxModulatedShadowColor" })
                    if (own.Get<Colour>(name) != usual.Get<Colour>(name))
                        Field<Colour>(m, light, name) = own.Get<Colour>(name);
                for (const char16_t* name : { u"MinTimeBetweenFullUpdates", u"LightingBoundsScale", u"LightDesaturation", u"LightDistance", u"ShadowDistance", u"ModShadowFadeoutTime", u"ModShadowFadeoutExponent",
                         u"DominantShadowTransitionStartDistance", u"DominantShadowTransitionEndDistance", u"BouncedLightingFactor", u"MinShadowAngle" })
                    if (own.Get<float>(name) != usual.Get<float>(name))
                        Field<float>(m, light, name) = own.Get<float>(name);
                for (const char16_t* name : { u"bCastShadows", u"bCompositeShadowsFromDynamicLights", u"bSynthesizeDirectionalLight", u"bSynthesizeSHLight", u"bForceAllowLightEnvSphericalHarmonicLights", u"bRequiresNonLatentUpdates" })
                    if (own.Get<bool>(name) != usual.Get<bool>(name))
                        Field<bool>(m, light, name) = own.Get<bool>(name);
                // The original takes this one from the class and not from the step.
                if (own.Get<bool>(u"bDynamic") != usual.Get<bool>(u"bDynamic"))
                    Field<bool>(m, light, u"bDynamic") = usual.Get<bool>(u"bDynamic");
                FollowActor(m, state, *person, false);
            }
        }
        void SwitchLightOfPeople(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82C0D110
        {
            CallTargets(m, state, op);
            if (HasImpulse(m, op, 0))
                ChangeLight(m, state, op);
            else if (HasImpulse(m, op, 1))
                for (ScriptObject* target : Listed(m, op, u"Targets"))
                    if (As(m, target, u"SHGame.SHPawn"))
                        throw NotWritten("the light around a person as it was at first"); // 8236FC10
        }

        // ---- Values ----

        ScriptObject* StoredIn(ScriptMachine& m, EngineState& state) { return As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"OurGameFramework.OurGameInfo"); }
        int32_t PlaceStored(ScriptMachine& m, ScriptObject& game, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, game, u"StoredKismetVariables");
            for (int32_t i = 0; i < all.count; i++)
                if (InList(m, game, u"StoredKismetVariables", all, i).Get<ScriptName>(u"VariableName") == name)
                    return i;
            return -1;
        }
        template <typename F> void EachValue(ScriptMachine& m, ScriptObject& op, const Members& stored, const F& pair)
        {
            pair(Field<std::u16string>(m, op, u"StringData"), stored.Get<std::u16string>(u"StringValue"));
            pair(Field<float>(m, op, u"FloatData"), stored.Get<float>(u"FloatValue"));
            pair(Field<ScriptObject*>(m, op, u"ObjectData"), stored.Get<ScriptObject*>(u"ObjectValue"));
            pair(Field<int32_t>(m, op, u"IntData"), stored.Get<int32_t>(u"IntValue"));
            pair(Field<bool>(m, op, u"BoolData"), stored.Get<bool>(u"BoolValue"));
        }
        void Store(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82A5CAE0, 82A62CD8
        {
            ScriptObject* const game = StoredIn(m, state);
            if (!game)
                return;
            const ScriptName name = Field<ScriptName>(m, op, u"VariableName");
            ScriptArray& all = Field<ScriptArray>(m, *game, u"StoredKismetVariables");
            int32_t at = PlaceStored(m, *game, name);
            if (at == -1)
                InsertInArray(ElementOf(m, *game, u"StoredKismetVariables"), all, at = all.count, 1);
            const Members stored = InList(m, *game, u"StoredKismetVariables", all, at);
            stored.Get<ScriptName>(u"VariableName") = name;
            EachValue(m, op, stored, [](const auto& own, auto& there) { there = own; });
        }
        void Retrieve(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82A5C9A8
        {
            ScriptObject* const game = StoredIn(m, state);
            const int32_t at = game ? PlaceStored(m, *game, Field<ScriptName>(m, op, u"VariableName")) : -1;
            if (at != -1)
                EachValue(m, op, InList(m, *game, u"StoredKismetVariables", Field<ScriptArray>(m, *game, u"StoredKismetVariables"), at), [](auto& own, const auto& there) { own = there; });
            Fire(Output(m, op, at != -1 ? 0 : 1));
        }

        // 82953410: variables of the targets get values that the step has as text
        void ModifyProperties(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray &changes = Field<ScriptArray>(m, op, u"Properties"), &targets = Field<ScriptArray>(m, op, u"Targets");
            for (int32_t i = 0; changes.count > 0 && i < targets.count; i++) // which may grow meanwhile
            {
                ScriptObject* const target = At(targets, i);
                if (!target)
                    continue;
                for (int32_t k = 0; k < changes.count; k++)
                {
                    const Members change = InList(m, op, u"Properties", changes, k);
                    if (!change.Get<bool>(u"bModifyProperty"))
                        continue;
                    if (const auto it = m.Use(target)->type->by_name.find(change.Get<ScriptName>(u"PropertyName")); it != target->type->by_name.end())
                        ValueReader(m.Program(), m.World(), target).Read(*it->second, change.Get<std::u16string>(u"PropertyValue").c_str(), target->data + it->second->offset);
                    else if (Is(m, *target, u"Engine.Controller"))
                        AppendNew(m, op, u"Targets", Field<ScriptObject*>(m, *target, u"Pawn")); // it may be the pawn's
                }
            }
        }
    }

    bool ActivateGameStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82A5AC00: // ActivatePostProcess
            CallTargets(m, state, op);
            ForPlayers(m, state, op, ChangePicture);
            return true;
        case 0x82A5B190: // ActivatePriorityPostProcess
            CallTargets(m, state, op);
            ForPlayers(m, state, op, HasImpulse(m, op, 0) ? AddPicture : DropPicture);
            return true;
        case 0x826E2060: AttachToEvent(m, state, op); return true;
        case 0x82A5A168: // BackgroundMusic
            CallTargets(m, state, op);
            // VERIFIED_NOOP: the rest counts whether the console's own music player may play (829FC618). A PC has none.
            return true;
        case 0x82C0C620: AttachToSocket(m, state, op); return true;
        case 0x82C0FFD0: PutBeforePlayer(m, state, op); return true;
        case 0x826DDA08: // SetCameraTarget
        {
            ScriptObject*& camera = Field<ScriptObject*>(m, op, u"CameraTarget") = nullptr;
            const std::u16string name = u"Cam Target";
            for (ScriptObject** one : Objects(m, state, op, &name))
                if ((camera = As(m, *one, u"Engine.Actor")))
                    break;
            CallTargets(m, state, op);
            return true;
        }
        case 0x82BFD2E8: TakeThing(m, state, op); return true;
        case 0x82BFD450: TakeKinds(m, state, op); return true;
        case 0x82BFD5E8: // SpawnInventory
            CallTargets(m, state, op);
            EachPlace(m, op, [&](ScriptObject& place) { AppearIn(m, state, place, 1, false); });
            FireIf(m, op, 0);
            return true;
        case 0x82BFD670: LayOutWhatIsMissing(m, state, op); return true;
        case 0x82BFC488: SwitchTheirLamp(m, state, op); return true;
        case 0x82BFBD20: GiveThing(m, state, op); return true;
        case 0x82BFD0A8: PutThingsDown(m, state, op); return true;
        case 0x82BFC858: CountCartridges(m, state, op); return true;
        case 0x82BFC950: NameInHand(m, state, op); return true;
        case 0x82BFDCA0: FindThingInRoom(m, op); return true;
        case 0x82BFC1F8: WearOffWeapon(m, state, op); return true;
        case 0x82C71CB0: DealDamage(m, state, op); return true;
        case 0x82C0FBD0: FireIf(m, op, state.game_was_loaded && !state.chapter_was_chosen ? 1 : 0); return true; // StartedFromSave
        case 0x82BFE808: SwitchLightning(m, state, op); return true;
        case 0x82C0E568: SetWind(m, state, op); return true;
        case 0x82C12020: ForgetFootSteps(m, state, op); return true;
        case 0x82C12120: ChangePuddles(m, state, op); return true;
        case 0x82C0E5D8: SetNumbersOfPeople(m, op); return true;
        case 0x82C0E860: SetPictureOfPeople(m, op); return true;
        case 0x82C0D110: SwitchLightOfPeople(m, state, op); return true;
        case 0x82A5CAE0: Store(m, state, op); return true;
        case 0x82A5C9A8: Retrieve(m, state, op); return true;
        case 0x82953410: ModifyProperties(m, op); return true;
        default: return false;
        }
    }
}
