#pragma once
// Things that somebody carries and switches on: flashlight, UV light, lighter, recorder and radio (SHGame.SHInventory_Gadget and below).

#include "fields.h"

namespace Native
{
    void TurnOnLight(ScriptMachine& m, EngineState& state, ScriptObject& light, bool on); // an Engine.LightComponent
    bool IsGadget(ScriptMachine& m, ScriptObject& item); // also the lamp on a weapon, which nothing in the game uses

    void ReadyGadget(ScriptMachine& m, EngineState& state, ScriptObject& item);               // function 316: what it needs before it can be used
    void TickGadget(ScriptMachine& m, EngineState& state, ScriptObject& item, float seconds); // function 320
    bool IsGadgetOn(ScriptMachine& m, ScriptObject& item);                                    // function 292
    void SwitchGadget(ScriptMachine& m, EngineState& state, ScriptObject& item, bool on);     // functions 360 and 364
    void LampInFilm(ScriptMachine& m, EngineState& state, ScriptObject& lamp, bool begins);      // function 440, 82B02140: it is out in a film that hides the player
    void UseGadget(ScriptMachine& m, EngineState& state, ScriptObject& item);                 // function 340
    void GadgetOfPerson(ScriptMachine& m, EngineState& state, ScriptObject& item, ScriptObject& person); // function 324, after what all things do

    // Functions 328, 332, 336 and 344 of any thing: where it goes to
    enum class Goes
    {
        Down, // out of the hands or the bag, into the level
        Hand,
        Bag,
        Away, // it belongs to nobody any more
    };
    void MoveItem(ScriptMachine& m, EngineState& state, ScriptObject& item, Goes where, int32_t hand = -1, bool in_holster = false);
    void ShowItem(ScriptMachine& m, EngineState& state, ScriptObject& item, bool shown); // function 284 of any thing

    // What somebody has in the first hand, or else the first in the bag, of a class. `in_hand` stays as it is if it is in the bag or nowhere.
    ScriptObject* FirstCarried(ScriptMachine& m, ScriptObject& person, const char16_t* cls, bool& in_hand, const char16_t* held_as = u"m_Item");

    // The lamps for traces
    ScriptObject* LampOf(ScriptMachine& m, ScriptObject& person, bool& in_hand);                           // 82C25A88: in the first hand or the bag
    void StartFlicker(ScriptMachine& m, ScriptObject& lamp, float seconds, int32_t times);                 // 82B038B8: only if it is on
    void StopFlicker(ScriptMachine& m, ScriptObject& lamp);                                                // 82B038E0
    void SwitchLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp, bool on, bool sound);        // 82B01F38
    void ToggleLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp, bool sound);                 // 82B01E68: the next kind of light, or off
    bool SwitchLampOf(ScriptMachine& m, EngineState& state, ScriptObject& person, uint8_t how); // 82C25728: whether it is in the hand
    bool HasLampOnWeapon(ScriptMachine& m, ScriptObject& person); // function 1516: 82C25818
    Vector AheadOfLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp);                          // function 428, 82B03388: where its cone points to
    Matrix FrontOfLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp);                          // 82AFDFD0: where its light comes from, and where to
    bool IsInLampLight(ScriptMachine& m, EngineState& state, ScriptObject& person, float least, uint8_t light); // function 1444 of a person, 82C15EB8: that the player's lamp lights them well enough
    bool SetLightType(ScriptMachine& m, EngineState& state, ScriptObject& lamp, uint8_t type);             // 82B022D0; false if it has no such light

    // recorders.cpp: the recorder and the radio, whose parts of the functions above these are
    void ReadyBlinking(ScriptMachine& m, ScriptObject& item);
    void TickRecorder(ScriptMachine& m, EngineState& state, ScriptObject& item, float seconds);
    void TickRadio(ScriptMachine& m, EngineState& state, ScriptObject& item, float seconds);
    void SwitchRecorder(ScriptMachine& m, EngineState& state, ScriptObject& item, bool on);
    void SwitchRadio(ScriptMachine& m, EngineState& state, ScriptObject& item, bool on);
    void SoundsOfPerson(ScriptMachine& m, EngineState& state, ScriptObject& item, ScriptObject& person);
    void SoundsGo(ScriptMachine& m, EngineState& state, ScriptObject& item);
}
