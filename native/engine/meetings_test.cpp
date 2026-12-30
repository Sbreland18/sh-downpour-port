// Solid things that run into each other, with things and people made here (no game data): that the solid bodies tell of it, who hears of it,
// and what comes of it. The comparison with the original is native/parity/meetings_parity.inl.

#include "solid_people.h"

#include "meetings.h"
#include "sounds.h"

namespace
{
    struct MeetingTests : Solids
    {
        using Solids::Solids;

        // ---- Things with one solid body ----

        struct Solid
        {
            ScriptObject *actor = nullptr, *component = nullptr, *instance = nullptr;
            SolidWorld::Id id = 0;
            SolidSide side() const { return { actor, component, 0 }; }
        };
        int bodies = 0;
        auto ready(Person& p) { p.state.solid = std::make_shared<SolidBodies>(), p.state.world = &make(u"Engine.Object"); }
        auto block(Person& p, const char16_t* cls, const Vector& where, const Vector& extent, SolidBody::Kind how) -> Solid
        {
            Solid s;
            s.actor = &thing(p, cls, where, extent.x, extent.z), s.component = in(*s.actor, u"CollisionComponent"), s.instance = in(*s.component, u"BodyInstance") = &make(u"Engine.RB_BodyInstance");
            in(*s.instance, u"OwnerComponent") = s.component, in(*s.instance, u"PhysMaterialOverride") = &make(u"Engine.PhysicalMaterial");
            Inside(machine, *s.instance, u"BodyData").Get<int32_t>(u"Dummy") = ++bodies;
            SolidBody body;
            body.shape.blocks.push_back({ place({}), extent }), body.place = place(where), body.kind = how, body.is = body.meets = 1, body.friction = 0.7f;
            s.id = p.state.solid->of[s.instance] = *solid(p).Add(body);
            return s;
        }
        auto hears(const Solid& s) -> bool& { return yes(*s.component, u"bNotifyRigidBodyCollision"); }
        auto passes(Person& p, float seconds) { solid(p).Step(seconds, 1.0f / 60, 60); }

        std::vector<Meeting> meetings;
        std::vector<Shove> shoves;
        auto found(Person& p) { return meetings.clear(), shoves.clear(), FindMeetings(machine, p.state, meetings, shoves), int(meetings.size()); }

        void Finding()
        {
            const auto kept = born();
            Person& p = *kept;
            Expect(found(p) == 0, "without solid bodies nothing meets");
            ready(p);
            using Kind = SolidBody::Kind;
            const Solid floor = block(p, u"Engine.Actor", { 0, 0, -10 }, { 500, 500, 10 }, Kind::Still), box = block(p, u"Engine.KActor", { 0, 0, 40 }, { 20, 20, 20 }, Kind::Free);
            solid(p).SetGravity({ 0, 0, -520 }), hears(box) = true;
            passes(p, 0.1f);
            Expect(found(p) == 0, "what falls has not met anything yet");
            int steps = 0;
            for (; steps < 60 && !found(p); steps++)
                passes(p, 1.0f / 60);
            Expect(meetings.size() == 1 && steps > 5, "then it does");
            if (meetings.size() != 1)
                return;
            const Meeting one = meetings[0];
            Expect(one.sides[0].actor == floor.actor && one.sides[1].actor == box.actor && one.sides[1].component == box.component && one.sides[1].body == 0 && !one.hears[0] && one.hears[1], "both are known, and who wants to hear of it");
            bool below = !one.touches.empty();
            for (const SolidTouch& touch : one.touches)
                below = below && std::abs(touch.place.z) < 3 && std::abs(touch.place.x) < 21 && Near(touch.normal, { 0, 0, -1 }) && touch.speed[0] == Vector{} && touch.matter[0] == in(*floor.instance, u"PhysMaterialOverride") && touch.matter[1] == in(*box.instance, u"PhysMaterialOverride");
            Expect(below, "where they touch, from the second to the first, and of what they are");
            Expect(found(p) == 0, "everything is told of once");
            passes(p, 1.0f / 60);
            Expect(found(p) == 1, "as long as they touch");
            hears(box) = false, solid(p).Wake(box.id), passes(p, 1.0f / 60);
            Expect(found(p) == 0 && shoves.empty(), "unless nobody asks");
            hears(floor) = true, solid(p).Wake(box.id), passes(p, 1.0f / 60);
            Expect(found(p) == 1 && meetings[0].hears[0] && !meetings[0].hears[1], "the other may, too");
            solid(p).Remove(box.id), solid(p).Wake(floor.id, true);
            Expect(found(p) == 0, "what is gone does not");

            // One that belongs to nothing of the game
            const Solid other = block(p, u"Engine.KActor", { 200, 0, 19.9f }, { 20, 20, 20 }, Kind::Free);
            p.state.solid->of.erase(other.instance), passes(p, 1.0f / 60);
            Expect(found(p) == 1 && !meetings[0].sides[1].actor && !meetings[0].touches.empty() && !meetings[0].touches[0].matter[1], "even one that nobody knows can be met");
            in(*floor.instance, u"OwnerComponent") = nullptr, solid(p).Wake(other.id), passes(p, 1.0f / 60);
            Expect(found(p) == 0, "a body of nothing hears nothing");
        }

