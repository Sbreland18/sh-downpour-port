// What the player can use from where they stand and the hints about it, on small packages made here (no game data).
// The comparison with the original is native/parity/script_test.cpp.

#include "components.h"
#include "input_hints.h"
#include "level_steps.h"
#include "offers.h"
#include "player_settings.h"
#include "player_turn.h"
#include "reach.h"
#include "sequences.h"
#include "test_words.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("QWord", "whole: A B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location Velocity Rotator: Rotation one: WorldInfo things: GeneratedEvents Components AllComponents Touching Attached flag: bHidden bPendingDelete bDeleteMe bScriptInitialized bBlockActors bStatic "
                                              "bCollideActors bCollideWorld bWorldGeometry bMovable bProjTarget bIgnoreRigidBodyPawns bForceOctreeSNFilter bMoveIgnoresDestruction bShadowParented bTickIsDisabled bNoEncroachCheck bAlwaysEncroachCheck bCollideComplex bComponentOutsideWorld bIsMoving bStationary one: Owner Base CollisionComponent PhysicsVolume real: DrawScale "
                                              "LastRenderTime Vector: DrawScale3D PrePivot");
        words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius");
        words.Structure("LightingChannelContainer", "flag: bInitialized Static Dynamic CompositeDynamic");
        const int32_t shape = cls("PrimitiveComponent", root, "one: Owner Matrix: LocalToWorld CachedParentToWorld BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation LightingChannelContainer: LightingChannels real: Scale "
                                                              "BoundsScale LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LastRenderTime whole: Scene things: DecalList DecalsToReattach byte: TickGroup flag: bAttached bNeedsReattach "
                                                              "bNeedsUpdateTransform CollideActors BlockActors BlockRigidBody BlockZeroExtent BlockNonZeroExtent AlwaysCheckCollision AbsoluteTranslation AbsoluteRotation AbsoluteScale bAcceptsLights "
                                                              "bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow bCastDynamicShadow bWasSNFiltered one: FogVolumeComponent LightEnvironment "
                                                              "PreviousLightEnvironment ShadowParent BodyInstance PhysMaterialOverride");
        cls("WorldInfo", actor, "one: Game ControllerList PawnList real: TimeSeconds byte: NetMode flag: bBegunPlay");
        cls("GameEngine", root, "things: GamePlayers"), cls("LocalPlayer", root, "one: Actor");
        cls("Pawn", actor, "whole: Health one: Controller NextPawn real: BaseEyeHeight EyeHeight one: CylinderComponent"), cls("CylinderComponent", shape, "real: CollisionRadius CollisionHeight");
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: PlayerInput flag: bCinematicMode");
        return m.Finish();
    }

    std::vector<uint8_t> Input()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        Words words{ t, {} };
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        words.Structure("Pointer", "whole: Dummy"), words.Structure("InputAliasSet", "name: Name"), words.Structure("Spot", "real: X Y"), words.Structure("HintAlign", "one: Object name: Socket Spot: Offset");
        words.Structure("InputCommandSet", "name: Name InputAliases"), words.Structure("RuleData", "name: Alias text: InputAvatarSubtype name: ActionTextID ActionAvatar HintAlign: HintAlign flag: bShowHint");
        words.Structure("InteractionInfo", "name: Input Action ActionIcon text: CustomIcon flag: bShowHint bNotActive HintAlign: HintAlign");
        const int32_t layer = cls("InputLayer", anything, "flag: bIsDirty InputCommandSet: ActiveCommandSet name: DefaultCommandSetName");
        const auto delegates = [&](const char* name) { return t.List(name, "DelegateProperty"); };
        std::vector<Member> of_rules = words("things: Rules names: ActiveAliases");
        of_rules.push_back(delegates("RuleAddedDelegates")), of_rules.push_back(delegates("RulesRemovedDelegates"));
        t.Class("InputLayer_Rules", layer, of_rules);
        cls("InputLayers", anything, "things: Layers"), cls("InputAliases", anything, "list-InputAliasSet: AliasSets Pointer: ActiveAliasSet");
        std::vector<Member> of_rule = words("byte: Transparency State Result real: ElapsedTime one: Owner things: AcceptableEvents");
        of_rule.push_back(delegates("RuleStateDelegates"));
        const int32_t rule = t.Class("InputRule", anything, of_rule);
        cls("InputRule_SimpleInput", rule, "RuleData: Data"), cls("InputRule_SimpleSequence", rule, "list-RuleData: Rules whole: CurrentRule");
        cls("InputRule_Roll", rule, "byte: Controller Direction text: InputAvatarSubtype name: ActionTextID ActionAvatar HintAlign: HintAlign flag: bShowHint");
        cls("OurPlayerInput", anything, "one: Layers Aliases Avatars flag: bIsDirty");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        words.Structure("Range", "real: m_1stDistXY m_1stDefAngle m_2ndDistXY m_2ndDefAngle m_MaxDistZ");
        cls("SHGameInfo", actor, "delegates: ConfigChangedDelegates one: HUD byte: SHGameDifficulty SHAdventureDifficulty list-Range: m_InteractionRangeDesc");

        // The hints
        words.Structure("Spot", "real: X Y"), words.Structure("Align", "one: Object name: Socket Spot: Offset"), words.Structure("HudHintInfo", "name: Input ActionName text: ActionIcon CustomIcon Align: Align flag: bNotActive");
        words.Structure("HudLayout", "whole: CurrentType"), words.Structure("HudHints", "list-HudHintInfo: Hints real: Time flag: bDisplayed bIsDirty"), cls("Hud", anything, "HudLayout: LayoutType HudHints: PendingHints flag: bIsDirty");
        words.Structure("InteractionInfo", "name: Input Action ActionIcon text: CustomIcon flag: bShowHint bNotActive Align: HintAlign"), cls("SHInputAvatars", anything, "");
        With(m, build, words, "SHPlayerInput", m.Import("OurGameInput", "OurPlayerInput"), "list-InteractionInfo: CurrentHints PendingHints text: LastLayerName flag: bNeedsUpdateHud",
             { { "UpdateHud", "", "" }, { "SequenceRuleAdded", "one: Rule", "" }, { "SequenceRulesRemoved", "one: Layer", "" } });

        // The player, whose settings are numbers in a list
        words.Structure("Value", "byte: Type whole: Value1"), words.Structure("Setting", "whole: PropertyId Value: Data"), words.Structure("OnlineSetting", "Setting: ProfileSetting"), words.Structure("Mapping", "whole: Id byte: MappingType");
        cls("Settings", anything, "list-Mapping: ProfileMappings list-OnlineSetting: ProfileSettings");
        words.Structure("PawnStateBits", "whole: High Low");
        cls("SHPlayerPawn", cls("SHPawn", m.Import("Engine", "Pawn"), "PawnStateBits: m_PawnState byte: m_PawnType one: m_InventoryController Vector: InputMove MoveVelocity"), "");
        words.Structure("ItemData", "text: m_ID"), words.Structure("Permission", "flag: m_Charles m_Denise m_Enemies"), cls("SHInventoryDef", anything, "ItemData: m_Data Permission: m_PickupPermission"), cls("SHInventory", actor, "one: m_Definition m_Mesh");
        words.Structure("AttachPoint", "one: m_Item"), cls("Bag", anything, "list-AttachPoint: m_AttachPoints");

        // Ways to use things
        words.Structure("Start", "Vector: Position Direction");
        cls("SHInteraction", anything, "one: m_Instigator m_Target m_ExecDesc m_Data byte: m_ID m_Execution m_Type name: m_Hint list-Vector: m_TargetPoints"), cls("SHInteractionExecDesc", anything, "list-Start: m_Points");
        cls("SHInteractionData_Examine", anything, "text: m_SpeechID flag: m_GenericSpeech"), cls("SHInteractionData_OpenInventory", anything, "things: m_Sets");
        cls("SHInteractionData_ActionPointUse", anything, "name: AnimUseName AnimIdleName real: AnimUseBlendTime AnimIdleBlendTime StartAnimRate ApproachSpeed NewPawnCylinderRadius NewPawnCylinderHeight "
                                                          "flag: DoNotFinish FixRightHand SnapToTerrain TeleportOnEntryPosition DisableActorCollision DisableWorldCollision");
        words.Structure("Selected", "one: m_Actor Vector: m_TargetPoint things: m_Interactions flag: m_ForceUpdate"), words.Structure("Found", "one: m_Actor whole: m_Idx m_Num real: m_Value Vector: m_TargetPoint");
        words.Structure("AtOnce", "one: m_Actor byte: m_ActionID one: m_Request flag: m_Valid");
        std::vector<Member> of_reach = words("one: m_Pawn byte: m_State Selected: m_Selected flag: m_InCombat m_WasInCombat m_CollectOnly m_UseHighlighting m_UseAltSignalization real: m_EnumRadius m_EnableDelay things: m_EnumIList m_WhiteList "
                                             "m_CurrInRange m_PrevInRange m_InputRules list-Found: m_EnumAList list-AtOnce: m_AutoExecution whole: m_FramesToEnable list-Vector: m_DbgCurrList");
        of_reach.push_back(t.Bytes_("m_Allowed")), of_reach.push_back(t.Bytes_("m_AllowedForced"));
        t.Class("SHInteractionManager", anything, of_reach);
        cls("ActorLists", anything, "things: m_Interactions");
        cls("SHTrigger", actor, "flag: m_OfferUse m_DistFromCenter one: CylinderComponent real: m_CylRadius");

        // Things that lie about
        words.Structure("Matrix", "real: XX XY XZ XW YX YY YZ YW ZX ZY ZZ ZW WX WY WZ WW"), cls("Shape", anything, "Matrix: LocalToWorld");
        words.Structure("ItemRecord", "text: m_ItemID whole: m_ToLoad"), cls("PlayerAnimCache", anything, "list-ItemRecord: m_ItemRecords");
        cls("SHPickup", actor, "flag: m_Pickable byte: m_State one: m_Interaction m_Item names: m_Targeting");
        words.Structure("Spare", "one: m_Def"), cls("SHPickupStack_Weapon", cls("SHPickupStack", actor, "flag: m_Valid m_Enabled list-Vector: m_TarPoints"), "list-Spare: m_SpawnItem whole: m_NextIndex");
        words.Structure("WeaponBasics", "flag: m_Pickable"), cls("WeaponSpec", anything, "WeaponBasics: m_10Basic");
        cls("SHPickupFactory_Weapon", cls("SHPickupFactory", actor, "flag: m_Enabled byte: m_State one: m_ItemDef m_Model names: m_Targeting"), "one: m_XWeaponSpec");

        // Places for actions
        const int32_t entity = cls("EntityBaseInteractions", actor, "flag: m_IsEnabled one: m_CurrInteraction m_MapComponent");
        words.Structure("Tweaks", "flag: m_Snap m_Teleport real: m_ApproachSpeed");
        words.Structure("HideUser", "byte: m_PawnType");
        cls("ActionPoint2", entity, "one: m_Entry things: m_CompList m_InteractionPoints whole: m_ActiveCompIndex Tweaks: m_Tweaks flag: m_Valid one: m_HiddenPawn list-HideUser: m_DataPull m_DataHide m_UserData");
        const int32_t entry = cls("ActionPoint2Entry", anything, "one: m_ActionPoint");
        cls("ActionPoint2Entry_None", entry, ""), cls("ActionPoint2Entry_Point", entry, "real: m_Distance flag: m_FromIP m_ForcePos m_ForceDir m_CheckEntry");
        cls("ActionPoint2Entry_Line", entry, "things: m_Nodes real: m_Distance byte: m_EntryPos m_EntryDir flag: m_CheckEntry");
        cls("ActionPoint2Entry_Volume", entry, "one: m_Volume flag: m_ForcePos m_ForceDir m_CheckEntry");
        const int32_t condition = cls("ActionPoint2Condition", anything, "");
        words.Structure("OldUser", "byte: pawn_type name: anim_name idle_anim_name");
        cls("ActionPoint", entity, "things: InteractionPoints m_OfferInteractions one: m_InteractionEntry byte: TypeOfInteractions list-OldUser: Entries flag: InstantTeleportOnEntryPosition DisableActorCollision DisableWorldCollision "
                                   "real: NewPawnCylinderRadius NewPawnCylinderHeight");
        cls("EntryPositionLine", anything, ""), cls("EntryPositionPoint", anything, "real: m_Range flag: m_ForcePos m_ForceDir"), cls("InteractionPoint", actor, "real: m_Deflection flag: m_UseOwnDir");
        words.Structure("MoveRecord", "one: m_Input real: m_Duration flag: m_Valid");
        t.Class("ActionPoint2Condition_CurrentItem", condition, { t.List("m_Items", "StrProperty") }), cls("ActionPoint2Condition_PlayerMovesForward", condition, "real: m_Duration m_Deflection list-MoveRecord: m_Records");
        const int32_t part = cls("ActionPoint2Component", anything, "one: m_Owner m_Condition whole: m_Index byte: m_Type m_Xecution name: m_XHint");
        words.Structure("User", "byte: m_PawnType name: m_AnimUse m_AnimIdle real: m_AnimUseBlendTime m_AnimIdleBlendTime m_StartAnimRate m_CollCylinderRadius m_CollCylinderHeight flag: m_DoNotFinish m_FixRightHand m_CollideWithActors m_CollideWithWorld");
        words.Structure("First", "text: m_SpeechID flag: m_SpeechGeneric"), words.Structure("Next", "text: m_SpeechID flag: m_SpeechGeneric whole: m_AllowedNum");
        cls("ActionPoint2Component_Use", part, "list-User: m_AllowedUsers"), cls("ActionPoint2Component_UseItem", part, "list-User: m_AllowedUsers things: m_ItemSets flag: m_OnlyOnce m_Used");
        cls("ActionPoint2Component_Examine", part, "whole: m_ExecutionsNum First: m_FirstExecution Next: m_NextExecutions"), cls("ActionPoint2Component_BriefInfo", part, "whole: m_NextMax m_ExecNum");
        const int32_t old = cls("OfferInteraction", anything, "one: m_ActionPoint");
        cls("OfferOther", old, ""), cls("OfferTrajectory", old, ""), cls("OfferInventoryOpen", old, ""), cls("OfferInteractionHidespot", old, ""), cls("ActionPoint2Component_Trajectory", part, ""), cls("OfferSimpleActionPointUse", old, ""), cls("OfferExamine", old, "whole: m_ExecutionsNum First: m_FirstExecution Next: m_NextExecutions");
        words.Structure("OwnUser", "byte: m_PawnType name: m_AnimAction"), words.Structure("Pointer", "whole: Dummy"), cls("SHInteractionData_CustomAction", anything, "Pointer: m_Data"), cls("ActionPoint2Component_CustomAction", part, "one: m_CurrentUser list-OwnUser: m_AllowedUsers"), cls("ActionPoint2Component_HideSpot", part, ""), words.Structure("PlaceToHold", "Vector: m_Pos m_Dir"), cls("SmashableActor", entity, ""), cls("PushableObject", entity, "one: m_Manipulator flag: m_OfferHack byte: m_InteractionType list-PlaceToHold: m_EntryPoints"), cls("SHTriggerVolume", actor, "flag: m_OfferUse"), cls("EdgeActor", entity, "");
        return m.Finish();
    }

    // The framework, whose class of players keeps the settings
    std::vector<uint8_t> Framework()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        With(m, build, words, "OurPlayerController", m.Import("Engine", "PlayerController"), "one: ProfileSettings",
             { { "GetPlayerViewPoint", "Vector: Place Rotator: Turn", "", false, [](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); } } });
        return m.Finish();
    }

    bool Near(const Vector& a, const Vector& b) { return std::fabs(a.x - b.x) < 0.01f && std::fabs(a.y - b.y) < 0.01f && std::fabs(a.z - b.z) < 0.01f; }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameInput", Input() }, std::pair{ u"OurGameFramework", Framework() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        RegisterPlayerTurns(machine, state);
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto word = [&](ScriptObject& o, const char16_t* n) { return world.Names().Text(Field<ScriptName>(machine, o, n)); };
        const auto nameof = [&](const char16_t* text) { return machine.NameFrom(text); };
        const auto fails = [](const auto& what, const char* text) {
            try
            {
                what();
            }
            catch (const std::exception& e) // NotWritten or ScriptError
            {
                if (std::string(e.what()).find(text) != std::string::npos)
                    return true;
                std::printf("      it says: %s\n", e.what());
            }
            return false;
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto put = [&](ScriptObject& o, const char16_t* list, ScriptObject* what) {
            ScriptArray& all = Field<ScriptArray>(machine, o, list);
            InsertInArray(ElementOf(machine, o, list), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = what;
        };
        const auto more = [&](ScriptObject& o, const char16_t* list) {
            ScriptArray& all = Field<ScriptArray>(machine, o, list);
            InsertInArray(ElementOf(machine, o, list), all, all.count, 1);
            return InList(machine, o, list, all, all.count - 1);
        };
        const auto at = [&](ScriptObject& o, const char16_t* list, int32_t i) { return InList(machine, o, list, Field<ScriptArray>(machine, o, list), i); };
        const auto count = [&](ScriptObject& o, const char16_t* list) { return Field<ScriptArray>(machine, o, list).count; };
        const auto clear = [&](ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(machine, o, list), Field<ScriptArray>(machine, o, list), 0); };
        const auto run = [&](ScriptObject& o, const char16_t* name, ScriptObject* with = nullptr) {
            alignas(16) std::byte block[32]{}, answer[32]{};
            const ScriptFunction& f = *machine.FindFunction(o, nameof(name));
            if (!f.parameters.empty())
                *reinterpret_cast<ScriptObject**>(block + f.parameters[0]->offset) = with;
            machine.Call(o, f, block, answer);
        };

        // Somebody who plays, with settings, keys and the hints about these
        ScriptObject &info = make(u"Engine.WorldInfo"), &game = make(u"SHGame.SHGameInfo"), &engine = make(u"Engine.GameEngine"), &person = make(u"Engine.LocalPlayer"), &player = make(u"OurGameFramework.OurPlayerController");
        ScriptObject &settings = make(u"SHGame.Settings"), &body = make(u"SHGame.SHPlayerPawn"), &keys = make(u"SHGame.SHPlayerInput"), &names = make(u"OurGameInput.InputAliases"), &hud = make(u"SHGame.Hud");
        state.levels.emplace_back().actors = { &info }, state.engine = &engine, in(info, u"Game") = &game;
        const auto set = [&](int32_t which, int32_t value) {
            clear(settings, u"ProfileMappings"), clear(settings, u"ProfileSettings");
            more(settings, u"ProfileMappings").Get<int32_t>(u"Id") = 1, more(settings, u"ProfileMappings").Get<int32_t>(u"Id") = which;
            more(settings, u"ProfileSettings").Inside(u"ProfileSetting").Get<int32_t>(u"PropertyId") = 1;
            const Members one = more(settings, u"ProfileSettings").Inside(u"ProfileSetting");
            one.Get<int32_t>(u"PropertyId") = which, one.Inside(u"Data").Get<int32_t>(u"Value1") = value, one.Inside(u"Data").Get<uint8_t>(u"Type") = 1;
        };
        {
            const bool nobody = PlayerSetting(machine, state, 5) == -1;
            put(engine, u"GamePlayers", nullptr), put(engine, u"GamePlayers", &person), in(person, u"Actor") = &player;
            const bool none = PlayerSetting(machine, state, 5) == -1;
            in(player, u"ProfileSettings") = &settings, set(5, 77);
            const bool known = PlayerSetting(machine, state, 5) == 77 && PlayerSetting(machine, state, 6) == -1;
            at(settings, u"ProfileSettings", 1).Inside(u"ProfileSetting").Inside(u"Data").Get<uint8_t>(u"Type") = 2;
            const bool other_kind = PlayerSetting(machine, state, 5) == 0;
            at(settings, u"ProfileMappings", 1).Get<uint8_t>(u"MappingType") = 1;
            Expect(nobody && none && known && other_kind && PlayerSetting(machine, state, 5) == -1, "the settings of whoever plays");
            byte(game, u"SHGameDifficulty") = 2, byte(game, u"SHAdventureDifficulty") = 1;
            const bool own = GameDifficulty(machine, state, game) == 2 && AdventureDifficulty(machine, state, game) == 1;
            byte(game, u"SHGameDifficulty") = byte(game, u"SHAdventureDifficulty") = 3, set(42, 2);
            const bool chosen = AdventureDifficulty(machine, state, game) == 2 && GameDifficulty(machine, state, game) == 1;
            set(12, 0);
            Expect(own && chosen && AdventureDifficulty(machine, state, game) == 0 && GameDifficulty(machine, state, game) == 0, "how hard the game is, also from the settings");
            byte(game, u"SHAdventureDifficulty") = 0;
        }

        // Whose reach it is, from its beginning to its end
        {
            ScriptObject &reach = make(u"SHGame.SHInteractionManager"), &other = make(u"SHGame.SHInteractionManager"), &man = make(u"SHGame.SHPlayerPawn");
            const auto listeners = [&] { return count(game, u"ConfigChangedDelegates"); };
            state.world = &info;
            BeginReach(machine, state, reach, &man);
            Expect(yes(reach, u"m_CollectOnly") && listeners() == 0 && !yes(reach, u"m_UseAltSignalization"), "only a player can do more than take things");
            in(man, u"Controller") = &player, set(12, 1), BeginReach(machine, state, reach, &man);
            Expect(!yes(reach, u"m_CollectOnly") && listeners() == 1 && in(reach, u"m_Pawn") == &man && whole(reach, u"m_FramesToEnable") == -1, "and hears when the settings change");
            BeginReach(machine, state, reach, &man), BeginReach(machine, state, other, &man);
            const ScriptDelegate* const all = reinterpret_cast<const ScriptDelegate*>(Field<ScriptArray>(machine, game, u"ConfigChangedDelegates").data);
            Expect(listeners() == 2 && all[0].object == &reach && all[1].object == &other && all[0].function == nameof(u"HandleConfigChanges"), "once each");
            byte(game, u"SHAdventureDifficulty") = 2, BeginReach(machine, state, reach, &man);
            Expect(yes(reach, u"m_UseAltSignalization"), "without hints things are shown in another way"), byte(game, u"SHAdventureDifficulty") = 0;
            put(reach, u"m_WhiteList", &info), put(reach, u"m_CurrInRange", &info), more(reach, u"m_AutoExecution"), more(reach, u"m_EnumAList");
            Inside(machine, reach, u"m_Selected").Get<ScriptObject*>(u"m_Actor") = &info;
            EndReach(machine, state, reach);
            Expect(listeners() == 1 && all[0].object == &other && !in(reach, u"m_Pawn") && !Inside(machine, reach, u"m_Selected").Get<ScriptObject*>(u"m_Actor") && count(reach, u"m_WhiteList") == 0 && count(reach, u"m_CurrInRange") == 0 && count(reach, u"m_AutoExecution") == 0 && count(reach, u"m_EnumAList") == 0, "then nothing is left of it");
            EndReach(machine, state, reach), EndReach(machine, state, other);
            Expect(listeners() == 0 && fails([&] { BeginReach(machine, state, reach, nullptr); }, "nobody"), "each ends once, and is somebody's");
            state.world = nullptr, set(12, 0);
        }

        // Hints
        const auto rule_of = [&](const char16_t* alias, uint8_t transparency) -> ScriptObject& {
            ScriptObject& rule = make(u"OurGameInput.InputRule_SimpleInput");
            byte(rule, u"Transparency") = transparency, put(rule, u"AcceptableEvents", nullptr);
            const Members data = Inside(machine, rule, u"Data");
            data.Get<ScriptName>(u"Alias") = nameof(alias), data.Get<bool>(u"bShowHint") = true, data.Get<ScriptName>(u"ActionTextID") = nameof(u"PickUp"), data.Get<ScriptName>(u"ActionAvatar") = nameof(u"Hand");
            return rule;
        };
        ScriptObject &layer = *world.Create(program.Find(u"OurGameInput.InputLayer_Rules"), u"Rules"), &about = *world.Create(program.Find(u"OurGameInput.InputLayer_Rules"), u"Interactions");
        const auto hint = [&](int32_t i) { return at(keys, u"PendingHints", i); };
        const auto key = [&](int32_t i) { return world.Names().Text(hint(i).Get<ScriptName>(u"Input")); };
        const auto shows = [&](ScriptObject& in_layer, std::initializer_list<ScriptObject*> rules) {
            clear(in_layer, u"Rules");
            for (ScriptObject* one : rules)
            {
                put(in_layer, u"Rules", one);
                if (one)
                    in(*one, u"Owner") = &in_layer;
            }
            run(keys, u"SequenceRuleAdded", *rules.begin());
            return count(keys, u"PendingHints");
        };
        {
            in(keys, u"Aliases") = &names;
            for (const char16_t* one : { u"Other", u"Pad", u"Pad" })
                more(names, u"AliasSets").Get<ScriptName>(u"Name") = nameof(one);
            auto& sets = state.named_keys[&names];
            sets.resize(3);
            sets[0][nameof(u"Take")] = { nameof(u"E") }, sets[1][nameof(u"Take")] = { nameof(u"E"), nameof(u"XboxTypeS_A") }, sets[1][nameof(u"Leave")] = { nameof(u"GamePad_Stick") }, sets[1][nameof(u"Tilt")] = { nameof(u"SIXAXIS_X") }, sets[2][nameof(u"Late")] = { nameof(u"XboxTypeS_A") };
            Inside(machine, layer, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") = nameof(u"Pad");
            ScriptObject &take = rule_of(u"Take", 1), &leave = rule_of(u"Leave", 1), &tilt = rule_of(u"Tilt", 1), &key_only = rule_of(u"XboxTypeS_B", 1), &moves = rule_of(u"SixAxis_X", 1), &late = rule_of(u"Late", 1);
            const Members align = Inside(machine, take, u"Data").Inside(u"HintAlign");
            align.Get<ScriptObject*>(u"Object") = &body, align.Get<ScriptName>(u"Socket") = nameof(u"Head"), align.Inside(u"Offset").Get<float>(u"Y") = 4;
            const bool all = shows(layer, { &take, nullptr, &leave, &tilt, &key_only, &moves, &late }) == 4 && key(0) == u"Pad:Take" && key(1) == u"Pad:Leave" && key(2) == u"Pad:Tilt" && key(3) == u"Pad:XboxTypeS_B";
            Expect(all && Field<std::u16string>(machine, keys, u"LastLayerName") == u"Rules", "a hint for each thing to press that a gamepad has a key for");
            const Members to = hint(0).Inside(u"HintAlign");
            Expect(hint(0).Get<ScriptName>(u"Action") == nameof(u"PickUp") && hint(0).Get<ScriptName>(u"ActionIcon") == nameof(u"Hand") && hint(0).Get<bool>(u"bShowHint") && !hint(0).Get<bool>(u"bNotActive") && to.Get<ScriptObject*>(u"Object") == &body &&
                       to.Get<ScriptName>(u"Socket") == nameof(u"Head") && to.Inside(u"Offset").Get<float>(u"Y") == 4, "with what it says, its picture and its place");
            byte(take, u"Transparency") = 0;
            const bool hides = shows(layer, { &take, &leave }) == 1;
            byte(leave, u"State") = 1, byte(leave, u"Result") = 1, byte(take, u"Transparency") = 1;
            const bool over = shows(layer, { &take, &leave }) == 1;
            byte(leave, u"Transparency") = 2;
            const bool see_through = shows(layer, { &take, &leave }) == 2;
            byte(leave, u"Transparency") = 1, byte(leave, u"Result") = 0;
            const bool undecided = shows(layer, { &take, &leave }) == 2;
            Expect(hides && over && see_through && undecided, "not for what is hidden behind another, or over");
            Inside(machine, take, u"Data").Get<std::u16string>(u"InputAvatarSubtype") = u"Hold", clear(take, u"AcceptableEvents"), Inside(machine, leave, u"Data").Get<bool>(u"bShowHint") = false;
            Expect(shows(layer, { &take, &leave }) == 1 && key(0) == u"Pad:Take.Hold" && hint(0).Get<bool>(u"bNotActive"), "a key to hold, one that does nothing now, and one that is not shown");
            Inside(machine, names, u"ActiveAliasSet").Get<int32_t>(u"Dummy") = 3, Inside(machine, layer, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") = {};
            const bool in_use = shows(layer, { &late }) == 1 && shows(layer, { &tilt }) == 0;
            Inside(machine, layer, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") = nameof(u"Unknown");
            Expect(in_use && shows(layer, { &late }) == 0, "the names of the keys that are in use, or of a set that is not there");
            Inside(machine, layer, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") = nameof(u"Pad");

            // Other kinds of rules
            ScriptObject &row = make(u"OurGameInput.InputRule_SimpleSequence"), &roll = make(u"OurGameInput.InputRule_Roll"), &plain = make(u"OurGameInput.InputRule");
            for (const char16_t* one : { u"Take", u"Leave" })
            {
                const Members step = more(row, u"Rules");
                step.Get<ScriptName>(u"Alias") = nameof(one), step.Get<bool>(u"bShowHint") = true;
            }
            whole(row, u"CurrentRule") = 1;
            const bool second = shows(layer, { &row }) == 1 && key(0) == u"Pad:Leave";
            whole(row, u"CurrentRule") = 2;
            const bool past = shows(layer, { &row }) == 0;
            whole(row, u"CurrentRule") = -1;
            Expect(second && past && shows(layer, { &row }) == 0 && shows(layer, { &plain }) == 0, "the step of a row that is next");
            yes(roll, u"bShowHint") = true;
            const bool left = shows(layer, { &roll }) == 1 && key(0) == u"Pad:XboxTypeS_LeftThumbstick.RollCW";
            byte(roll, u"Controller") = 1, byte(roll, u"Direction") = 1;
            const bool right = shows(layer, { &roll }) == 1 && key(0) == u"Pad:XboxTypeS_RightThumbstick.RollCCW";
            Field<std::u16string>(machine, roll, u"InputAvatarSubtype") = u"Own";
            Expect(left && right && shows(layer, { &roll }) == 1 && key(0) == u"Pad:XboxTypeS_RightThumbstick.Own", "a stick that is rolled");

            // For what lies about only if they are wanted
            Inside(machine, about, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") = nameof(u"Pad"), set(55, 1);
            const bool wanted = shows(about, { &take }) == 1;
            byte(game, u"SHAdventureDifficulty") = 2;
            const bool hard = shows(about, { &take }) == 0 && shows(layer, { &take }) == 1;
            byte(game, u"SHAdventureDifficulty") = 1, set(55, 0);
            Expect(wanted && hard && shows(about, { &take }) == 0, "about things around only if the player wants them and the game is not hard");

            // They go with their layer
            shows(layer, { &take }), run(keys, u"SequenceRulesRemoved", &about);
            const bool stay = count(keys, u"PendingHints") == 1;
            run(keys, u"SequenceRulesRemoved", &layer);
            Expect(stay && count(keys, u"PendingHints") == 0 && Field<std::u16string>(machine, keys, u"LastLayerName").empty(), "until nothing is left to press");

            // On the screen
            in(game, u"HUD") = &hud, Inside(machine, hud, u"LayoutType").Get<int32_t>(u"CurrentType") = 1, shows(layer, { &take, &key_only }), run(keys, u"UpdateHud");
            const Members on_screen = Inside(machine, hud, u"PendingHints");
            const auto shown = [&] { return on_screen.Get<ScriptArray>(u"Hints").count; };
            const bool waits = shown() == 0 && yes(keys, u"bNeedsUpdateHud") && count(keys, u"CurrentHints") == 0;
            Inside(machine, hud, u"LayoutType").Get<int32_t>(u"CurrentType") = 2, hint(1).Get<bool>(u"bShowHint") = false, hint(0).Get<ScriptName>(u"ActionIcon") = {}, run(keys, u"UpdateHud");
            const Members one = on_screen.InList(u"Hints", 0);
            Expect(waits && shown() == 1 && count(keys, u"CurrentHints") == 2 && one.Get<ScriptName>(u"Input") == nameof(u"Pad:Take.Hold") && one.Get<ScriptName>(u"ActionName") == nameof(u"PickUp") && one.Get<bool>(u"bNotActive") &&
                       one.Inside(u"Align").Get<ScriptObject*>(u"Object") == &body && one.Get<std::u16string>(u"ActionIcon").empty() && on_screen.Get<bool>(u"bDisplayed") && on_screen.Get<bool>(u"bIsDirty") && on_screen.Get<float>(u"Time") == 0 &&
                       yes(hud, u"bIsDirty") && !yes(keys, u"bNeedsUpdateHud"), "hints go to the screen when it has a place for them");
            const auto changes = [&](const auto& change) {
                yes(hud, u"bIsDirty") = false, run(keys, u"UpdateHud");
                const bool still = !yes(hud, u"bIsDirty");
                change(), run(keys, u"UpdateHud");
                return still && yes(hud, u"bIsDirty");
            };
            const Members second_one = hint(1);
            bool each = true;
            for (const char16_t* n : { u"Input", u"Action", u"ActionIcon" })
                each &= changes([&] { second_one.Get<ScriptName>(n) = nameof(u"New"); });
            for (const char16_t* n : { u"bShowHint", u"bNotActive" })
                each &= changes([&] { bool& flag = second_one.Get<bool>(n); flag = !flag; });
            each &= changes([&] { second_one.Inside(u"HintAlign").Get<ScriptObject*>(u"Object") = &hud; }) && changes([&] { second_one.Inside(u"HintAlign").Get<ScriptName>(u"Socket") = nameof(u"New"); });
            each &= changes([&] { second_one.Inside(u"HintAlign").Inside(u"Offset").Get<float>(u"X") = 1; });
            Expect(each && shown() == 2, "again if anything of them changes");
            ScriptObject& pictures = make(u"SHGame.SHInputAvatars");
            in(keys, u"Avatars") = &pictures, state.action_pictures[&pictures][nameof(u"Hand")] = u"img://hand", hint(0).Get<ScriptName>(u"ActionIcon") = nameof(u"Hand"), run(keys, u"UpdateHud");
            Expect(on_screen.InList(u"Hints", 0).Get<std::u16string>(u"ActionIcon") == u"img://hand" && on_screen.InList(u"Hints", 1).Get<std::u16string>(u"ActionIcon").empty(), "with the picture for what the player can do");
            clear(keys, u"PendingHints"), run(keys, u"UpdateHud");
            const bool gone = shown() == 0 && !on_screen.Get<bool>(u"bDisplayed") && on_screen.Get<float>(u"Time") == 0.15f;
            shows(layer, { &take }), hint(0).Get<std::u16string>(u"CustomIcon") = u"own";
            Expect(gone && fails([&] { run(keys, u"UpdateHud"); }, "picture of its own"), "and none; a picture of its own is refused");
            in(game, u"HUD") = nullptr, clear(keys, u"PendingHints"), clear(keys, u"CurrentHints");
        }

        // What can be used around the player, who stands at the middle and looks along x
        ScriptObject &reach = make(u"SHGame.SHInteractionManager"), &lists = make(u"SHGame.ActorLists"), &wall = make(u"Engine.CylinderComponent");
        state.entities = &lists, state.transient = &make(u"Engine.Object"), in(reach, u"m_Pawn") = &body, real(reach, u"m_EnumRadius") = 1000, real(body, u"EyeHeight") = real(body, u"BaseEyeHeight") = 50, in(body, u"CylinderComponent") = &wall;
        real(wall, u"CollisionHeight") = 90, yes(body, u"bScriptInitialized") = true, set(59, 0);
        for (int i = 0; i < 4; i++)
        {
            const Members range = more(game, u"m_InteractionRangeDesc");
            range.Get<float>(u"m_1stDistXY") = 100, range.Get<float>(u"m_1stDefAngle") = 200, range.Get<float>(u"m_2ndDistXY") = 150, range.Get<float>(u"m_2ndDefAngle") = 120, range.Get<float>(u"m_MaxDistZ") = 150;
        }
        const auto allow = [&](const char16_t* list, std::initializer_list<uint8_t> ids) {
            ScriptArray& all = Field<ScriptArray>(machine, reach, list);
            ResizeArray(ElementOf(machine, reach, list), all, int32_t(ids.size()));
            std::copy(ids.begin(), ids.end(), reinterpret_cast<uint8_t*>(all.data));
        };
        allow(u"m_Allowed", { 1, 14, 16, 17 });
        const Members chosen = Inside(machine, reach, u"m_Selected");
        const auto frame = [&]() -> ScriptObject* {
            UpdateReach(machine, state, reach);
            return chosen.Get<ScriptObject*>(u"m_Actor");
        };
        const auto way = [&](int32_t i = 0) -> ScriptObject& { return *reinterpret_cast<ScriptObject**>(chosen.Get<ScriptArray>(u"m_Interactions").data)[i]; };
        const auto thing = [&](const char16_t* kind, const Vector& place) -> ScriptObject& {
            ScriptObject& one = make(kind);
            vector(one, u"Location") = place, yes(one, u"bScriptInitialized") = true, put(lists, u"m_Interactions", &one);
            return one;
        };
        {
            ScriptObject &near_by = thing(u"SHGame.SHTrigger", { 60, 0, 0 }), &aside = thing(u"SHGame.SHTrigger", { 40, 60, 0 }), &gone = thing(u"SHGame.SHTrigger", { 20, 0, 0 });
            for (ScriptObject* one : { &near_by, &aside, &gone })
                yes(*one, u"m_OfferUse") = yes(*one, u"m_DistFromCenter") = true, in(*one, u"CylinderComponent") = &wall;
            yes(gone, u"bDeleteMe") = true, put(lists, u"m_Interactions", nullptr);
            const bool first = frame() == &near_by && byte(way(), u"m_ID") == 16 && word(way(), u"m_Hint") == u"Use" && in(way(), u"m_Target") == &near_by && in(way(), u"m_Instigator") == &body && chosen.Get<Vector>(u"m_TargetPoint").x == 60;
            Expect(first && count(lists, u"m_Interactions") == 2 && count(reach, u"m_DbgCurrList") == 2, "the thing right ahead of the player is chosen, and those that are gone are forgotten");
            yes(near_by, u"bHidden") = true;
            const bool other = frame() == &aside;
            yes(aside, u"m_OfferUse") = false;
            const bool none = frame() == nullptr;
            yes(near_by, u"bHidden") = false, vector(body, u"Location").x = 5000;
            const bool far_away = frame() == nullptr;
            put(reach, u"m_WhiteList", &near_by), vector(near_by, u"Location").x = 5060;
            Expect(other && none && far_away && frame() == &near_by, "not what is hidden, offers nothing or is far away, except if it always counts");
            vector(body, u"Location").x = 0, vector(near_by, u"Location").x = 60, clear(reach, u"m_WhiteList"), allow(u"m_Allowed", { 1, 14, 17 });
            Expect(frame() == nullptr, "nor what is not allowed now"), allow(u"m_Allowed", { 1, 14, 16, 17 });
            byte(reach, u"m_State") = 2, whole(reach, u"m_FramesToEnable") = 2;
            const bool off = frame() == nullptr && whole(reach, u"m_FramesToEnable") == 1;
            Expect(off && frame() == &near_by && byte(reach, u"m_State") == 0, "nothing while it is switched off for some frames");
            clear(lists, u"m_Interactions"), frame();
        }

        // The keys for what is chosen
        {
            ScriptObject &layers = make(u"OurGameInput.InputLayers"), &trigger = thing(u"SHGame.SHTrigger", { 60, 0, 0 }), &button = make(u"OurGameInput.InputRule_SimpleInput"), &usual = *machine.DefaultObject(world.Refer(button.type->id.package, button.type->id.object));
            yes(trigger, u"m_OfferUse") = yes(trigger, u"m_DistFromCenter") = true, in(trigger, u"CylinderComponent") = &wall, put(usual, u"AcceptableEvents", &info);
            in(keys, u"Layers") = &layers, put(layers, u"Layers", &about), in(about, u"Outer") = &layers, in(layers, u"Outer") = &keys, clear(about, u"Rules"), Field<ScriptName>(machine, about, u"Name") = nameof(u"Interactions"), in(body, u"Controller") = &player, in(player, u"PlayerInput") = &keys;
            put(reach, u"m_InputRules", nullptr), put(reach, u"m_InputRules", nullptr);
            Expect(fails([&] { frame(); }, "without a key"), "every way to use something needs a key"), put(reach, u"m_InputRules", &button), chosen.Get<ScriptObject*>(u"m_Actor") = nullptr;
            const bool one = frame() == &trigger && count(about, u"Rules") == 1 && in(button, u"Owner") == &about && Inside(machine, button, u"Data").Get<ScriptName>(u"ActionTextID") == nameof(u"Use") && count(button, u"AcceptableEvents") == 1 && count(button, u"RuleStateDelegates") == 1;
            frame();
            chosen.Get<bool>(u"m_ForceUpdate") = true, frame();
            Expect(one && count(about, u"Rules") == 1 && count(button, u"RuleStateDelegates") == 1, "the key says what can be done, once");
            yes(trigger, u"bHidden") = true, frame();
            Expect(count(about, u"Rules") == 0 && !in(button, u"Owner"), "until there is nothing");
            yes(reach, u"m_CollectOnly") = true, yes(trigger, u"bHidden") = false;
            Expect(frame() == &trigger && count(about, u"Rules") == 0, "or without a word, if it is only to be known"), clear(lists, u"m_Interactions"), frame(), yes(reach, u"m_CollectOnly") = false;
        }

        // Places for actions
        {
            ScriptObject &place = thing(u"SHGame.ActionPoint2", { 80, 0, 0 }), &none = make(u"SHGame.ActionPoint2Entry_None"), &look = make(u"SHGame.ActionPoint2Component_Examine"), &use = make(u"SHGame.ActionPoint2Component_Use"), &item = make(u"SHGame.ActionPoint2Component_UseItem");
            yes(place, u"m_IsEnabled") = true, in(place, u"m_Entry") = &none, in(none, u"m_ActionPoint") = &place;
            for (ScriptObject* one : { &look, &use, &item })
                put(place, u"m_CompList", one), in(*one, u"m_Owner") = &place, byte(*one, u"m_Xecution") = 2;
            Inside(machine, look, u"m_FirstExecution").Get<std::u16string>(u"m_SpeechID") = u"first", Inside(machine, look, u"m_NextExecutions").Get<std::u16string>(u"m_SpeechID") = u"next", Inside(machine, look, u"m_NextExecutions").Get<int32_t>(u"m_AllowedNum") = 2;
            const auto speech = [&] { return frame() ? Field<std::u16string>(machine, *in(way(), u"m_Data"), u"m_SpeechID") : u"none"; };
            const bool first = speech() == u"first" && byte(way(), u"m_ID") == 14 && in(way(), u"m_ExecDesc");
            whole(look, u"m_ExecutionsNum") = 2;
            frame(), chosen.Get<bool>(u"m_ForceUpdate") = true;
            const bool next = speech() == u"next";
            whole(look, u"m_ExecutionsNum") = 3;
            const bool enough = speech() == u"none";
            Inside(machine, look, u"m_NextExecutions").Get<int32_t>(u"m_AllowedNum") = -1;
            Expect(first && next && enough && speech() == u"next", "something to look at says one thing the first time, another later, and then nothing");
            whole(place, u"m_ActiveCompIndex") = 1;
            const bool no_use = frame() == nullptr;
            byte(body, u"m_PawnType") = 2, more(use, u"m_AllowedUsers").Get<uint8_t>(u"m_PawnType") = 1;
            const Members user = more(use, u"m_AllowedUsers"), tweaks = Inside(machine, place, u"m_Tweaks");
            user.Get<uint8_t>(u"m_PawnType") = 2, user.Get<ScriptName>(u"m_AnimUse") = nameof(u"Sit"), user.Get<ScriptName>(u"m_AnimIdle") = nameof(u"Rest"), user.Get<float>(u"m_AnimUseBlendTime") = 1, user.Get<float>(u"m_AnimIdleBlendTime") = 2, user.Get<float>(u"m_StartAnimRate") = 3;
            user.Get<float>(u"m_CollCylinderRadius") = 4, user.Get<float>(u"m_CollCylinderHeight") = 5, user.Get<bool>(u"m_FixRightHand") = user.Get<bool>(u"m_CollideWithWorld") = true, tweaks.Get<bool>(u"m_Snap") = true, tweaks.Get<float>(u"m_ApproachSpeed") = 6;
            Field<ScriptName>(machine, use, u"m_XHint") = nameof(u"SitDown"), byte(use, u"m_Type") = 1;
            const bool offered = frame() == &place && byte(way(), u"m_ID") == 1 && word(way(), u"m_Hint") == u"SitDown" && byte(way(), u"m_Type") == 1;
            ScriptObject& how = *in(way(), u"m_Data");
            Expect(no_use && offered && word(how, u"AnimUseName") == u"Sit" && word(how, u"AnimIdleName") == u"Rest" && real(how, u"AnimUseBlendTime") == 1 && real(how, u"AnimIdleBlendTime") == 2 && real(how, u"StartAnimRate") == 3 && real(how, u"NewPawnCylinderRadius") == 4 &&
                       real(how, u"NewPawnCylinderHeight") == 5 && real(how, u"ApproachSpeed") == 6 && yes(how, u"FixRightHand") && !yes(how, u"DoNotFinish") && yes(how, u"SnapToTerrain") && !yes(how, u"TeleportOnEntryPosition") && yes(how, u"DisableActorCollision") &&
                       !yes(how, u"DisableWorldCollision"), "a place to use, by those who can");
            const auto starts = [&] { return Field<ScriptArray>(machine, *in(way(), u"m_ExecDesc"), u"m_Points").count; };
            const auto start = [&](int32_t i) { return at(*in(way(), u"m_ExecDesc"), u"m_Points", i); };
            Expect(starts() == 1 && Near(start(0).Get<Vector>(u"Position"), { 0, 0, -90 }) && Near(start(0).Get<Vector>(u"Direction"), { 1, 0, 0 }), "it begins where the player is");

            // Along a line
            ScriptObject &line = make(u"SHGame.ActionPoint2Entry_Line"), &a = make(u"Engine.Actor"), &b = make(u"Engine.Actor");
            vector(a, u"Location") = { 80, -40, -90 }, vector(b, u"Location") = { 80, 40, -90 }, put(line, u"m_Nodes", &a), put(line, u"m_Nodes", &b), real(line, u"m_Distance") = 100, in(line, u"m_ActionPoint") = &place, in(place, u"m_Entry") = &line;
            const auto again = [&] { return clear(reach, u"m_WhiteList"), yes(place, u"m_IsEnabled") = false, frame(), yes(place, u"m_IsEnabled") = true, frame(); };
            byte(line, u"m_EntryPos") = 2;
            const bool nodes = again() == &place && starts() == 3 && start(1).Get<Vector>(u"Position").y == 0;
            byte(line, u"m_EntryPos") = 1;
            const bool there = again() == &place && starts() == 1 && start(0).Get<Vector>(u"Position").x == 80;
            byte(line, u"m_EntryPos") = 0;
            const bool here = again() == &place && start(0).Get<Vector>(u"Position").x == 0;
            real(line, u"m_Distance") = 70;
            Expect(nodes && there && here && again() == nullptr, "or somewhere along a line that is near"), in(place, u"m_Entry") = &none;

            // From one's bag
            whole(place, u"m_ActiveCompIndex") = 2, more(item, u"m_AllowedUsers").Get<uint8_t>(u"m_PawnType") = 2, put(item, u"m_ItemSets", &a);
            const bool bag_opens = again() == &place && byte(way(), u"m_ID") == 17 && Field<ScriptArray>(machine, *in(way(), u"m_Data"), u"m_Sets").count == 1;
            yes(item, u"m_Used") = true;
            const bool twice = again() == &place;
            yes(item, u"m_OnlyOnce") = true;
            Expect(bag_opens && twice && again() == nullptr, "a thing from the bag, some only once"), yes(item, u"m_Used") = false;

            // Conditions
            ScriptObject &holds = make(u"SHGame.ActionPoint2Condition_CurrentItem"), &bag = make(u"SHGame.Bag"), &axe = make(u"SHGame.SHInventory"), &kind = make(u"SHGame.SHInventoryDef");
            in(item, u"m_Condition") = &holds;
            const bool nothing = again() == nullptr;
            in(body, u"m_InventoryController") = &bag, more(bag, u"m_AttachPoints").Get<ScriptObject*>(u"m_Item") = &axe, in(axe, u"m_Definition") = &kind, Inside(machine, kind, u"m_Data").Get<std::u16string>(u"m_ID") = u"FireAxe";
            const bool wrong = again() == nullptr;
            ScriptArray& wanted = Field<ScriptArray>(machine, holds, u"m_Items");
            InsertInArray(ElementOf(machine, holds, u"m_Items"), wanted, 0, 1), *reinterpret_cast<std::u16string*>(wanted.data) = u"fireaxe";
            Expect(nothing && wrong && again() == &place, "only with the right thing in the hand");
            ScriptObject& walks = make(u"SHGame.ActionPoint2Condition_PlayerMovesForward");
            in(item, u"m_Condition") = &walks, real(walks, u"m_Deflection") = 0.5f, real(walks, u"m_Duration") = 1, in(body, u"Controller") = &player, in(player, u"PlayerInput") = &keys;
            const bool stands = again() == nullptr && count(walks, u"m_Records") == 0;
            vector(body, u"InputMove") = { 1, 0, 0 }, vector(body, u"MoveVelocity") = { 10, 1, 0 };
            const bool begins = again() == nullptr && count(walks, u"m_Records") == 1 && at(walks, u"m_Records", 0).Get<bool>(u"m_Valid");
            at(walks, u"m_Records", 0).Get<float>(u"m_Duration") = 2;
            const bool goes = again() == &place && count(walks, u"m_Records") == 1;
            vector(body, u"MoveVelocity") = { 0, 10, 0 };
            Expect(stands && begins && goes && again() == nullptr && !at(walks, u"m_Records", 0).Get<bool>(u"m_Valid"), "or after walking towards it for a while"), in(item, u"m_Condition") = nullptr;

            // What is not known yet
            ScriptObject &own = make(u"SHGame.ActionPoint2Component_CustomAction"), &text = make(u"SHGame.ActionPoint2Component_BriefInfo");
            put(place, u"m_CompList", &own), put(place, u"m_CompList", &text), in(own, u"m_Owner") = in(text, u"m_Owner") = &place, whole(place, u"m_ActiveCompIndex") = 3, byte(text, u"m_Xecution") = 2;
            whole(place, u"m_ActiveCompIndex") = 4, allow(u"m_Allowed", { 15 });
            const bool short_text = fails([&] { frame(); }, "short text");
            whole(text, u"m_ExecNum") = 1, chosen.Get<ScriptObject*>(u"m_Actor") = nullptr;
            Expect(short_text && frame() == nullptr, "short texts are refused");
            whole(place, u"m_ActiveCompIndex") = 9;
            Expect(fails([&] { frame(); }, "has none"), "a place without its part is an error"), yes(place, u"m_IsEnabled") = false;
            yes(thing(u"SHGame.SHTriggerVolume", {}), u"m_OfferUse") = true;
            const bool volume = fails([&] { frame(); }, "inside a volume");
            clear(lists, u"m_Interactions"), thing(u"SHGame.EdgeActor", {});
            Expect(volume && fails([&] { frame(); }, "an edge"), "so are volumes and edges"), clear(lists, u"m_Interactions");
        }

        // Things that lie about
        const auto offers = [&](ScriptObject& what) {
            std::vector<ScriptObject*> found;
            OffersOf(machine, state, what, body, found);
            return found;
        };
        const auto place_at = [&](ScriptObject& shape, const Vector& to) {
            Matrix& m = Field<Matrix>(machine, shape, u"LocalToWorld");
            m.m[3][0] = to.x, m.m[3][1] = to.y, m.m[3][2] = to.z;
        };
        const auto aims = [&](ScriptObject& way) {
            const ScriptArray& all = Field<ScriptArray>(machine, way, u"m_TargetPoints");
            return std::vector<Vector>(reinterpret_cast<Vector*>(all.data), reinterpret_cast<Vector*>(all.data) + all.count);
        };
        const auto add_place = [&](ScriptObject& o, const char16_t* list, const Vector& to) {
            ScriptArray& all = Field<ScriptArray>(machine, o, list);
            InsertInArray(ElementOf(machine, o, list), all, all.count, 1), reinterpret_cast<Vector*>(all.data)[all.count - 1] = to;
        };
        vector(body, u"InputMove") = vector(body, u"MoveVelocity") = {}, byte(body, u"m_PawnType") = 2;
        {
            ScriptObject& cart = make(u"SHGame.PushableObject"); // one can take hold of it from two sides
            yes(cart, u"m_IsEnabled") = true, byte(cart, u"m_InteractionType") = 3;
            const float ground = -real(*in(body, u"CylinderComponent"), u"CollisionHeight");
            for (const Vector& one : { Vector{ 60, 0, ground }, Vector{ 70, 0, ground } })
            {
                const Members hold = more(cart, u"m_EntryPoints");
                hold.Get<Vector>(u"m_Pos") = one, hold.Get<Vector>(u"m_Dir") = { 1, 0, 0 };
            }
            const auto hold = [&](int32_t i) { return InList(machine, cart, u"m_EntryPoints", Field<ScriptArray>(machine, cart, u"m_EntryPoints"), i); };
            const auto one = offers(cart);
            Expect(one.size() == 1 && byte(*one[0], u"m_ID") == 19, "something heavy that one can push");
            hold(1).Get<Vector>(u"m_Dir") = { -1, 0, 0 };
            const bool other_side = offers(cart).size() == 1;
            hold(0).Get<Vector>(u"m_Pos") = { 81, 0, ground };
            Expect(other_side && offers(cart).empty(), "from where its handles are, close by");
            hold(0).Get<Vector>(u"m_Pos") = { 60, 0, ground }, yes(cart, u"m_OfferHack") = true;
            const bool not_at_once = offers(cart).empty();
            Expect(not_at_once && offers(cart).size() == 1, "but not at once after one lets go");
            in(cart, u"m_Manipulator") = &body;
            const auto stop = offers(cart);
            yes(cart, u"m_IsEnabled") = false;
            const auto must = offers(cart);
            Expect(stop.size() == 1 && must.size() == 1 && byte(*stop[0], u"m_ID") == 20 && byte(*must[0], u"m_ID") == 20, "who holds it can let go");
            in(cart, u"m_Manipulator") = &cart, in(cart, u"m_CurrInteraction") = nullptr;
            const bool somebody_else = offers(cart).empty();
            in(cart, u"m_Manipulator") = nullptr;
            const bool off = offers(cart).empty();
            yes(cart, u"m_IsEnabled") = true, in(cart, u"m_CurrInteraction") = &cart;
            Expect(somebody_else && off && offers(cart).empty() && GlowsWhenChosen(machine, cart), "nobody else, and not while it is used or switched off");
        }
        {
            ScriptObject &lies = make(u"SHGame.SHPickup"), &axe = make(u"SHGame.SHInventory"), &kind = make(u"SHGame.SHInventoryDef"), &shape = make(u"SHGame.Shape"), &cache = make(u"SHGame.PlayerAnimCache");
            const Members may = Inside(machine, kind, u"m_PickupPermission");
            yes(lies, u"m_Pickable") = true, place_at(shape, { 80, 0, 0 }), Inside(machine, kind, u"m_Data").Get<std::u16string>(u"m_ID") = u"Pipe", may.Get<bool>(u"m_Charles") = true;
            Expect(fails([&] { offers(lies); }, "that is empty"), "a thing to pick up without a thing is an error"), in(lies, u"m_Item") = &axe, in(axe, u"m_Definition") = &kind;
            Expect(fails([&] { offers(lies); }, "without a mesh"), "and one without a mesh"), in(axe, u"m_Mesh") = &shape;
            const auto taken = [&] { return offers(lies).size() == 1; };
            const auto ways = offers(lies);
            Expect(ways.size() == 1 && byte(*ways[0], u"m_ID") == 7 && word(*ways[0], u"m_Hint") == u"PickUp" && aims(*ways[0]).size() == 1 && aims(*ways[0])[0].x == 80, "a thing that lies there can be picked up");
            vector(lies, u"Velocity") = { 100, 0, 99 };
            const bool flies = !taken();
            vector(lies, u"Velocity") = { 60, 60, 60 }, in(lies, u"m_Interaction") = &axe;
            const bool slow_but_used = !taken();
            in(lies, u"m_Interaction") = nullptr;
            const bool slow = taken();
            yes(lies, u"m_Pickable") = false;
            const bool not_this = !taken();
            yes(lies, u"m_Pickable") = true, place_at(shape, { 160, 0, 0 });
            Expect(flies && slow_but_used && slow && not_this && !taken(), "not while it flies, if somebody has it already, or too far away"), place_at(shape, { 80, 0, 0 });
            byte(body, u"m_PawnType") = 3;
            const bool not_her = !taken();
            may.Get<bool>(u"m_Denise") = true;
            const bool her = taken();
            byte(body, u"m_PawnType") = 1;
            const bool nobody = !taken();
            may.Get<bool>(u"m_Enemies") = true;
            Expect(not_her && her && nobody && taken(), "by those who may"), byte(body, u"m_PawnType") = 2;
            state.animations = &cache;
            const bool unknown = !taken();
            more(cache, u"m_ItemRecords").Get<std::u16string>(u"m_ItemID") = u"Axe";
            const Members record = more(cache, u"m_ItemRecords");
            record.Get<std::u16string>(u"m_ItemID") = u"pipe", record.Get<int32_t>(u"m_ToLoad") = 1;
            const bool loading = !taken();
            record.Get<int32_t>(u"m_ToLoad") = 0;
            Expect(unknown && loading && taken(), "once the player's movements for it are loaded"), state.animations = nullptr;
            Field<ScriptName>(machine, *(put(lies, u"m_Targeting", nullptr), &lies), u"Name") = {};
            Expect(fails([&] { offers(lies); }, "has no bones"), "its points are on a mesh with bones"), clear(lies, u"m_Targeting");

            ScriptObject& heap = make(u"SHGame.SHPickupStack_Weapon");
            yes(heap, u"m_Valid") = yes(heap, u"m_Enabled") = true;
            Expect(fails([&] { offers(heap); }, "no next one"), "a heap of weapons without one is an error");
            more(heap, u"m_SpawnItem"), more(heap, u"m_SpawnItem").Get<ScriptObject*>(u"m_Def") = &kind;
            for (const Vector& one : { Vector{ 70, 0, 0 }, Vector{ -70, 0, 0 }, Vector{ 90, 10, 0 } })
                add_place(heap, u"m_TarPoints", one);
            const bool empty = offers(heap).empty();
            whole(heap, u"m_NextIndex") = 1;
            const auto from_heap = offers(heap);
            const bool two = from_heap.size() == 1 && aims(*from_heap[0]).size() == 2 && aims(*from_heap[0])[0].x == 90 && aims(*from_heap[0])[1].x == 70;
            whole(heap, u"m_NextIndex") = 2;
            const bool past = fails([&] { offers(heap); }, "no next one");
            whole(heap, u"m_NextIndex") = 1, yes(heap, u"m_Enabled") = false;
            const bool off = offers(heap).empty() && !GlowsNearby(machine, heap);
            Expect(empty && two && past && off && offers(make(u"SHGame.SHPickupStack")).empty(), "the next one of a heap, at the points that are ahead");

            ScriptObject &source = make(u"SHGame.SHPickupFactory"), &armoury = make(u"SHGame.SHPickupFactory_Weapon"), &weapon = make(u"SHGame.WeaponSpec");
            for (ScriptObject* one : { &source, &armoury })
                yes(*one, u"m_Enabled") = true, byte(*one, u"m_State") = 2, in(*one, u"m_ItemDef") = &kind, in(*one, u"m_Model") = &shape;
            const bool there = offers(source).size() == 1 && GlowsNearby(machine, source) && GlowsWhenChosen(machine, source);
            byte(source, u"m_State") = 1;
            const bool taken_away = offers(source).empty();
            const bool no_weapon = offers(armoury).empty();
            in(armoury, u"m_XWeaponSpec") = &weapon;
            const bool fixed = offers(armoury).empty();
            Inside(machine, weapon, u"m_10Basic").Get<bool>(u"m_Pickable") = true;
            Expect(there && taken_away && no_weapon && fixed && offers(armoury).size() == 1, "what a place for things holds, and only weapons that can be picked up");

            ScriptObject& ring = make(u"SHGame.SHTrigger"); // its edge counts
            yes(ring, u"m_OfferUse") = true, vector(ring, u"Location") = { 180, 0, 0 };
            const bool far_off = offers(ring).empty();
            real(ring, u"m_CylRadius") = 80;
            const auto edge = offers(ring);
            const bool near_by = edge.size() == 1 && Near(aims(*edge[0])[0], { 100, 0, 0 });
            vector(ring, u"Location") = { 1, 0, 0 }, real(ring, u"m_CylRadius") = 0;
            const bool one_away = offers(ring).size() == 1;
            vector(ring, u"Location") = { 0, 0, 0 }, real(ring, u"m_CylRadius") = 50;
            const auto within = offers(ring);
            Expect(far_off && near_by && one_away && within.size() == 1 && Near(aims(*within[0])[0], {}), "a place to use is as near as its edge");
        }

        // The older kind of places for actions
        {
            ScriptObject &place = make(u"SHGame.ActionPoint"), &entry = make(u"SHGame.EntryPositionPoint"), &use = make(u"SHGame.OfferSimpleActionPointUse"), &look = make(u"SHGame.OfferExamine"), &point = make(u"SHGame.InteractionPoint");
            yes(place, u"m_IsEnabled") = true, vector(place, u"Location") = { 60, 0, 0 }, Field<Rotator>(machine, place, u"Rotation").yaw = 16384;
            const bool nowhere = offers(place).empty();
            in(place, u"m_InteractionEntry") = &make(u"SHGame.EntryPositionLine");
            Expect(nowhere && fails([&] { offers(place); }, "along a line"), "old places that begin along a line are refused"), in(place, u"m_InteractionEntry") = &entry;
            real(entry, u"m_Range") = 60, in(use, u"m_ActionPoint") = in(look, u"m_ActionPoint") = &place, put(place, u"m_OfferInteractions", &use), byte(place, u"TypeOfInteractions") = 3;
            more(place, u"Entries").Get<uint8_t>(u"pawn_type") = 1;
            const bool too_far = offers(place).empty();
            real(entry, u"m_Range") = 61;
            const bool not_for_all = offers(place).empty();
            const Members user = more(place, u"Entries");
            user.Get<uint8_t>(u"pawn_type") = 2, user.Get<ScriptName>(u"anim_name") = nameof(u"Climb"), user.Get<ScriptName>(u"idle_anim_name") = nameof(u"Hang"), yes(place, u"DisableWorldCollision") = true, real(place, u"NewPawnCylinderRadius") = 7, real(place, u"NewPawnCylinderHeight") = 8;
            const auto ways = offers(place);
            Expect(too_far && not_for_all && ways.size() == 1 && byte(*ways[0], u"m_ID") == 1 && byte(*ways[0], u"m_Type") == 3 && aims(*ways[0])[0].x == 60, "an old place is used by those who can, from near by");
            if (ways.empty())
                throw std::runtime_error("no way to use an old place");
            ScriptObject &how = *in(*ways[0], u"m_Data"), &desc = *in(*ways[0], u"m_ExecDesc");
            Expect(word(how, u"AnimUseName") == u"Climb" && word(how, u"AnimIdleName") == u"Hang" && yes(how, u"DisableWorldCollision") && !yes(how, u"DisableActorCollision") && !yes(how, u"TeleportOnEntryPosition") && real(how, u"NewPawnCylinderRadius") == 7 &&
                       real(how, u"NewPawnCylinderHeight") == 8, "with what it says about them");
            const auto begins = [&](const Vector& where, const Vector& facing) {
                const auto now = offers(place);
                const Members start = at(*in(*now.at(0), u"m_ExecDesc"), u"m_Points", 0);
                return Near(start.Get<Vector>(u"Position"), where) && Near(start.Get<Vector>(u"Direction"), facing);
            };
            const bool own = count(desc, u"m_Points") == 1 && begins({ 0, 0, -90 }, { 1, 0, 0 });
            yes(entry, u"m_ForcePos") = yes(entry, u"m_ForceDir") = true;
            const bool given = begins({ 60, 0, 0 }, { 0, 1, 0 });
            yes(entry, u"m_ForcePos") = yes(entry, u"m_ForceDir") = false, vector(place, u"Location").z = 100;
            const bool higher = begins({ 60, 0, 100 }, { 1, 0, 0 });
            vector(place, u"Location").z = 150;
            Expect(own && given && higher && offers(place).empty(), "it begins where the player is, or at the place if that is higher or if it says so"), vector(place, u"Location").z = 0;

            put(place, u"InteractionPoints", &point), vector(point, u"Location") = { -50, 0, 50 };
            const bool behind = offers(place).empty();
            put(place, u"InteractionPoints", &point), vector(point, u"Location") = { 50, 10, 50 };
            const auto seen = offers(place);
            Expect(behind && seen.size() == 1 && aims(*seen[0]).size() == 2 && aims(*seen[0])[1].y == 10, "its points have to be ahead"), clear(place, u"InteractionPoints");

            clear(place, u"m_OfferInteractions"), put(place, u"m_OfferInteractions", &look);
            Inside(machine, look, u"m_FirstExecution").Get<std::u16string>(u"m_SpeechID") = u"first", Inside(machine, look, u"m_NextExecutions").Get<std::u16string>(u"m_SpeechID") = u"next", Inside(machine, look, u"m_NextExecutions").Get<int32_t>(u"m_AllowedNum") = 1;
            const auto says = [&] {
                const auto now = offers(place);
                return now.empty() ? u"nothing" : byte(*now[0], u"m_ID") == 14 ? Field<std::u16string>(machine, *in(*now[0], u"m_Data"), u"m_SpeechID") : u"something else";
            };
            const bool first = says() == u"first";
            whole(look, u"m_ExecutionsNum") = 1;
            const bool next = says() == u"next";
            whole(look, u"m_ExecutionsNum") = 2;
            const bool enough = says() == u"nothing";
            Inside(machine, look, u"m_NextExecutions").Get<int32_t>(u"m_AllowedNum") = -1;
            Expect(first && next && enough && says() == u"next", "and something to look at says one thing first and another later");
            BeginChoice(machine, place), put(place, u"m_OfferInteractions", &make(u"SHGame.OfferOther"));
            Expect(fails([&] { offers(place); }, "another way") && fails([&] { BeginChoice(machine, place); }, "another way") && fails([&] { EndChoice(machine, place); }, "another way"), "other ways are refused");
            const bool glows = GlowsNearby(machine, place) && !GlowsWhenChosen(machine, place);
            in(place, u"m_CurrInteraction") = &use;
            Expect(glows && !GlowsNearby(machine, place) && offers(place).empty(), "one that somebody uses is not free");
        }

        // The limits of angles, lines and what is in the way, with places everywhere
        uint32_t luck = 1;
        const auto between = [&](double low, double high) { return low + (high - low) * ((luck = luck * 1664525u + 1013904223u) >> 8) / double(1 << 24); };
        constexpr double kDegree = 3.14159265358979 / 180;
        ScriptObject &place = make(u"SHGame.ActionPoint2"), &use = make(u"SHGame.ActionPoint2Component_Use"), &none = make(u"SHGame.ActionPoint2Entry_None"), &point = make(u"SHGame.InteractionPoint");
        yes(place, u"m_IsEnabled") = true, in(place, u"m_Entry") = &none, in(none, u"m_ActionPoint") = &place, put(place, u"m_CompList", &use), in(use, u"m_Owner") = &place, byte(use, u"m_Xecution") = 2, more(use, u"m_AllowedUsers").Get<uint8_t>(u"m_PawnType") = 2;
        {
            ScriptObject &old = make(u"SHGame.ActionPoint"), &entry = make(u"SHGame.EntryPositionPoint"), &way_in = make(u"SHGame.OfferSimpleActionPointUse");
            yes(old, u"m_IsEnabled") = true, in(old, u"m_InteractionEntry") = &entry, real(entry, u"m_Range") = 1000000, in(way_in, u"m_ActionPoint") = &old, put(old, u"m_OfferInteractions", &way_in), more(old, u"Entries").Get<uint8_t>(u"pawn_type") = 2;
            put(old, u"InteractionPoints", &point), put(place, u"m_InteractionPoints", &point);
            int wrong = 0, inside = 0;
            for (int i = 0; i < 400; i++)
            {
                // The angle is 120 degrees, so 60 to each side, but 120 closer than 100
                const int32_t yaw = int32_t(between(0, 65536));
                const bool close = i % 2 == 0, in_it = i % 4 < 2;
                const double angle = (close ? 120 : 60) + (in_it ? -0.1 : 0.1), flat = close ? between(3, 60) : between(100.5, 300), to = yaw / 65536.0 * 360 + (i % 8 < 4 ? angle : -angle);
                Field<Rotator>(machine, body, u"Rotation") = { int32_t(between(-9000, 9000)), yaw, 0 }, vector(body, u"Location") = { float(between(-50, 50)), float(between(-50, 50)), 0 };
                const Vector& here = vector(body, u"Location");
                vector(point, u"Location") = { float(here.x + flat * std::cos(to * kDegree)), float(here.y + flat * std::sin(to * kDegree)), float(between(-60, 60)) };
                inside += in_it, wrong += offers(old).empty() == in_it, wrong += offers(place).empty() == in_it;
            }
            Field<Rotator>(machine, body, u"Rotation") = {}, vector(body, u"Location") = {};
            const auto both = [&](const Vector& where) { return vector(point, u"Location") = where, (offers(old).empty() ? 0 : 1) + (offers(place).empty() ? 0 : 2); };
            Expect(wrong == 0 && inside == 200 && both({ 0, 99.999f, 0 }) == 3 && both({ 0, 100.001f, 0 }) == 0 && both({ 0, 0, 60 }) == 3 && both({ 100, 0, 0 }) == 3 && both({ 1, 0, 0 }) == 3, "how far to the side a place may be");

            real(point, u"m_Deflection") = 90;
            const bool own = both({ 141, 142, 0 }) == 1 && both({ 142, 141, 0 }) == 3;
            real(point, u"m_Deflection") = 0, yes(point, u"m_UseOwnDir") = true, vector(point, u"Location") = { 200, 0, 0 };
            wrong = 0;
            for (int i = 0; i < 200; i++)
            {
                const int32_t yaw = int32_t(between(0, 65536)), to = yaw + 32768 + int32_t((i % 2 ? 1 : -1) * (60 + (i % 4 < 2 ? -0.1 : 0.1)) / 360 * 65536);
                Field<Rotator>(machine, body, u"Rotation") = { int32_t(between(-9000, 9000)), yaw, 0 }, Field<Rotator>(machine, point, u"Rotation") = { int32_t(between(-9000, 9000)), to, 0 };
                wrong += offers(place).empty() == (i % 4 < 2);
            }
            Expect(own && wrong == 0, "or by its own angle, or from the side it looks to"), Field<Rotator>(machine, body, u"Rotation") = {}, clear(place, u"m_InteractionPoints");
        }
        {
            ScriptObject &line = make(u"SHGame.ActionPoint2Entry_Line"), &a = make(u"Engine.Actor"), &b = make(u"Engine.Actor"), &volume = make(u"SHGame.ActionPoint2Entry_Volume");
            put(line, u"m_Nodes", &a), put(line, u"m_Nodes", &b), in(line, u"m_ActionPoint") = in(volume, u"m_ActionPoint") = &place, in(place, u"m_Entry") = &line;
            int wrong = 0;
            for (int i = 0; i < 300; i++)
            {
                const auto anywhere = [&] { return Vector{ float(between(-200, 200)), float(between(-200, 200)), float(between(-200, 200)) }; };
                const Vector from = vector(a, u"Location") = anywhere(), to = vector(b, u"Location") = anywhere(), here = vector(body, u"Location") = anywhere();
                const double x = double(to.x) - from.x, y = double(to.y) - from.y, z = double(to.z) - from.z;
                const double part = std::clamp(((double(here.x) - from.x) * x + (double(here.y) - from.y) * y + (double(here.z) - from.z) * z) / (x * x + y * y + z * z), 0.0, 1.0);
                real(line, u"m_Distance") = float(std::hypot(here.x - from.x - x * part, here.y - from.y - y * part) * (i % 2 ? 1.0005 : 0.9995));
                wrong += offers(place).empty() == (i % 2 != 0);
            }
            vector(body, u"Location") = {}, vector(a, u"Location") = { 10, 20, 30 }, vector(b, u"Location") = { 50, 100, 170 }, real(line, u"m_Distance") = 1000, byte(line, u"m_EntryPos") = 2;
            const auto ways = offers(place);
            Expect(wrong == 0 && ways.size() == 1 && Near(at(*in(*ways.at(0), u"m_ExecDesc"), u"m_Points", 1).Get<Vector>(u"Position"), { 30, 60, 100 }), "how far from a line one may begin, also halfway");
            in(place, u"m_Entry") = &volume;
            Expect(fails([&] { offers(place); }, "it does not have"), "a place that begins in a volume needs one"), in(volume, u"m_Volume") = &a;
            const bool outside = offers(place).empty();
            put(a, u"Touching", &b), put(a, u"Touching", &body);
            Expect(outside && offers(place).size() == 1, "and begins for those inside"), in(place, u"m_Entry") = &none;
        }
        {
            ScriptObject& walks = make(u"SHGame.ActionPoint2Condition_PlayerMovesForward");
            in(use, u"m_Condition") = &walks, in(body, u"Controller") = &player, vector(body, u"InputMove") = { 1, 0, 0 };
            offers(place), at(walks, u"m_Records", 0).Get<float>(u"m_Duration") = 2;
            int wrong = 0;
            for (int i = 0; i < 200; i++) // at most 30 degrees to the side
            {
                const int32_t yaw = int32_t(between(0, 65536));
                const double to = yaw / 65536.0 * 360 + (i % 2 ? 1 : -1) * (30 + (i % 4 < 2 ? -0.1 : 0.1)), speed = between(1, 5);
                Field<Rotator>(machine, body, u"Rotation") = { int32_t(between(-9000, 9000)), yaw, 0 }, vector(body, u"MoveVelocity") = { float(speed * std::cos(to * kDegree)), float(speed * std::sin(to * kDegree)), 0 };
                wrong += offers(place).empty() == (i % 4 < 2);
            }
            Expect(wrong == 0, "what counts as walking forwards"), in(use, u"m_Condition") = nullptr, Field<Rotator>(machine, body, u"Rotation") = {}, vector(body, u"InputMove") = {};
        }
        {
            ScriptObject &hide = make(u"SHGame.ActionPoint2Component_HideSpot"), &other = make(u"SHGame.SHPawn");
            put(place, u"m_CompList", &hide), in(hide, u"m_Owner") = &place, byte(hide, u"m_Xecution") = 0, whole(place, u"m_ActiveCompIndex") = 1;
            const auto what = [&] {
                const auto ways = offers(place);
                return ways.empty() ? 0 : byte(*ways[0], u"m_ID") * 10 + byte(*ways[0], u"m_Execution");
            };
            const bool not_for_all = what() == 0;
            more(place, u"m_DataHide").Get<uint8_t>(u"m_PawnType") = 2;
            const bool enters = what() == 20;
            in(place, u"m_HiddenPawn") = &body;
            const bool leaves = what() == 32;
            in(place, u"m_HiddenPawn") = &other;
            const bool nobody = what() == 0;
            more(place, u"m_DataPull").Get<uint8_t>(u"m_PawnType") = 2;
            Expect(not_for_all && enters && leaves && nobody && what() == 42, "a place to hide: to go in, to come out, or to pull somebody out"), whole(place, u"m_ActiveCompIndex") = 0;
        }

        // In which ways each could ever be used, and by whom
        {
            ScriptObject &spot = make(u"SHGame.ActionPoint2"), &other = make(u"SHGame.SHPawn");
            byte(other, u"m_PawnType") = 7;
            ScriptObject* asks = &body;
            const auto ever = [&](ScriptObject& what, std::initializer_list<uint8_t> ways) {
                uint32_t which = 0, wanted = 0;
                for (uint8_t i = 0; i < 27; i++)
                    which |= uint32_t(MayOffer(machine, what, i, asks)) << i;
                for (const uint8_t way : ways)
                    wanted |= 1u << way;
                return which == wanted;
            };
            const auto only = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& part = make(kind);
                clear(spot, u"m_CompList"), put(spot, u"m_CompList", &part), in(part, u"m_Owner") = &spot;
                return part;
            };
            ScriptObject& used = only(u"SHGame.ActionPoint2Component_Use");
            const bool no_one = ever(spot, {});
            more(used, u"m_AllowedUsers").Get<uint8_t>(u"m_PawnType") = 2;
            const bool known = ever(spot, { 1 });
            ScriptObject& with_item = only(u"SHGame.ActionPoint2Component_UseItem");
            const bool none_yet = ever(spot, {}) && !DataOfItem(machine, state, with_item, body);
            more(with_item, u"m_AllowedUsers").Get<uint8_t>(u"m_PawnType") = 2;
            put(spot, u"m_CompList", &used);
            Expect(no_one && known && none_yet && ever(spot, { 1, 17 }) && DataOfItem(machine, state, with_item, body), "what a place for actions could be used for");
            asks = &other;
            const bool strangers = ever(spot, {});
            asks = nullptr;
            Expect(strangers && ever(spot, {}), "by those it knows"), asks = &body;
            only(u"SHGame.ActionPoint2Component_Examine");
            const bool examined = ever(spot, { 14 });
            only(u"SHGame.ActionPoint2Component_BriefInfo");
            const bool read = ever(spot, { 15 });
            only(u"SHGame.ActionPoint2Component_Trajectory");
            const bool no_walker = ever(spot, {});
            more(spot, u"m_UserData").Get<uint8_t>(u"m_PawnType") = 2;
            Expect(examined && read && no_walker && ever(spot, { 5 }), "to look at, to read or to walk along");
            only(u"SHGame.ActionPoint2Component_HideSpot");
            const bool not_here = ever(spot, {});
            more(spot, u"m_DataPull").Get<uint8_t>(u"m_PawnType") = 2;
            const bool pulls = ever(spot, { 4 });
            more(spot, u"m_DataHide").Get<uint8_t>(u"m_PawnType") = 2;
            const bool hides = ever(spot, { 2 });
            in(spot, u"m_HiddenPawn") = &body;
            Expect(not_here && pulls && hides && ever(spot, { 2, 3 }), "to hide in, or to pull somebody out");

            // An action of its own kind, which one begins and ends
            ScriptObject& own = only(u"SHGame.ActionPoint2Component_CustomAction");
            in(own, u"m_Owner") = &place, byte(own, u"m_Xecution") = 2;
            put(place, u"m_CompList", &own), whole(place, u"m_ActiveCompIndex") = 2;
            const int32_t here = Field<ScriptArray>(machine, place, u"m_CompList").count - 1;
            whole(place, u"m_ActiveCompIndex") = here;
            const auto now = [&] {
                const auto ways = offers(place);
                return ways.empty() ? 0 : int(byte(*ways[0], u"m_ID"));
            };
            const bool nobody = now() == 0 && ever(spot, {});
            more(own, u"m_AllowedUsers").Get<uint8_t>(u"m_PawnType") = 9, more(own, u"m_AllowedUsers").Get<uint8_t>(u"m_PawnType") = 2;
            const bool nothing = now() == 0 && ever(spot, {});
            at(own, u"m_AllowedUsers", 1).Get<ScriptName>(u"m_AnimAction") = nameof(u"Crank");
            const auto begins = offers(place);
            const int32_t number = begins.empty() ? 0 : Inside(machine, *in(*begins[0], u"m_Data"), u"m_Data").Get<int32_t>(u"Dummy");
            Expect(nobody && nothing && now() == 21 && ever(spot, { 21 }) && number == NumberOfUser(here, 1) && UserOfPlace(machine, place, number).Get<ScriptName>(u"m_AnimAction") == nameof(u"Crank"), "an action of its own kind, for those who know how");
            in(own, u"m_CurrentUser") = &body, whole(body, u"Health") = 50;
            const bool ends = now() == 22 && ever(spot, { 22 });
            in(own, u"m_CurrentUser") = &other, whole(other, u"Health") = 50;
            const bool taken = now() == 0 && ever(spot, {});
            whole(other, u"Health") = 0;
            Expect(ends && taken && now() == 21 && ever(spot, { 21 }), "one at a time, as long as they live");
            Expect(fails([&] { UserOfPlace(machine, place, NumberOfUser(here, 2)); }, "does not have") && fails([&] { UserOfPlace(machine, place, NumberOfUser(0, 0)); }, "does not have") && fails([&] { UserOfPlace(machine, place, 0); }, "does not have"), "others are an error");

            ScriptObject& text = make(u"SHGame.ActionPoint2Component_BriefInfo");
            put(place, u"m_CompList", &text), in(text, u"m_Owner") = &place, byte(text, u"m_Xecution") = 2, whole(place, u"m_ActiveCompIndex") = here + 1;
            const bool once = now() == 15;
            whole(text, u"m_ExecNum") = 1;
            const bool enough = now() == 0;
            whole(text, u"m_NextMax") = -1;
            Expect(once && enough && now() == 15, "a short text to read, as often as it may be"), whole(place, u"m_ActiveCompIndex") = 0;

            // The older places, and the rest
            ScriptObject& old = make(u"SHGame.ActionPoint");
            put(old, u"m_OfferInteractions", &make(u"SHGame.OfferSimpleActionPointUse"));
            const bool unknown_user = ever(old, {});
            more(old, u"Entries").Get<uint8_t>(u"pawn_type") = 2;
            const bool simple = ever(old, { 1 });
            for (const char16_t* way : { u"SHGame.OfferOther", u"SHGame.OfferExamine", u"SHGame.OfferInventoryOpen", u"SHGame.OfferTrajectory", u"SHGame.OfferInteractionHidespot" })
                put(old, u"m_OfferInteractions", &make(way));
            Expect(unknown_user && simple && ever(old, { 1, 2, 3, 4, 5, 14, 17 }), "an older place has a part for each way");
            ScriptObject &heap = make(u"SHGame.SHPickupStack"), &ring = make(u"SHGame.SHTrigger");
            const bool no_heap = ever(heap, {}) && ever(ring, {});
            yes(heap, u"m_Valid") = yes(ring, u"m_OfferUse") = true;
            Expect(no_heap && ever(heap, { 7 }) && ever(ring, { 16 }) && ever(make(u"SHGame.SHPickup"), { 7 }) && ever(make(u"SHGame.SHPickupFactory"), { 7 }) && ever(make(u"SHGame.SmashableActor"), {}), "things to pick up, and to touch");

            // How each is used now
            ScriptObject &lies = make(u"SHGame.SHPickup"), &way = make(u"SHGame.SHInteraction");
            in(lies, u"m_Interaction") = in(old, u"m_CurrInteraction") = &way;
            Expect(UseOf(machine, lies) == &way && UseOf(machine, old) == &way && !UseOf(machine, ring) && !UseOf(machine, spot), "each knows how it is used");
            ScriptObject &crate = make(u"SHGame.SmashableActor"), &cart = make(u"SHGame.PushableObject");
            const bool dark = !GlowsNearby(machine, crate) && !GlowsNearby(machine, cart);
            yes(crate, u"m_IsEnabled") = yes(cart, u"m_IsEnabled") = true;
            const bool glows = GlowsNearby(machine, crate) && GlowsNearby(machine, cart);
            in(cart, u"m_Manipulator") = &body;
            Expect(dark && glows && !GlowsNearby(machine, cart), "crates and carts glow while they can be used");
        }

        // Things in the way
        {
            yes(info, u"bBegunPlay") = true;
            const auto pillar = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject &o = make(kind), &c = make(u"Engine.CylinderComponent");
                yes(o, u"bMovable") = yes(o, u"bCollideActors") = yes(o, u"bBlockActors") = yes(o, u"bWorldGeometry") = true, real(o, u"DrawScale") = 1, vector(o, u"DrawScale3D") = { 1, 1, 1 };
                vector(c, u"Scale3D") = { 1, 1, 1 }, real(c, u"Scale") = real(c, u"BoundsScale") = 1, put(o, u"Components", &c), in(o, u"CollisionComponent") = &c;
                for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                    yes(c, flag) = true;
                return o;
            };
            const auto stands = [&](ScriptObject& o, const Vector& where, float radius, float height) {
                ScriptObject& c = *in(o, u"CollisionComponent");
                vector(o, u"Location") = where, real(c, u"CollisionRadius") = radius, real(c, u"CollisionHeight") = height, AttachComponent(machine, state, c, &o, ActorToWorld(machine, o));
            };
            ScriptObject &post = pillar(u"Engine.Actor"), &entry = make(u"SHGame.ActionPoint2Entry_Point");
            in(entry, u"m_ActionPoint") = &place, real(entry, u"m_Distance") = 1000, yes(entry, u"m_ForcePos") = true, in(place, u"m_Entry") = &entry;
            const Vector& goal = vector(place, u"Location") = { 48, 64, 45 }; // the way there goes from the eyes at 50, 80 along
            const auto from_end = [&](float left) { stands(post, { goal.x * (80 - left + 10) / 80, goal.y * (80 - left + 10) / 80, 50 }, 10, 40); };
            const auto open = [&] { return !offers(place).empty(); };
            const bool empty = open();
            from_end(40);
            const bool blocked = !open();
            yes(post, u"bBlockActors") = false;
            const bool airy = open();
            yes(post, u"bBlockActors") = true, from_end(7.9f);
            const bool end = open();
            from_end(8.1f);
            Expect(empty && blocked && airy && end && !open(), "what is in the way counts, but for the last bit");
            vector(place, u"Location").z = 105; // 60 up, so 100 along
            const auto steep = [&](float left) { stands(post, { goal.x * (100 - left + 12.5f) / 100, goal.y * (100 - left + 12.5f) / 100, 100 }, 10, 90); };
            steep(7.9f);
            const bool near_end = open();
            steep(8.1f);
            Expect(near_end && !open(), "also upwards");
            vector(place, u"Location").z = 44.9f, stands(post, { goal.x, goal.y, 10 }, 30, 40.1f);
            const bool low = !open();
            stands(post, { goal.x, goal.y, 10 }, 30, 39.8f);
            Expect(low && open(), "to a little above the place");

            // The body has to fit in there
            ScriptObject &size = *in(pillar(u"Engine.Actor"), u"CollisionComponent"), &ground = place;
            in(body, u"CollisionComponent") = &size, real(size, u"CollisionRadius") = 20, real(size, u"CollisionHeight") = 90, yes(entry, u"m_CheckEntry") = true, vector(ground, u"Location") = { 48, 64, 0 };
            const auto hangs = [&](float top, float aside) { stands(post, { 48 + aside, 64, top - 35 }, 10, 35); }; // the body comes down from 140 above the place, and does not meet what it begins in
            hangs(140.2f, 0);
            const bool under = open();
            hangs(139.9f, 0);
            const bool too_low = !open();
            hangs(130, 25.5f);
            const bool beside = open();
            hangs(130, 24.5f);
            const bool too_narrow = !open();
            yes(entry, u"m_CheckEntry") = false;
            Expect(under && too_low && beside && too_narrow && open(), "with room for the body, if that matters"), in(body, u"CollisionComponent") = nullptr;

            // Things that lie there, behind others
            ScriptObject &lies = pillar(u"SHGame.SHPickup"), &axe = make(u"SHGame.SHInventory"), &kind = make(u"SHGame.SHInventoryDef"), &shape = make(u"SHGame.Shape"), &corpse = pillar(u"SHGame.SHPawn");
            yes(lies, u"m_Pickable") = true, in(lies, u"m_Item") = &axe, in(axe, u"m_Definition") = &kind, in(axe, u"m_Mesh") = &shape, Inside(machine, kind, u"m_PickupPermission").Get<bool>(u"m_Charles") = true, place_at(shape, { 80, 0, 50 });
            const auto before = [&](ScriptObject& o, float left) { stands(o, { 80 - left + 10, 0, 50 }, 10, 40); };
            const auto lies_open = [&] { return !offers(lies).empty(); };
            before(post, 40);
            const bool hidden = !lies_open();
            before(post, 2.9f);
            const bool almost = lies_open();
            before(post, 3.1f);
            const bool not_almost = !lies_open();
            before(lies, 6);
            const bool itself = lies_open();
            stands(lies, { 0, 5000, 0 }, 1, 1), stands(post, { 0, 5000, 0 }, 1, 1), before(corpse, 40), yes(corpse, u"bWorldGeometry") = false;
            const bool alive = !lies_open();
            Inside(machine, corpse, u"m_PawnState").Get<int32_t>(u"Low") = 1 << 11;
            const bool dead = lies_open();
            before(post, 2.9f), stands(post, { 80 - 2.9f + 10, 0, 50 }, 10, 40);
            Expect(hidden && almost && not_almost && itself && alive && dead, "something is seen behind the dead, but not behind others");
            place_at(shape, { 48, 0, 86 }), stands(corpse, { 0, 5000, 0 }, 1, 1), stands(post, { 48 - 2.32f + 10, 0, 100 }, 10, 90); // 60 along
            const bool up = lies_open();
            stands(post, { 48 - 2.48f + 10, 0, 100 }, 10, 90);
            Expect(up && !lies_open(), "also higher up"), stands(post, { 0, 5000, 0 }, 1, 1);

            ScriptObject& ring = make(u"SHGame.SHTrigger");
            yes(ring, u"m_OfferUse") = true, vector(ring, u"Location") = { 0, 1e-6f, 0 }, real(ring, u"m_CylRadius") = 50;
            Expect(!offers(ring).empty() && std::fabs(aims(*offers(ring)[0])[0].y) < 1e-5f, "a place to use where one stands has no edge");
        }
        Expect(!CanBeUsed(machine, info) && fails([&] { offers(make(u"SHGame.EdgeActor")); }, "an edge") && fails([&] { BeginChoice(machine, make(u"SHGame.EdgeActor")); }, "an edge") && fails([&] { GlowsWhenChosen(machine, make(u"SHGame.EdgeActor")); }, "an edge") &&
                   fails([&] { GlowsNearby(machine, make(u"SHGame.EdgeActor")); }, "an edge"), "edges are refused");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
