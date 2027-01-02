        // Part of the class in script_test.cpp: the interface's films, in the port's own player and in the original's (Scaleform GFx).

        static std::string GuestAnsi(uint32_t at)
        {
            std::string out;
            for (; at && *(GuestMemory::Base() + at); at++)
                out.push_back(char(*(GuestMemory::Base() + at)));
            return out;
        }
        // The original keeps places as float, the port's scripts reckon with double: six figures say whether they mean the same
        static std::string FilmNumber(double v)
        {
            char out[40];
            std::snprintf(out, sizeof(out), "%.6g", v);
            return out;
        }
        // A GFxValue of 16 bytes: its kind at 4, what it is at 8
        static std::string FilmValue(uint32_t at)
        {
            const uint32_t kind = Read32(at + 4) & 0x8F;
            switch (kind)
            {
            case 0: return "undefined";
            case 1: return "null";
            case 2: return *(GuestMemory::Base() + at + 8) ? "true" : "false";
            case 3: { const uint64_t bits = uint64_t(Read32(at + 8)) << 32 | Read32(at + 12); return FilmNumber(std::bit_cast<double>(bits)); }
            case 4: return "'" + GuestAnsi(Read32(at + 4) & 0x40 ? Read32(Read32(at + 8)) : Read32(at + 8)) + "'"; // kept by the player
            default: return "a thing";
            }
        }

        void RunFilms(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            namespace Flash = Native::Flash;
            (void)abandoned;
            constexpr uint32_t kRaw = 60; // GFxMovieInfo/SwfMovie.RawData
            std::map<std::u16string, uint32_t> infos; // by their names, in small letters
            ScriptObject* player = nullptr;
            for (const auto& [o, at] : m_to_guest)
            {
                if (!o || !o->type)
                    continue;
                const std::string kind = Plain(m_program.Path(o->type->id));
                if (o->type->by_name.contains({ m_world.Names().Index(u"RawData"), 0 }) && Read32(at + kRaw) && Read32(at + kRaw + 4) > 100)
                    infos[Folded(o->path)] = at;
                if (kind == "GFxUI.GFxMoviePlayer" || (m_program.IsA(o->type->id, m_program.Find(u"GFxUI.GFxMoviePlayer")) && !m_world.IsClassDefault(*o) && !Read32(at + 60) && Folded(o->path).find(u"frontend_nopp") != std::u16string::npos))
                    player = const_cast<ScriptObject*>(o);
            }
            if (!player || infos.empty())
                return;
            g_films_value = FilmValue;
            const uint32_t film = m_to_guest.at(player);
            std::map<uint32_t, std::shared_ptr<const Flash::Movie>> movies;
            std::map<const Flash::Movie*, std::u16string> paths;
            const auto movie = [&](const std::u16string& path) -> std::shared_ptr<const Flash::Movie> {
                const auto one = infos.find(path);
                if (one == infos.end())
                    return nullptr;
                auto& known = movies[one->second];
                if (!known)
                {
                    const uint32_t from = Read32(one->second + kRaw), size = Read32(one->second + kRaw + 4);
                    known = Flash::ReadMovie({ GuestMemory::Base() + from, size }), paths[known.get()] = path;
                }
                return known;
            };
            for (const auto& [path, info] : infos)
            {
                const std::string title = "films " + Plain(path);
                // Neither is ever shown: a window for the makers of the game, and one that only holds letters. Their texts ask for letters that no film has, for which the original has a way of its own.
                if (path == u"gfx_common.dbg_window" || path == u"fonts_en.gfxfontlib")
                    continue;
                if (m_only.starts_with("films:") ? title.find(m_only.substr(6)) == std::string::npos : path.find(u"key_") != std::u16string::npos)
                    continue;
                uint32_t bad = 0, same = 0;
                std::string reason;
                for (const uint32_t frames : { 1u, 40u })
                {
                    g_arena = kArena, g_runs++, g_running = title;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    std::vector<std::string> own_calls;
                    std::unique_ptr<Flash::Playback> play;
                    try
                    {
                        Flash::Host host;
                        host.load = [&](const std::u16string& file, const std::shared_ptr<const Flash::Movie>& by) -> std::shared_ptr<const Flash::Movie> {
                            std::u16string name = Folded(file.substr(0, file.find_last_of(u'.')));
                            name = name.substr(name.find_last_of(u'/') + 1);
                            const std::u16string& from = paths[by.get()];
                            if (auto near_by = movie(from.substr(0, from.find_last_of(u'.') + 1) + name))
                                return near_by;
                            for (const auto& [other, at] : infos)
                                if (other.ends_with(u"." + name))
                                    return movie(other);
                            return nullptr;
                        };
                        host.font = [](const std::u16string& name, bool, bool) { return name.size() > 1 && name[0] == u'$' ? name.substr(1) : std::u16string(); };
                        if (auto letters = movie(u"fonts_en.fonts_en"))
                            host.fonts.push_back(letters);
                        host.random = [] { return 0.25; };
                        host.call = [&](Flash::Playback& p, const std::u16string& name, std::span<const Flash::Value> values) -> Flash::Value {
                            std::string all = Plain(name) + "(";
                            for (const Flash::Value& v : values)
                                all += (v.IsText() ? "'" + Plain(*v.text) + "'" : v.AsObject() ? "a thing" : v.kind == Flash::Value::Number ? FilmNumber(v.number) : Plain(p.Scripts().ToText(v))) + ", ";
                            return own_calls.push_back(all), Flash::Value();
                        };
                        play = std::make_unique<Flash::Playback>(movie(path), host);
                        for (uint32_t i = 0; i < frames; i++)
                            play->Advance(1.0 / movie(path)->rate);
                    }
                    catch (const std::exception& e)
                    {
                        reason = e.what();
                        break;
                    }

                    std::vector<std::string> differ;
                    g_films_calls.clear(), g_films_fake = true;
                    g_watching = true;
                    const uint32_t code = [&]() -> uint32_t {
                        Write32(film + 196, info), Write32(film + 60, 0);
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = film, ctx.r4.u64 = 0;
                            if (const uint32_t error = RunOriginal(ctx, __imp__sub_8298FB28))
                                return error;
                            if (!ctx.r3.u32)
                                return differ.push_back("the original doesn't open it"), 0;
                        }
                        const uint32_t view = Read32(Read32(film + 60) + 52);
                        const auto call = [&](uint32_t slot, PPCContext& ctx) { return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(view) + slot))); };
                        for (uint32_t i = 0; i < frames; i++)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = view, ctx.f1.f64 = double(float(1.0 / movie(path)->rate)), ctx.r5.u64 = 2;
                            if (const uint32_t error = call(148, ctx))
                                return error;
                        }
                        const uint32_t place = Allocate(12), text = Allocate(1024), out = Allocate(12);
                        const auto ask = [&](const std::u16string& way) {
                            for (size_t i = 0; i <= way.size() && i < 500; i++)
                                *(GuestMemory::Base() + text + 2 * i) = uint8_t((i < way.size() ? way[i] : 0) >> 8), *(GuestMemory::Base() + text + 2 * i + 1) = uint8_t(i < way.size() ? way[i] : 0);
                            Write32(place, text), Write32(place + 4, uint32_t(way.size()) + 1), Write32(place + 8, uint32_t(way.size()) + 1);
                        };
                        const auto number = [&](const std::u16string& way) {
                            ask(way);
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = film, ctx.r4.u64 = place;
                            return RunOriginal(ctx, __imp__sub_82991210) ? std::nan("") : ctx.f1.f64;
                        };
                        const auto words = [&](const std::u16string& way) -> std::u16string {
                            ask(way);
                            PPCContext& ctx = NewContext();
                            Write32(out, 0), Write32(out + 4, 0);
                            ctx.r3.u64 = out, ctx.r4.u64 = film, ctx.r5.u64 = place;
                            return RunOriginal(ctx, __imp__sub_82991318) ? u"(stopped)" : GuestText(out);
                        };
                        const auto real = [&](Flash::Item& item, const std::u16string& way, const char16_t* what, double limit) {
                            const double own = play->Scripts().ToNumber(play->Scripts().Get(&item, what)), theirs = number(way + u"." + what);
                            const bool equal = std::fabs(own - theirs) <= limit;
                            same += equal;
                            if (!equal)
                                differ.push_back(Plain(way + u"." + what) + ": " + std::to_string(own) + ", original " + std::to_string(theirs));
                            return equal;
                        };
                        // A clip without a name gets "instance" and a number. The original only gives them when something asks, so that its numbers follow
                        // from the questions: here they are found again by their places.
                        const auto is_numbered = [](const std::u16string& name) { return name.starts_with(u"instance") && name.size() > 8 && std::all_of(name.begin() + 8, name.end(), [](char16_t c) { return c >= u'0' && c <= u'9'; }); };
                        const auto walk = [&](auto&& self, Flash::Clip& clip, const std::u16string& in) -> void {
                            std::map<const Flash::Item*, std::u16string> given;
                            std::vector<Flash::Item*> unnamed;
                            for (Flash::Item* const one : clip.items)
                                if (!dynamic_cast<Flash::Drawing*>(one) && is_numbered(one->name))
                                    unnamed.push_back(one);
                            size_t there = 0;
                            for (int32_t i = 0; !unnamed.empty() && i < 250; i++)
                            {
                                const std::u16string name = u"instance" + Flash::Machine::NumberText(i), way = in + u"." + name;
                                if (words(way + u"._name") != name)
                                    continue;
                                there++;
                                const double x = number(way + u"._x"), y = number(way + u"._y"), length = number(way + u"._totalframes");
                                const Flash::Item* best = nullptr;
                                double least = 0;
                                for (const Flash::Item* const one : unnamed)
                                {
                                    const Flash::Clip* const inner = dynamic_cast<const Flash::Clip*>(one);
                                    const double far_by = std::hypot(one->placing.tx / 20 - x, one->placing.ty / 20 - y) + (inner && inner->timeline && double(inner->timeline->frames.size()) != length ? 1000 : 0);
                                    if (!given.contains(one) && (!best || far_by < least))
                                        best = one, least = far_by;
                                }
                                if (best)
                                    given[best] = name;
                            }
                            if (there != unnamed.size())
                                differ.push_back(Plain(in) + ": " + std::to_string(unnamed.size()) + " without a name, original " + std::to_string(there));
                            for (Flash::Item* const one : std::vector<Flash::Item*>(clip.items))
                            {
                                Flash::Clip* const inner = dynamic_cast<Flash::Clip*>(one);
                                Flash::Field* const field = dynamic_cast<Flash::Field*>(one);
                                if ((!inner && !field) || clip.Named(one->name) != one)
                                    continue;
                                std::u16string way = in + u"." + one->name;
                                if (is_numbered(one->name))
                                {
                                    if (!given.contains(one))
                                        continue;
                                    way = in + u"." + given.at(one);
                                }
                                else if (const std::u16string name = words(way + u"._name"); name != one->name)
                                {
                                    differ.push_back(Plain(way) + " isn't in the original (" + Plain(name) + ")");
                                    continue;
                                }
                                for (const char16_t* const what : { u"_x", u"_y", u"_xscale", u"_yscale", u"_rotation", u"_alpha", u"_width", u"_height" })
                                    if (what != std::u16string_view(u"_alpha") || play->Scripts().Get(one, u"_visibility").IsUndefined()) // hints appear by the clock on the wall
                                        real(*one, way, what, field ? 0.151 : what[1] == u'x' || what[1] == u'y' ? 0.051 : 0.11);
                                real(*one, way, u"_visible", 0);
                                if (inner)
                                    real(*one, way, u"_currentframe", 0), real(*one, way, u"_totalframes", 0), self(self, *inner, way);
                                else
                                {
                                    const std::u16string own = field->Text(), theirs = words(way + u".text");
                                    // One text of the head-up display has the end of its paragraph in one and not in the other
                                    own == theirs || own == theirs + u"\r" ? void(same++) : differ.push_back(Plain(way) + ".text: '" + Plain(own) + "', original '" + Plain(theirs) + "'");
                                    real(*one, way, u"textWidth", 1), real(*one, way, u"textHeight", 1), real(*one, way, u"textColor", 0);
                                }
                            }
                        };
                        walk(walk, play->Root(), u"_root");
                        return 0;
                    }();
                    g_watching = false, g_films_fake = false;
                    PutBack();
                    if (code)
                    {
                        char words[64];
                        std::snprintf(words, sizeof(words), "the original stopped with %08X", code);
                        reason = words;
                        break;
                    }
                    // How wide the screen is comes from whoever shows the film; here nobody does
                    if (path == u"persistentgui.resources.inventory")
                        for (std::vector<std::string>* const calls : { &own_calls, &g_films_calls })
                            for (std::string& one : *calls)
                                if (one.starts_with("UpdateCloud(0, 0, "))
                                    one = "UpdateCloud over the whole width";
                    if (own_calls != g_films_calls)
                    {
                        std::string all = "calls:";
                        for (size_t i = 0; i < std::max(own_calls.size(), g_films_calls.size()) && i < 400; i++)
                            if (const std::string own = i < own_calls.size() ? own_calls[i] : "none", theirs = i < g_films_calls.size() ? g_films_calls[i] : "none"; own != theirs)
                                all += " [" + std::to_string(i) + "] " + own + " / original " + theirs, i = 1000;
                        differ.push_back(all);
                    }
                    runs++;
                    if (!differ.empty())
                    {
                        bad++;
                        if (m_show)
                            std::printf("%s after %u frames: %zu differ, %u the same\n", title.c_str(), frames, differ.size(), same);
                        for (size_t i = 0; i < differ.size() && i < m_show; i++)
                            std::printf("    %s\n", differ[i].c_str());
                    }
                }
                functions++;
                if (!reason.empty())
                    untested++, missing[reason]++, std::printf("%s: %s\n", title.c_str(), reason.c_str());
                else
                    bad ? wrong++ : compared++, std::printf("%s: %u the same%s\n", title.c_str(), same, bad ? ", others not" : "");
            }
        }

        // The expressions of flash/language_words.h in the original's player, which opens the film that they make in place of one of the game's
        void RunFilmWords(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, std::map<std::string, uint32_t>& missing)
        {
            namespace Flash = Native::Flash;
            constexpr uint32_t kRaw = 60; // SwfMovie.RawData
            uint32_t player = 0, info = 0;
            for (const auto& [o, at] : m_to_guest)
            {
                if (!o || !o->type)
                    continue;
                const std::u16string path = Folded(o->path);
                if (o->type->by_name.contains({ m_world.Names().Index(u"RawData"), 0 }) && Read32(at + kRaw) && Read32(at + kRaw + 4) > 100 && path.find(u"key_") != std::u16string::npos)
                    info = at; // no screen has it
                if (m_program.IsA(o->type->id, m_program.Find(u"GFxUI.GFxMoviePlayer")) && !m_world.IsClassDefault(*o) && !Read32(at + 60) && path.find(u"frontend_nopp") != std::u16string::npos)
                    player = at;
            }
            if (!player || !info)
                return std::printf("film-words: no film that is free\n"), void();
            Flash::Host host;
            host.random = [] { return 0.5; };
            const TestFilm::Bytes film = TestFilm::FilmOfExpressions();
            Flash::Playback play(Flash::ReadMovie(film), host);

            g_arena = kArena, g_runs++, g_running = "film-words";
            std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
            g_films_calls.clear(), g_films_fake = true, g_watching = true;
            std::vector<std::string> theirs;
            const uint32_t code = [&]() -> uint32_t {
                const uint32_t bytes = Allocate(uint32_t(film.size()));
                std::memcpy(GuestMemory::Base() + bytes, film.data(), film.size());
                Write32(info + kRaw, bytes), Write32(info + kRaw + 4, uint32_t(film.size())), Write32(info + kRaw + 8, uint32_t(film.size()));
                Write32(player + 196, info), Write32(player + 60, 0);
                {
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = player, ctx.r4.u64 = 0;
                    if (const uint32_t error = RunOriginal(ctx, __imp__sub_8298FB28))
                        return error;
                    if (!ctx.r3.u32)
                        return 1;
                }
                const uint32_t view = Read32(Read32(player + 60) + 52);
                PPCContext& ctx = NewContext();
                ctx.r3.u64 = view, ctx.f1.f64 = 0.1, ctx.r5.u64 = 2;
                if (const uint32_t error = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(view) + 148))))
                    return error;
                const uint32_t place = Allocate(12), text = Allocate(64), out = Allocate(12);
                for (size_t i = 0; i < TestFilm::kExpressions.size(); i++)
                {
                    const std::string way = "_root.r" + std::to_string(i);
                    for (size_t k = 0; k <= way.size(); k++)
                        *(GuestMemory::Base() + text + 2 * k) = 0, *(GuestMemory::Base() + text + 2 * k + 1) = uint8_t(k < way.size() ? way[k] : 0);
                    Write32(place, text), Write32(place + 4, uint32_t(way.size()) + 1), Write32(place + 8, uint32_t(way.size()) + 1);
                    PPCContext& c = NewContext();
                    Write32(out, 0), Write32(out + 4, 0);
                    c.r3.u64 = out, c.r4.u64 = player, c.r5.u64 = place;
                    theirs.push_back(RunOriginal(c, __imp__sub_82991318) ? "(stopped)" : Plain(GuestText(out)));
                }
                return 0;
            }();
            g_watching = false, g_films_fake = false;
            PutBack();
            functions++, runs++;
            if (code)
                return untested++, missing["the original does not open a film made here"]++, std::printf("film-words: the original stopped with %08X\n", code), void();
            uint32_t bad = 0;
            for (size_t i = 0; i < theirs.size(); i++)
            {
                std::u16string name = u"_root.r";
                for (const char c : std::to_string(i))
                    name.push_back(char16_t(c));
                const std::string own = Plain(play.Scripts().ToText(play.GetVariable(name)));
                if (own != theirs[i])
                    bad++, std::printf("    expression %zu: '%s', original '%s'\n", i, own.c_str(), theirs[i].c_str());
            }
            bad ? wrong++ : compared++;
            std::printf("film-words: %zu the same, %u others\n", theirs.size() - bad, bad);
        }