        void Pushing()
        {
            const auto kept = born();
            Person& p = *kept;
            ready(p);
            using Kind = SolidBody::Kind;
            const Solid me = block(p, u"Engine.Actor", { 0, 0, 40 }, { 20, 20, 40 }, Kind::Led), box = block(p, u"Engine.KActor", { 35, 0, 40 }, { 20, 20, 20 }, Kind::Free);
            block(p, u"Engine.KActor", { -35, 0, 40 }, { 20, 20, 20 }, Kind::Led);
            in(*me.component, u"Owner") = p.person, yes(*me.instance, u"bPushBody") = true, solid(p).SetGravity({}), hears(box) = true;
            passes(p, 1.0f / 60);
            Expect(found(p) == 0 && shoves.size() == 1 && shoves[0].person == p.person && shoves[0].what.component == box.component && !shoves[0].touches.empty(), "what a person walks into is not met but pushed, if it can move");
            if (shoves.size() != 1)
                return;
            std::vector<Shove> all = shoves;
            const auto pushes = [&](const Vector& speed) {
                solid(p).SetVelocity(box.id, {}, {});
                vector(*p.person, u"Velocity") = speed, TellOfMeetings(machine, p.state, {}, all);
                const Vector f = solid(p).ForcesOn(box.id).first;
                passes(p, 1.0f / 60);
                return f;
            };
            SolidTouch touch;
            touch.place = { 20, 0, 42 }, touch.normal = { -1, 0, 0 }, touch.depth = 8, all[0].touches = { touch };
            real(*p.person, u"RBPushStrength") = 10;
            Expect(Near(pushes({ 150, 0, 0 }), { 10, 0, 0 }, 0.01f), "by those who walk");
            Expect(Near(pushes({ 300, 0, 0 }), { 20, 0, 0 }, 0.01f), "at most twice as hard");
            Expect(pushes({}) == Vector{} && pushes({ -150, 0, 0 }) == Vector{}, "not by those who stand, or go away from it");
            all[0].touches[0].depth = 13;
            Expect(Near(pushes({ 150, 0, 0 }), { 15, 0, 0 }, 0.01f), "harder if it is deeper in them");
            all[0].touches[0].depth = 100;
            Expect(Near(pushes({ 150, 0, 0 }), { 20, 0, 0 }, 0.01f), "up to a limit");
            all[0].touches[0].depth = 0, all[0].touches[0].place = { 0, 20, 42 };
            const Vector aside = pushes({ 106.06602f, 106.06602f, 0 });
            Expect(Near(aside, { 5.0545f, 8.6285f, 0 }, 0.01f), "more where they go than where it is");
            all[0].touches[0].place = { 20, 0, 42 }, yes(*p.person, u"bDeleteMe") = true;
            const bool gone = pushes({ 150, 0, 0 }) == Vector{};
            yes(*p.person, u"bDeleteMe") = false, all[0].person = me.actor;
            const bool other = pushes({ 150, 0, 0 }) == Vector{};
            all[0].person = p.person, all[0].what.component = nullptr;
            Expect(gone && other && fails([&] { pushes({ 150, 0, 0 }); }, "without a body"), "only people push");
        }

