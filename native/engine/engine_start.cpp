#include "engine_start.h"

#include "character_parts.h"
#include "engine.h"
#include "heard_sounds.h"
#include "platform.h"
#include "player_animations.h"
#include "saving.h"
#include "sequences.h"
#include "settings_files.h"
#include "sound_modes.h"
#include "subsystems.h"
#include "text.h"

#include <algorithm>
#include <iterator>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o, const char* what) { return o ? *o : throw ScriptError(what); }

        const std::u16string* Setting(ScriptMachine& m, const char16_t* section, const char16_t* key)
        {
            const SettingsFiles* const files = m.World().Settings();
            return files ? files->Setting(u"Engine", section, key) : nullptr;
        }
        std::vector<std::u16string> SettingsList(ScriptMachine& m, const char16_t* section, const char16_t* key)
        {
            std::vector<std::u16string> values;
            const SettingsFiles* const files = m.World().Settings();
            if (const SettingsSection* const there = files ? files->Find(SettingsFiles::FileFor(u"Engine"), section) : nullptr)
                for (const std::u16string* const one : there->List(key))
                    values.push_back(*one);
            return values;
        }
        void Set(ScriptMachine& m, ScriptObject& o, const char16_t* list, const std::vector<std::u16string>& texts)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            ResizeArray(ElementOf(m, o, list), all, int32_t(texts.size()));
            std::ranges::copy(texts, reinterpret_cast<std::u16string*>(all.data));
        }

        // An object that lasts as long as the game
        ScriptObject& Make(ScriptMachine& m, const std::u16string& cls, ScriptObject* outer)
        {
            const DefinitionId id = m.Program().Find(cls);
            if (!id)
                throw ScriptError("the engine needs a class that no package has: " + std::string(cls.begin(), cls.end()));
            ScriptObject& made = Needed(m.MakeObject(id, outer, {}, nullptr), "something that the engine needs can't be made");
            KeepObject(m, &made, true);
            return made;
        }

        void MakeTexts(ScriptMachine& m, EngineState& state) // 82C51E00
        {
            ScriptObject& manager = Make(m, u"SHGame.LocalizationManager", state.engine);
            state.text_manager = &manager;
            std::vector<std::u16string> languages = SettingsList(m, u"Engine.LocalizationLanguages", u"Language"); // 82C52020
            std::ranges::reverse(languages); // both lists here are read with the last entry first (82308E28)
            for (std::u16string& one : languages)
                std::ranges::transform(one, one.begin(), [](char16_t c) { return c >= u'a' && c <= u'z' ? char16_t(c - 32) : c; }); // 8230CDD0
            Set(m, manager, u"mLanguageList", languages);
            Field<std::u16string>(m, manager, u"mSelectedLanguage") = state.language;
            std::vector<std::u16string> packages = SettingsList(m, u"Engine.DefaultLocalizationPackages", u"Package"); // 82C51ED0
            std::ranges::reverse(packages);
            for (const std::u16string& one : packages)
                LoadTexts(m, state, manager, one);
        }

        // 82578CC8: what the settings call by name
        void FindByName(ScriptMachine& m, ScriptObject& engine)
        {
            constexpr std::pair<const char16_t*, const char16_t*> kClasses[] = { { u"ConsoleClass", u"ConsoleClassName" }, { u"GameViewportClientClass", u"GameViewportClientClassName" },
                { u"DataStoreClientClass", u"DataStoreClientClassName" }, { u"LocalPlayerClass", u"LocalPlayerClassName" }, { u"OnlineSubsystemClass", u"DefaultOnlineSubsystemName" } };
            for (const auto& [field, name] : kClasses)
            {
                const DefinitionId cls = m.Program().Find(Field<std::u16string>(m, engine, name));
                if (!cls)
                    throw ScriptError("the settings name a class that no package has");
                Field<ScriptObject*>(m, engine, field) = Persons::ClassObject(m, cls);
            }
            constexpr std::pair<const char16_t*, const char16_t*> kObjects[] = { { u"DefaultMaterial", u"DefaultMaterialName" }, { u"DefaultDecalMaterial", u"DefaultDecalMaterialName" },
                { u"EmissiveTexturedMaterial", u"EmissiveTexturedMaterialName" }, { u"SceneCaptureReflectActorMaterial", u"SceneCaptureReflectActorMaterialName" },
                { u"SceneCaptureCubeActorMaterial", u"SceneCaptureCubeActorMaterialName" }, { u"DefaultFogVolumeMaterial", u"DefaultFogVolumeMaterialName" },
                { u"DefaultUICaretMaterial", u"DefaultUICaretMaterialName" }, { u"DefaultTexture", u"DefaultTextureName" }, { u"DefaultPhysMaterial", u"DefaultPhysMaterialName" },
                { u"DefaultPostProcess", u"DefaultPostProcessName" }, { u"RandomAngleTexture", u"RandomAngleTextureName" }, { u"DefaultSound", u"DefaultSoundName" } };
            for (const auto& [field, name] : kObjects)
                if (const std::u16string& path = Field<std::u16string>(m, engine, name); !path.empty())
                    Field<ScriptObject*>(m, engine, field) = m.Use(m.World().Find(path));
        }

        void OpenWindow(ScriptMachine& m, EngineState& state) // 825BF670
        {
            ScriptObject& engine = *state.engine;
            const ScriptObject& kind = Needed(Field<ScriptObject*>(m, engine, u"GameViewportClientClass"), "an engine without a kind of window");
            ScriptObject& window = Needed(m.MakeObject(kind.stored, &engine, {}, nullptr), "the engine's window can't be made");
            Field<ScriptObject*>(m, engine, u"GameViewport") = &window;
            const ScriptFunction* const begins = m.FindFunction(window, m.NameFrom(u"Init"));
            if (!begins || begins->parameters.empty())
                throw ScriptError("a window that does not begin");
            std::u16string wrong;
            bool begun = false;
            m.Event(window, *begins, {}, [&](const std::byte* block) { wrong = *reinterpret_cast<const std::u16string*>(block + begins->parameters[0]->offset); },
                reinterpret_cast<std::byte*>(&begun));
            if (!begun)
                throw ScriptError("the engine's window: " + std::string(wrong.begin(), wrong.end()));
        }
    }

    bool LoadTexts(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name)
    {
        auto known = std::ranges::find_if(state.texts, [&](const auto& one) { return Folded(one.first) == Folded(name); });
        if (known == state.texts.end()) // 82C529A8
        {
            ScriptObject& info = Make(m, u"SHGame.LocalizedPackageInfo", &manager);
            Field<std::u16string>(m, info, u"mPackageShortName") = name;
            known = state.texts.insert(state.texts.end(), { name, &info });
        }
        ScriptObject& info = *m.Use(known->second);
        Field<int32_t>(m, info, u"mRefCount")++;
        if (Field<int32_t>(m, info, u"mPackageLoadingCount") > 0 || Field<ScriptArray>(m, info, u"mLoadedPackages").count > 0)
            return true;
        const auto package = [&](const std::u16string& language) { return name + u"-" + (Folded(language) == u"int" ? u"eng" : Folded(language)) + u"_SF"; }; // 82C51C20
        const auto there = [&](const std::u16string& one) { return state.load_package && (!state.has_package || state.has_package(one)); };
        std::u16string wanted = package(state.language);
        if (!there(wanted))
            wanted = package(Field<std::u16string>(m, manager, u"mDefaultLanguage"));
        if (!there(wanted))
        {
            m.Warn("texts that are in no language");
            return false;
        }
        Field<int32_t>(m, info, u"mPackageLoadingCount")++;
        state.load_package(wanted, [&m, &info, wanted](ScriptObject* loaded) { // 82C52620
            Field<int32_t>(m, info, u"mPackageLoadingCount")--;
            if (!loaded)
                return m.Warn("texts that can't be loaded");
            Append(m, info, u"mLoadedPackages", loaded);
            Field<ScriptObject*>(m, info, u"mLocalizationTable") = m.Use(m.World().Find(wanted.substr(0, wanted.size() - 3) + u".LocalizationTable"));
        });
        return true;
    }

    void LoadTextsOf(ScriptMachine& m, EngineState& state, ScriptObject& holder)
    {
        if (m.World().IsClassDefault(holder))
            return;
        if (!state.text_manager)
            MakeTexts(m, state);
        const ScriptArray& names = Field<ScriptArray>(m, holder, u"mPackages");
        for (int32_t i = 0; i < names.count; i++)
            LoadTexts(m, state, *state.text_manager, std::u16string(reinterpret_cast<const std::u16string*>(names.data)[i]));
    }

    void MakePresence(ScriptMachine& m, EngineState& state)
    {
        ScriptObject& presence = Make(m, u"SHGame.RichPresenceManager", state.transient);
        state.presence = &presence;
        const auto set = [&](const char16_t* name, int32_t value) { Field<int32_t>(m, presence, name) = value; };
        set(u"m_LocationCtx", 4), set(u"m_LocationVal", 0), set(u"m_ActivityCtx", 1), set(u"m_ActivityVal", 0), set(u"m_CombatCtx", 6);
        Field<bool>(m, presence, u"m_InCombat") = false, Field<float>(m, presence, u"m_ActivityTime") = 0.01f;
        constexpr int32_t kKinds[25] = { 0, 0, 0, 0, 1, 0, 0, 6, 0, 0, 3, 7, 0, 0, 0, 4, 0, 7, 9, 11, 0, 10, 7, 0, 0 };
        ScriptArray& kinds = Field<ScriptArray>(m, presence, u"m_PawnTypeIndex");
        ResizeArray(ElementOf(m, presence, u"m_PawnTypeIndex"), kinds, int32_t(std::size(kKinds)));
        std::ranges::copy(kKinds, reinterpret_cast<int32_t*>(kinds.data));
    }

    void StartEngine(ScriptMachine& m, EngineState& state)
    {
        const std::u16string* const kind = Setting(m, u"Engine.Engine", u"GameEngine");
        state.engine = &Make(m, kind ? *kind : std::u16string(u"SHGame.SHGameEngine"), state.transient);
        ScriptObject& engine = *state.engine;
        // 829FFD68: how many particles fit into the memory for their corners, four of 64 bytes each or four of 88 with two images
        const auto memory = uint32_t(Field<int32_t>(m, engine, u"MaxParticleVertexMemory"));
        Field<int32_t>(m, engine, u"MaxParticleSpriteCount") = int32_t(memory / 256);
        Field<int32_t>(m, engine, u"MaxParticleSubUVCount") = int32_t(memory / 352);
        state.playing = true;

        MakeTexts(m, state);
        state.surfaces = &Make(m, u"SHGame.SHSemanticMaterial2Manager", state.transient); // 82BF5150
        state.animations = &Make(m, u"SHGame.PlayerAnimCache", state.transient);          // 82BF54B8
        RenewAnimations(m, state);
        state.saves = &Make(m, u"SHGame.SHGameSaveRegistrator", state.transient);
        MakePresence(m, state);

        // 82576B40
        FindByName(m, engine);
        const std::u16string* const services = Setting(m, u"Engine.Engine", u"SubsystemManagerClassName");
        ScriptObject& manager = Make(m, services ? *services : std::u16string(u"Engine.SubsystemManager"), &engine);
        Field<ScriptObject*>(m, engine, u"SubsystemManager") = &manager;
        // 825BF560
        MakePlatform(m, state);
        ListServices(m, state, SettingsList(m, u"Engine.SubsystemManager", u"Subsystem"));
        if (state.sound_player) // 829F8988. The original's is an XAudio2.XAudio2Device, whose class no package has. No script knows what it adds
        {
            ScriptObject& device = Make(m, u"Engine.AudioDevice", state.transient);
            const auto number = [&](const char16_t* name, float usual) { const std::u16string* const text = Setting(m, u"XAudio2.XAudio2Device", name); return text ? std::stof(std::string(text->begin(), text->end())) : usual; };
            Field<int32_t>(m, device, u"MaxChannels") = std::clamp(int32_t(number(u"MaxChannels", 32)), 1, int32_t(state.sound_player->voices.size()));
            Field<float>(m, device, u"LowPassFilterResonance") = number(u"LowPassFilterResonance", 0.9f);
            Field<bool>(m, device, u"bGameWasTicking") = true;
            state.audio = &device, state.audible = true;
            FindSoundModes(m, state);
        }
        // The original also makes a client (XeDrv.XenonClient), the console's side of windows. No package has its class, and no script asks for it.
        OpenWindow(m, state);
    }

    MapAddress FirstMap(ScriptMachine& m)
    {
        const std::u16string *map = Setting(m, u"URL", u"LocalMap"), *options = Setting(m, u"URL", u"LocalOptions");
        if (!map)
            throw ScriptError("the settings name no first map");
        return ReadAddress(nullptr, map->substr(0, map->rfind(u'.')) + (options ? *options : std::u16string()));
    }
}
