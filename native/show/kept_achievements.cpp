#include "kept_achievements.h"

#include "../../runtime/kernel/achievements.h" // the engine has a file of that name, too
#include "achievement_list.h"
#include "menu_pointer.h"

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Native::Show
{
    Earned KeepAchievements(const std::filesystem::path& file, const std::filesystem::path& data)
    {
        constexpr uint32_t kTitle = 0x4B4E0823, kEnglish = 1;
        constexpr uint16_t kMost = 100;
        std::vector<::Achievements::Info> all;
        if (data.empty())
            for (uint16_t id = 1; id <= kMost; id++) // kept all the same
                all.emplace_back().id = id;
        else
        {
            std::ifstream from(data, std::ios::binary);
            const std::vector<char> bytes{ std::istreambuf_iterator<char>(from), {} };
            if (std::string why; !::Achievements::ParseXdbf(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), kEnglish, all, why))
                throw std::runtime_error("the achievements' names cannot be read: " + why);
        }
        ::Achievements::LoadFrom(all, file, kTitle);
        Earned earned;
        for (const ::Achievements::Info& one : all)
            if (const uint64_t when = ::Achievements::UnlockTime(one.id))
                earned[one.id] = when;
        return earned;
    }

    void KeepNew(const Earned& now)
    {
        for (const auto& [id, when] : now)
            if (!::Achievements::UnlockTime(uint16_t(id)))
                ::Achievements::Unlock(uint16_t(id));
    }

    bool ListIsOpen() { return Port::AchievementList::IsOpen(); }

    bool ListHears(SDL_Window* window, const SDL_Event& event)
    {
        using namespace Port::AchievementList;
        constexpr int kPage = 6, kAll = 1'000'000;
        const auto toggle = [&] {
            RequestToggle();
            SDL_SetWindowRelativeMouseMode(window, !IsOpen() && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)); // the cursor points at a row
        };
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_F4)
            return event.key.repeat || (toggle(), true);
        if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && (event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK || event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK))
        {
            SDL_Gamepad* const pad = SDL_GetGamepadFromID(event.gbutton.which);
            if (SDL_GetGamepadButton(pad, event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK ? SDL_GAMEPAD_BUTTON_LEFT_STICK : SDL_GAMEPAD_BUTTON_BACK))
                return toggle(), true;
        }
        if (!IsOpen())
            return false;
        switch (event.type)
        {
        case SDL_EVENT_KEY_DOWN:
            switch (event.key.scancode)
            {
            case SDL_SCANCODE_UP: Move(-1); return true;
            case SDL_SCANCODE_DOWN: Move(1); return true;
            case SDL_SCANCODE_PAGEUP: Move(-kPage); return true;
            case SDL_SCANCODE_PAGEDOWN: Move(kPage); return true;
            case SDL_SCANCODE_HOME: Move(-kAll); return true;
            case SDL_SCANCODE_END: Move(kAll); return true;
            case SDL_SCANCODE_ESCAPE: return event.key.repeat || (toggle(), true);
            default: return false;
            }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            switch (event.gbutton.button)
            {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: Move(-1); return true;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: Move(1); return true;
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: Move(-kPage); return true;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: Move(kPage); return true;
            case SDL_GAMEPAD_BUTTON_EAST: toggle(); return true;
            default: return false;
            }
        case SDL_EVENT_MOUSE_WHEEL:
            Move(event.wheel.y > 0 ? -1 : event.wheel.y < 0 ? 1 : 0);
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (event.button.button == SDL_BUTTON_RIGHT || event.button.button == SDL_BUTTON_X1)
                toggle();
            return true;
        case SDL_EVENT_MOUSE_MOTION:
        {
            int width = 0, height = 0;
            SDL_GetWindowSize(window, &width, &height);
            if (Port::MenuPointer::Hit hit; width > 0 && height > 0 && Port::MenuPointer::Find(event.motion.x / float(width), event.motion.y / float(height), hit) && hit.kind == Port::MenuPointer::Kind::ListRow)
                SetSelected(hit.index);
            return true;
        }
        default: return false;
        }
    }
}