        // ---- Things of the level ----

        auto touches(const Vector& speed, const Vector& normal = { 0, 0, 1 }, const Vector& there = {}) { return SolidTouch{ { 0, 0, 5 }, normal, 0, { speed, there }, {} }; }

        void Events()
        {
            const auto kept = born();
            Person& p = *kept;
            ScriptObject &post = thing(p, u"Engine.Actor", { 100, 0, 40 }, 5, 40), &event = make(u"Engine.SeqEvent_RigidBodyCollision"), &graph = make(u"Engine.Sequence"), &other = make(u"Engine.SeqEvent_AnimNotify");
            put(post, u"GeneratedEvents", nullptr), put(post, u"GeneratedEvents", &other), put(post, u"GeneratedEvents", &event), in(event, u"ParentSequence") = &graph, yes(event, u"bEnabled") = yes(graph, u"bEnabled") = true, real(event, u"MinCollisionVelocity") = 50;
            const SolidSide mine{ &post, nullptr, 0 }, man{ p.person, nullptr, 0 };
            const auto times = [&](const Vector& speed, bool first = true) {
                Meeting one{ { mine, man }, { true, false }, { touches(speed) } };
                if (!first)
                    std::swap(one.sides[0], one.sides[1]), std::swap(one.hears[0], one.hears[1]), std::swap(one.touches[0].speed[0], one.touches[0].speed[1]);
                TellOfMeetings(machine, p.state, { one }, {});
                return std::exchange(count(event, u"TriggerCount"), 0);
            };
            Expect(times({ 0, 0, -60 }) == 1 && in(event, u"Originator") == &post && in(event, u"Instigator") == p.person, "a hard blow is an event of the level");
            Expect(times({ 0, 0, 60 }) == 1 && times({ 0, 0, -60 }, false) == 1, "from either side");
            Expect(times({ 0, 0, -50 }) == 0 && times({ 90, 0, -40 }) == 0, "not one that only grazes it");
            yes(post, u"bDeleteMe") = true;
            const bool gone = times({ 0, 0, -60 }) == 0;
            yes(post, u"bDeleteMe") = false, yes(*p.person, u"bDeleteMe") = true;
            const bool from_gone = times({ 0, 0, -60 }) == 0 && times({ 0, 0, -60 }, false) == 0;
            yes(*p.person, u"bDeleteMe") = false;
            Expect(gone && from_gone, "what is about to go does not count");
            TellOfMeetings(machine, p.state, { Meeting{ { mine, man }, { true, true }, {} }, Meeting{ { mine, man }, {}, { touches({ 0, 0, -60 }) } }, Meeting{ { SolidSide{}, SolidSide{} }, { true, true }, { touches({}) } } }, {});
            Expect(!count(event, u"TriggerCount"), "nor what does not touch, or does not ask");
            HearMeeting(machine, p.state, post, man, mine, std::array{ touches({ 0, 0, -60 }) });
            Expect(!count(event, u"TriggerCount"), "it is told of its own");
            yes(event, u"bEnabled") = false;
            Expect(times({ 0, 0, -60 }) == 0, "an event can be off");
        }

