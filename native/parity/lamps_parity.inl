        // Which lights the picture knows, as they are in the snapshot: 82824E48 gives each of these something to draw with (variable 88)
        void RunLampsInPicture(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const std::string title = "lights the picture knows";
            uint32_t good = 0, bad = 0, out = 0;
            for (const auto& [guest, native] : m_to_native)
            {
                if (!native->type || !m_program.IsA(native->type->id, m_program.Find(u"Engine.LightComponent")) || m_world.IsClassDefault(*native) || Read32(guest + 72) == 0 || (Read32(guest + 276) & 0x80000000) == 0)
                    continue;
                const bool known = Native::IsInPicture(m_machine, *native);
                (known == (Read32(guest + 88) != 0) ? good : bad)++, out += !known;
            }
            if (good + bad == 0)
                return;
            if (m_list)
                std::printf("lights the picture knows: it leaves out %u\n", out);
            Report(title.c_str(), good, bad, 0, {}, functions, compared, untested, wrong, runs, abandoned, missing);
        }
