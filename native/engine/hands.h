#pragma once
// What a person carries: SHGame.SHInventoryController, which knows what is in which hand, and SHGame.SHInventoryManager, the bag. How things come
// into a hand, are put away, picked up and loaded.

#include "fields.h"

#include <vector>

namespace Native
{
    // The bag. Where in it something is, or -1.
    int32_t PlaceInBag(ScriptMachine& m, ScriptObject& bag, const std::u16string& id);                                         // 82AF56E8, by what it is called
    int32_t PutInBag(ScriptMachine& m, EngineState& state, ScriptObject* bag, ScriptObject* item, bool shows = false);         // 82AF5290
    void TakeOutOfBag(ScriptMachine& m, EngineState& state, ScriptObject& bag, int32_t at, bool all);                          // 82AF5558
    int32_t PutCartridges(ScriptMachine& m, EngineState& state, ScriptObject& bag, uint8_t kind, int32_t count, bool tells);   // 82AF5F38
    int32_t TakeCartridges(ScriptMachine& m, EngineState& state, ScriptObject& bag, uint8_t kind, int32_t count);              // 82AF60B0: how many there were

    int32_t CartridgesFor(ScriptMachine& m, ScriptObject& bag, uint8_t kind); // 82AF5870: also those in the weapons that they are for

    // What the bag shows on its screen, sorted: riddles' things last, before them cartridges, gadgets, medikits and all others. A weapon that does not
    // shoot is not among it. 82AF5928
    struct BagThing
    {
        int32_t place;            // in the bag
        ScriptObject* definition; // an SHGame.SHInventoryDef
        ScriptName action;        // what can be done with it now, or none
        int32_t amount, most;     // of what a gun has loaded; otherwise how many there are, and -1
    };
    std::vector<BagThing> ThingsInBag(ScriptMachine& m, EngineState& state, ScriptObject& bag);

    void GetFirstThings(ScriptMachine& m, EngineState& state, ScriptObject& person); // function 1288 of a person, 82C1AF88: hands, and what somebody new has from the start

    // What was saved. `data`: of another kind, nothing comes back.
    void EmptyBag(ScriptMachine& m, EngineState& state, ScriptObject& bag);                                                    // 82AF6408
    void FillBag(ScriptMachine& m, EngineState& state, ScriptObject& bag, ScriptObject* data);                                 // 82AF64C8
    void FillHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject* data);                             // 82AF5030

    // The hands. `hand` is one of a controller's m_AttachPoints.
    void TakeInHand(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t hand, int32_t from_bag);                // 82AF32A8
    void PutAway(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t hand, bool for_now);                       // 82AF34B0
    void DropFromHand(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t hand);                                // 82AF2A90
    bool PutDown(ScriptMachine& m, EngineState& state, ScriptObject& hands, const std::u16string& id);                         // 82AF2DC0: something out of the bag
    bool PutDownAt(ScriptMachine& m, EngineState& state, ScriptObject& hands, const std::u16string& id, bool falls, const Vector& at, const Rotator& turned); // 82AF45B8: also out of a hand
    void TouchFound(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action);                          // the hand closes around what is picked up
    void KeepFound(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action);                           // 82AF27C0: and that is the person's now
    void LoadWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action);                          // 82AF3F08

    // What somebody does with things, as SHGame.PawnAction objects.
    void BagWasClosed(ScriptMachine& m, ScriptObject& hands, ScriptObject* what); // function 312, 82AF2578: nothing came out of it
    void DoWithHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject* action); // function 292, 82AF1490: they do that now, or as soon as the person begins with it
    void GoOnWithHands(ScriptMachine& m, EngineState& state, ScriptObject& hands);                     // each frame: what is over ends, what waited begins

    ScriptObject* MakeSaved(ScriptMachine& m, EngineState& state, const Members& saved); // 82AFBD38: out of a SHGame.SHInventory.InventorySaveData. Null if it is not known
    int32_t PlaceInBag(ScriptMachine& m, ScriptObject& bag, ScriptObject& item); // 82AF5668: the slot of a bag with the same thing, or -1
    void LetGo(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t hand);                                       // 82AF2678: what is there belongs to nobody any more
    // 82BA3A50 and function 1228 of a person: they will hear that they hold something else.
    void TellOfWeapon(ScriptMachine& m, const EngineState& state, ScriptObject& person, uint8_t cause, bool other_grasp, ScriptObject* weapon, int32_t hand, ScriptObject* model = nullptr);
    // 82AF36C8: a weapon broke. The hand holds what is left of it, or nothing. `model`: what it holds instead until the person has another grip
    void ChangeWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t hand, uint8_t cause, ScriptObject* weapon, ScriptObject* model);
    void LeaveHands(ScriptMachine& m, EngineState& state, ScriptObject& hands); // 82AF0EA0, function 300: whoever has them goes
    void MeasureWeapon(ScriptMachine& m, EngineState& state, ScriptObject& model, ScriptObject* weapon); // 82B0A208: how what strikes is formed

    ScriptObject* MovesOfSocket(ScriptMachine& m, ScriptObject& mesh, ScriptName name); // 82BAF7A8, 82BAF540: how a point of a mesh moves (SHSocketRTimeData), or null if nobody follows it
    // 82BAF718: the sockets of a mesh of one class (or all, null) remember from now on how they move, or no longer do.
    void FollowSockets(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, const char16_t* cls, bool on);
}