        auto cue() -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.SoundCue");
            in(one, u"FirstNode") = &make(u"Engine.Object"), real(one, u"Duration") = 2;
            return one;
        }
        auto sound() -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.AudioComponent");
            in(one, u"SoundCue") = &cue(), real(one, u"VolumeMultiplier") = real(one, u"PitchMultiplier") = 1;
            return one;
        }
        auto stops(ScriptObject& one) { return yes(one, u"bWasPlaying") = yes(one, u"bFinished") = false, real(one, u"PlaybackTime") = 0; }

        void Falling() // Engine.KActor
        {
            const auto kept = born();
            Person& p = *kept;
            ready(p);
            const Solid box = block(p, u"Engine.KActor", { 0, 0, 25 }, { 20, 20, 20 }, SolidBody::Kind::Free), floor = block(p, u"Engine.Actor", { 0, 0, -10 }, { 500, 500, 10 }, SolidBody::Kind::Still);
            ScriptObject &it = *box.actor, &first = *(in(it, u"ImpactSoundComponent") = &sound()), &second = *(in(it, u"ImpactSoundComponent2") = &sound()), &slides = *(in(it, u"SlideSoundComponent") = &sound());
            ScriptObject &struck = *(in(it, u"ImpactEffectComponent") = &make(u"Engine.ParticleSystemComponent")), &trail = *(in(it, u"SlideEffectComponent") = &make(u"Engine.ParticleSystemComponent"));
            for (ScriptObject* one : { &first, &second, &slides, &struck, &trail })
                in(*one, u"Owner") = &it;
            const Members blow = Inside(machine, it, u"ImpactEffectInfo"), slide = Inside(machine, it, u"SlideEffectInfo");
            blow.Get<float>(u"Threshold") = 50, blow.Get<float>(u"ReFireDelay") = 0.5f, slide.Get<float>(u"Threshold") = 40, slide.Get<float>(u"ReFireDelay") = 0.25f;
            float& now = real(*p.info, u"TimeSeconds");
            now = 10;
            const auto meets = [&](const Vector& speed, const Vector& normal = { 0, 0, 1 }) { HearMeeting(machine, p.state, it, box.side(), floor.side(), std::array{ touches(speed, normal) }); };
            const auto heard = [&] {
                const std::array all{ IsPlaying(machine, &first), IsPlaying(machine, &second), IsPlaying(machine, &slides) };
                stops(first), stops(second), stops(slides);
                return all;
            };
            using Three = std::array<bool, 3>;
            meets({ 0, 0, -50 });
            Expect(heard() == Three{} && real(it, u"LastImpactTime") == 0, "a soft blow is not heard");
            meets({ 0, 0, -60 });
            const Three once = heard();
            Expect((once == Three{ true, false, false } || once == Three{ false, true, false }) && real(it, u"LastImpactTime") == 10, "a hard one is");
            Expect(Near(vector(struck, u"Translation"), { 0, 0, -20 }) && Field<Rotator>(machine, struck, u"Rotation").pitch == 16384, "and seen where it was");
            now = 10.4f, meets({ 0, 0, -60 });
            const bool soon = heard() == Three{};
            now = 10.6f, meets({ 0, 0, -60 });
            const Three again = heard();
            Expect(soon && again[0] == once[1] && again[1] == once[0] && !again[2], "the next after a while, by the other sound");
            solid(p).SetVelocity(box.id, {}, { 0, 0, 1 }), now = 12, meets({});
            const Three spinning = heard();
            solid(p).SetVelocity(box.id, {}, {});
            Expect(spinning == once, "what spins strikes, too");
            vector(*box.instance, u"PreviousVelocity") = { 0, 0, -60 }, now = 13, meets({});
            const Three before = heard();
            vector(*box.instance, u"PreviousVelocity") = {};
            Expect(before == again, "as fast as it was before they met");

            now = 13.1f, meets({ 100, 0, 0 });
            Expect(heard() == Three{ false, false, true } && yes(it, u"bSlideActive") && yes(it, u"bCurrentSlide") && Near(vector(trail, u"Translation"), { 0, 0, -20 }), "it can be heard to slide");
            yes(slides, u"bWasPlaying") = true, now = 14, meets({ 30, 0, -60 });
            Expect(!yes(first, u"bWasPlaying") && !yes(second, u"bWasPlaying") && yes(it, u"bSlideActive") && !yes(it, u"bCurrentSlide"), "then no blows are");
            yes(it, u"bSlideActive") = false, heard();
            meets({ 100, 0, -60 });
            const Three both = heard();
            Expect(!both[2] && both[0] != both[1] && !yes(it, u"bSlideActive"), "one or the other");
            real(it, u"LastSlideTime") = now, meets({ 100, 0, 0 });
            const bool rests = heard() == Three{};
            real(it, u"LastSlideTime") = 0;
            for (const char16_t* one : { u"ImpactEffectComponent", u"ImpactSoundComponent", u"SlideEffectComponent", u"SlideSoundComponent" })
                in(it, one) = nullptr;
            meets({ 100, 0, 0 });
            now = 20, yes(it, u"bSlideActive") = false, meets({ 0, 0, -60 });
            Expect(rests && heard() == Three{} && real(it, u"LastImpactTime") == 20, "it need not be heard at all");
        }

        void Others()
        {
            const auto kept = born();
            Person& p = *kept;
            ready(p);
            const Solid cart = block(p, u"SHGame.PushableObject", { 0, 0, 25 }, { 20, 20, 20 }, SolidBody::Kind::Free);
            const auto meets = [&](const SolidSide& mine, std::vector<SolidTouch> all) { return HearMeeting(machine, p.state, *cart.actor, mine, {}, all), vector(*cart.actor, u"ContactVelocity"); };
            solid(p).SetVelocity(cart.id, { 100, 50, 0 }, {});
            Expect(Near(meets(cart.side(), { touches({}, { -1, 0, 0 }) }), { 0, 50, 0 }, 0.01f) && Near(meets(cart.side(), { touches({}, { -1, 0, 0 }), touches({}, { 0, 1, 0 }) }), {}, 0.01f), "what is pushed goes along what it meets");
            vector(*cart.actor, u"ContactVelocity") = { 1, 2, 3 };
            Expect(meets({ cart.actor, nullptr, 0 }, { touches({}) }) == Vector{ 1, 2, 3 }, "only its own body counts");
            const Solid still = block(p, u"SHGame.PushableObject", { 90, 0, 25 }, { 20, 20, 20 }, SolidBody::Kind::Still);
            Expect(meets(still.side(), { touches({}) }) == Vector{}, "one that cannot move does not");

            // People who do not slide hear nothing of it
            HearMeeting(machine, p.state, *p.person, { p.person, nullptr, 0 }, {}, std::array{ touches({ 0, 0, -900 }) });
            in(*p.mesh, u"Animations") = nullptr;
            HearMeeting(machine, p.state, *p.person, { p.person, nullptr, 0 }, {}, std::array{ touches({ 0, 0, -900 }) });
            in(*p.person, u"Mesh") = nullptr;
            HearMeeting(machine, p.state, *p.person, { p.person, nullptr, 0 }, {}, std::array{ touches({ 0, 0, -900 }) });
            Expect(count(*p.person, u"Health") == 100, "people only do when they slide");
        }

        // ---- Small things: SHGame.SHPhysEffectsManager ----

        void Small()
        {
            const auto kept = born();
            Person& p = *kept;
            ScriptObject &piece = thing(p, u"SHGame.SHSimplePhysObject", { 0, 0, 25 }, 5, 5), &all = make(u"SHGame.SHPhysEffectsManager"), &floor = thing(p, u"Engine.Actor", { 0, 0, -10 }, 500, 10);
            const SolidSide mine{ &piece, in(piece, u"CollisionComponent"), 0 }, other{ &floor, in(floor, u"CollisionComponent"), 0 };
            Expect(fails([&] { HearMeeting(machine, p.state, piece, mine, other, std::array{ touches({ 0, 0, -100 }) }); }, "that it needs"), "somebody must know of small things");
            p.state.impacts = &all;
            real(all, u"m_ImpactSfxVelThreshold") = 50, real(all, u"m_ImpactGfxVelThreshold") = 150, real(all, u"m_SlideSfxVelThreshold") = 40, real(all, u"m_SlideGfxVelThreshold") = 60;
            const auto about = [&](uint8_t is) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.SHSemanticMaterial2Def_Standard");
                byte(one, u"m_ID") = is;
                return one;
            };
            ScriptObject &known = about(3), &surface = make(u"SHGame.SHSemanticMaterial2_Standard"), &dust = make(u"Engine.ParticleSystem"), &thud = cue(), &scrape = cue(), &clank = cue();
            p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager"), in(*p.state.surfaces, u"m_DefMaterialStandard") = &surface, put(surface, u"m_Definitions", &known);
            for (const auto& [part, what] : { std::pair{ u"m_Melee", &thud }, std::pair{ u"m_Slide", &scrape } })
                Inside(machine, known, part).Get<ScriptObject*>(u"m_Sound") = what, Inside(machine, known, part).Get<ScriptObject*>(u"m_Particle") = &dust;
            const auto meets = [&](const Vector& speed) { HearMeeting(machine, p.state, piece, mine, other, std::array{ touches(speed) }); };
            const auto record = [&] { return at(all, u"m_Records", 0); };
            const auto shown = [&] { return list(all, u"m_Records").count ? record().Get<ScriptArray>(u"m_Effects").count : 0; };
            const auto one = [&](int32_t i) { return record().InList(u"m_Effects", i); };
            const auto passes_by = [&](float seconds) { TickFalls(machine, p.state, all, seconds); };

            meets({ 0, 0, -40 });
            Expect(list(all, u"m_Records").count == 1 && record().Get<ScriptObject*>(u"m_Actor") == &piece && shown() == 0, "a soft blow is not heard");
            passes_by(0.1f);
            Expect(list(all, u"m_Records").count == 0, "and forgotten");
            meets({ 0, 0, -100 });
            ScriptObject* const heard = shown() == 1 ? one(0).Get<ScriptObject*>(u"m_SfxEffect") : nullptr;
            Expect(heard && in(*heard, u"SoundCue") == &thud && in(*heard, u"Owner") == &piece && !one(0).Get<ScriptObject*>(u"m_GfxEffect") && one(0).Get<int32_t>(u"m_Flags") == 1 && Near(real(*heard, u"AdjustVolumeTargetVolume"), 0.2f), "a hard one is");
            Expect(Near(record().Get<float>(u"m_TimeToNextImpact"), 0.1f), "for a moment nothing else is");
            meets({ 100, 0, 0 });
            Expect(shown() == 1, "nothing twice in one frame");
            passes_by(0.05f), meets({ 0, 0, -400 });
            Expect(shown() == 1, "nor again so soon");
            passes_by(0.06f), meets({ 0, 0, -330 });
            ScriptObject* const seen = shown() == 2 ? one(1).Get<ScriptObject*>(u"m_GfxEffect") : nullptr;
            Expect(seen && in(*seen, u"Template") == &dust && in(*seen, u"Owner") == &piece && Near(vector(*seen, u"Translation"), { 0, 0, -20 }) && Field<Rotator>(machine, *seen, u"Rotation").pitch == 16384 && Near(real(*seen, u"Scale"), 180.0f / 350) &&
                       Near(real(*one(1).Get<ScriptObject*>(u"m_SfxEffect"), u"AdjustVolumeTargetVolume"), 0.8f),
                   "the hardest are also seen");
            passes_by(0.2f), meets({ 50, 0, 0 });
            Expect(shown() == 3 && one(2).Get<int32_t>(u"m_Flags") == 2 && in(*one(2).Get<ScriptObject*>(u"m_SfxEffect"), u"SoundCue") == &scrape && !one(2).Get<ScriptObject*>(u"m_GfxEffect") && Near(record().Get<float>(u"m_TimeToNextSlide"), 1), "it is heard to slide");
            passes_by(0.5f), meets({ 90, 0, 0 });
            const bool rests = shown() == 3;
            passes_by(0.6f), meets({ 0, 90, 0 });
            ScriptObject* const trail = shown() == 4 ? one(3).Get<ScriptObject*>(u"m_GfxEffect") : nullptr;
            Expect(rests && trail && std::abs(std::abs(Field<Rotator>(machine, *trail, u"Rotation").yaw) - 16384) < 2, "but not always, and seen where it goes");

            // They end, and wait for the next
            for (int32_t i = 0; i < shown(); i++)
                if (ScriptObject* const what = one(i).Get<ScriptObject*>(u"m_SfxEffect"))
                    yes(*what, u"bFinished") = true;
            yes(*seen, u"bWasCompleted") = true, passes_by(0.01f);
            Expect(shown() == 1 && list(all, u"m_SfxPool").count == 3 && list(all, u"m_GfxPool").count == 1 && !in(*heard, u"SoundCue") && !in(*heard, u"Owner") && !in(*seen, u"Template"), "what is over is taken from it");
            passes_by(11);
            Expect(list(all, u"m_Records").count == 0 && list(all, u"m_SfxPool").count == 4 && list(all, u"m_GfxPool").count == 2, "and so is everything after ten seconds");
            meets({ 0, 0, -330 });
            Expect(shown() == 1 && list(all, u"m_SfxPool").count == 3 && list(all, u"m_GfxPool").count == 1, "the next takes one that waits");

            // What two materials make together
            passes_by(11);
            const Members both = more(known, u"m_MeleeSpec");
            both.Get<uint8_t>(u"m_ID") = 4, both.Get<ScriptObject*>(u"m_Sound") = &clank;
            const auto last = [&] { return meets({ 0, 0, -100 }), shown() ? in(*one(0).Get<ScriptObject*>(u"m_SfxEffect"), u"SoundCue") : nullptr; };
            const bool plain = last() == &thud;
            passes_by(11), at(known, u"m_MeleeSpec", 0).Get<uint8_t>(u"m_ID") = 3;
            Expect(plain && last() == &clank, "some things sound in their own way on others");
            passes_by(11), Inside(machine, known, u"m_Melee").Get<ScriptObject*>(u"m_Sound") = nullptr, list(known, u"m_MeleeSpec").count = 0, meets({ 0, 0, -100 });
            Expect(list(all, u"m_Records").count == 1 && shown() == 0, "or not at all");
            in(surface, u"Outer") = nullptr, list(surface, u"m_Definitions").count = 0;
            in(*p.state.surfaces, u"m_DefMaterialStandard") = nullptr, passes_by(1);
            Expect(fails([&] { meets({ 0, 0, -100 }); }, ""), "every surface is known");
        }

        void Refused()
        {
            const auto kept = born();
            Person& p = *kept;
            ScriptObject& pickup = make(u"SHGame.SHPickup");
            byte(pickup, u"m_State") = 2, in(pickup, u"m_Creater") = p.person;
            HearMeeting(machine, p.state, pickup, { &pickup, nullptr, 0 }, { p.person, nullptr, 0 }, std::array{ touches({}) });
            Expect(byte(pickup, u"m_State") == 2, "what is thrown does not meet who threw it");
            Expect(fails([&] { HearMeeting(machine, p.state, pickup, { &pickup, nullptr, 0 }, {}, std::array{ touches({}) }); }, "that it needs"), "and must be something");
        }

        void Run()
        {
            Events(), Small(), Refused();
            Finding(), Pushing(), Falling(), Others(); // these need the library for solid bodies
        }
    };
}

int main() { return RunTest<MeetingTests>(); }
