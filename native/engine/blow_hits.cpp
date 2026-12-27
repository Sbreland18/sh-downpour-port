#include "blows.h"

#include "character_parts.h"
#include "components.h"
#include "poses.h"
#include "mesh_checks.h"
#include "player_turn.h"
#include "reach.h"
#include "sequences.h"
#include "sounds.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kInTheWay = 0x22C04;  // how a blow looks for the building
        constexpr uint32_t kOnComponent = 0x20C00;
        constexpr uint32_t kSeen = 0x2097;
        constexpr int32_t kMissed = 1, kStruck = 2; // MeleeAttack_Target.m_Flags: it is not near the weapon's way now; it was hit already
        constexpr int32_t kLastOfAll = 123456;      // the harm of a blow that ends somebody

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a blow without something that it needs");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        Vector Less(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector Plus(const Vector& a, const Vector& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
        void AddVector(ScriptMachine& m, ScriptObject& o, const char16_t* list, const Vector& what)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            InsertInArray(ElementOf(m, o, list), all, all.count, 1);
            reinterpret_cast<Vector*>(all.data)[all.count - 1] = what;
        }

        // 82B09218: who is gone is no target any more, and who is not near the weapon's way is left out for now
        void Sift(ScriptMachine& m, ScriptObject& blow, const std::vector<Stroke>& strokes)
        {
            Vector low, high;
            bool any = false;
            for (const Stroke& one : strokes)
                for (const Vector& at : { one.a, one.b })
                {
                    low = any ? Vector{ std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z) } : at;
                    high = any ? Vector{ std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z) } : at;
                    any = true;
                }
            const auto touches = [&](const Vector& from, const Vector& to) { return !(low.x > to.x || from.x > high.x || low.y > to.y || from.y > high.y || low.z > to.z || from.z > high.z); };

            ScriptArray& all = Field<ScriptArray>(m, blow, u"m_Targets");
            for (int32_t i = all.count; i-- > 0;)
            {
                const Members one = InList(m, blow, u"m_Targets", all, i);
                ScriptObject* const actor = m.Use(one.Get<ScriptObject*>(u"m_Actor"));
                if (!actor || IsLeaving(m, *actor))
                {
                    RemoveFromArray(ElementOf(m, blow, u"m_Targets"), all, i, 1);
                    continue;
                }
                int32_t& flags = one.Get<int32_t>(u"m_Flags");
                if ((flags & kStruck) != 0)
                    continue;
                bool near_it = true;
                if (ScriptObject* const component = m.Use(one.Get<ScriptObject*>(u"m_Component")))
                {
                    const Box box = BoundsOf(m, *component);
                    near_it = touches(Less(box.centre, box.extent), Plus(box.centre, box.extent));
                }
                else if (ScriptObject* const parts = Is(m, *actor, u"SHGame.SHPawn") ? m.Use(Field<ScriptObject*>(m, *actor, u"m_DmgModel")) : nullptr)
                {
                    const Members box = Inside(m, *parts, u"m_BBox");
                    near_it = touches(box.Get<Vector>(u"Min"), box.Get<Vector>(u"Max"));
                }
                flags = near_it ? flags & ~kMissed : flags | kMissed;
            }
        }

        // 82C23920: the first of the bodies that stand for a person which is on a line
        bool PartsOnLine(ScriptMachine& m, ScriptObject& parts, const Vector& start, const Vector& end, const Vector& extent, LineHit& hit)
        {
            if (!Inside(m, parts, u"m_BBox").Get<uint8_t>(u"IsValid"))
                return false;
            hit = {};
            const Vector way = Less(end, start);
            const bool thin = extent.x == 0.0f && extent.y == 0.0f && extent.z == 0.0f;
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, parts, u"m_SkelMesh"));
            const ScriptArray& all = Field<ScriptArray>(m, parts, u"m_Data");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, parts, u"m_Data", all, i);
                if (!one.Get<bool>(u"m_Valid"))
                    continue;
                ScriptObject& setup = Needed(m.Use(one.Get<ScriptObject*>(u"m_RBodyDef")));
                ShapeHit met;
                BodiesOnLine(m, Inside(m, setup, u"AggGeom"), one.Get<Matrix>(u"m_BoneMatrix"), Field<Vector>(m, parts, u"m_Scale"), start, end, extent, false, met);
                if (!(met.time < hit.time))
                    continue;
                hit.time = met.time, hit.normal = met.normal, hit.location = thin ? met.place : Vector{ way.x * met.time + start.x, way.y * met.time + start.y, way.z * met.time + start.z }, hit.inside = met.inside;
                hit.item = one.Get<int32_t>(u"m_RBodyIndex"), hit.bone = Field<ScriptName>(m, setup, u"BoneName"), hit.component = mesh;
                hit.actor = m.Use(Field<ScriptObject*>(m, Needed(mesh), u"Owner")), hit.phys_material = one.Get<ScriptObject*>(u"m_PhysMaterial");
            }
            return hit.time < 1.0f;
        }

        // 82C19378: whether a line from somebody meets a person. `wards`: they block, and look that way.
        bool Meets(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& by, const Vector& start, const Vector& end, float extent, bool& wards, LineHit& hit)
        {
            if (ScriptObject* const mind = Is(m, by, u"SHGame.SHPawn") ? m.Use(Field<ScriptObject*>(m, by, u"Controller")) : nullptr; mind && Is(m, *mind, u"SHGame.SHAIController"))
                throw NotWritten("whom somebody without a player may hit"); // function 1416, 82C18A00
            constexpr uint32_t kBlocks = 2, kWithoutParts = 11; // of m_PawnState
            wards = false, hit.time = 1.0f;
            if (HasPawnState(m, person, kBlocks))
            {
                const Vector to = Persons::FlatUnit(Less(Field<Vector>(m, by, u"Location"), Field<Vector>(m, person, u"Location"))), ahead = Persons::Ahead(Field<Rotator>(m, person, u"Rotation"));
                const float along = MulAdd(ahead.x, to.x, MulAdd(ahead.z, to.z, ahead.y * to.y));
                constexpr float kToDegrees = 57.29578f;
                wards = float(std::acos(double(along >= -1.0f ? along < 1.0f ? along : 1.0f : -1.0f))) * kToDegrees < 90.0f;
            }
            if (ScriptObject* const parts = m.Use(Field<ScriptObject*>(m, person, u"m_DmgModel")); parts && !HasPawnState(m, person, kWithoutParts))
                return PartsOnLine(m, *parts, start, end, { extent, extent, extent }, hit);
            return ComponentLine(m, state, Part(m, person, u"Mesh"), start, end, { extent, extent, extent }, kOnComponent, hit);
        }

        // Function 340 of what a surface is drawn with, 82409068 and 82415B10: what it is made of
        ScriptObject* MatterOfSurface(ScriptMachine& m, ScriptObject* material)
        {
            for (int32_t depth = 0; material && depth < 32; depth++) // one that is its own parent would be the engine's usual one
            {
                ScriptObject* const own = m.Use(Field<ScriptObject*>(m, *material, u"PhysMaterial"));
                if (own || !Is(m, *material, u"Engine.MaterialInstance"))
                    return own;
                material = m.Use(Field<ScriptObject*>(m, *material, u"Parent"));
            }
            return nullptr;
        }

        // 82B068B0: what is seen and heard where a blow meets something that is nobody
        void Impact(ScriptMachine& m, EngineState& state, ScriptObject& person, int32_t weapon, const LineHit& hit, const Vector& place, float least)
        {
            // 82BF5328, 82BF53B0: what the title knows about the surface
            ScriptObject* matter = hit.phys_material;
            if (ScriptObject* const own = MatterOfSurface(m, m.Use(hit.material)))
                matter = own;
            if (!state.surfaces)
                throw ScriptError("a blow in a game that knows no surfaces");
            ScriptObject *const usual = m.Use(Field<ScriptObject*>(m, *state.surfaces, u"m_DefMaterialStandard")), *surface = nullptr;
            for (; matter && !surface; matter = m.Use(Field<ScriptObject*>(m, *matter, u"Parent")))
                if (ScriptObject* const more = m.Use(Field<ScriptObject*>(m, *matter, u"PhysicalMaterialProperty")); more && Is(m, *more, u"SHGame.SHPhysicalMaterialProperty"))
                    if (ScriptObject* const its = m.Use(Field<ScriptObject*>(m, *more, u"m_SemanticMaterial")); its && Is(m, *its, u"SHGame.SHSemanticMaterial2_Standard"))
                        surface = its;
            if (!surface)
                surface = usual;
            if (!surface)
                return;
            ScriptObject& world = Needed(m.Use(WorldInfo(state)));
            uint8_t kind = 0; // of the world: the usual one or the other
            if (ScriptObject* const game = m.Use(Field<ScriptObject*>(m, world, u"Game")); game && Is(m, *game, u"SHGame.SHGameInfo"))
                kind = Inside(m, Part(m, *game, u"WorldState"), u"WorldType").Get<uint8_t>(u"Current");
            ScriptObject* known = nullptr;
            for (ScriptObject* from : { surface, usual })
                if (from && !known)
                    for (int32_t i = Field<ScriptArray>(m, *from, u"m_Definitions").count; i-- > 0 && !known;)
                        if (ScriptObject* const one = m.Use(At(Field<ScriptArray>(m, *from, u"m_Definitions"), i)); one && Field<uint8_t>(m, *one, u"m_WorldType") == kind)
                            known = one;
            if (!known)
                return;

            std::optional<Members> found;
            const ScriptArray& special = Field<ScriptArray>(m, *known, u"m_MeleeSpec");
            for (int32_t i = 0; i < special.count && !found; i++)
                if (const Members one = InList(m, *known, u"m_MeleeSpec", special, i); one.Get<uint8_t>(u"m_ID") == weapon)
                    found.emplace(one);
            if (!found)
                found.emplace(Inside(m, *known, u"m_Melee"));
            PlayFor(m, state, world, found->Get<ScriptObject*>(u"m_Sound"), place, false, false);
            if (found->Get<ScriptObject*>(u"m_Particle") && Field<ScriptObject*>(m, world, u"MyEmitterPool")) // 82BA0CD0
                throw NotWritten("what flies off where a blow hits");
            const Vector to = Persons::FlatUnit(Less(Field<Vector>(m, person, u"Location"), place));
            if (MulAdd(hit.normal.z, to.z, MulAdd(hit.normal.y, to.y, hit.normal.x * to.x)) < least)
                return;
            if (const int32_t mark = found->Get<int32_t>(u"m_Decal"); mark >= 0 && mark < Field<ScriptArray>(m, Part(m, world, u"MyDecalManager"), u"m_DecalMaterialsMelee").count) // 82BA04E8
                throw NotWritten("the mark that a blow leaves");
        }

        // 82B07068: who or what is hit is hurt
        struct Harm
        {
            ScriptObject *person = nullptr, *type = nullptr;
            uint8_t motion = 0, character = 0, material = 0;
            float charge = 0.0f;
            int32_t amount = 0, reaction = 0;
            bool wards = false;
            Vector speed;
        };
        void Hurt(ScriptMachine& m, EngineState& state, ScriptObject& whom, const Harm& harm, const LineHit& hit)
        {
            if (Is(m, whom, u"SHGame.SHPawn"))
            {
                if (Field<bool>(m, whom, u"CanBeInjured"))
                    Persons::HurtPerson(m, state, whom, [&](const Members& news) {
                        news.Get<ScriptObject*>(u"m_Instigator") = harm.person, news.Get<ScriptObject*>(u"m_DamageType") = harm.type;
                        news.Get<uint8_t>(u"m_AttackType") = harm.motion, news.Get<uint8_t>(u"m_WpnCharacter") = harm.character, news.Get<uint8_t>(u"m_WpnMaterial") = harm.material;
                        news.Get<int32_t>(u"m_Damage") = harm.amount, news.Get<int32_t>(u"m_Reaction") = harm.reaction, news.Get<float>(u"m_PowerAttackCharge") = harm.charge;
                        news.Get<Vector>(u"m_Velocity") = harm.speed, news.Get<bool>(u"m_Blocked") = harm.wards;
                        news.Get<ScriptObject*>(u"m_Component") = hit.component, news.Get<Vector>(u"m_Location") = hit.location, news.Get<Vector>(u"m_Normal") = hit.normal;
                        news.Get<ScriptName>(u"m_BoneName") = hit.bone, news.Get<ScriptObject*>(u"m_Material") = hit.material, news.Get<ScriptObject*>(u"m_PhyMaterial") = hit.phys_material;
                    });
                return;
            }
            const ScriptFunction* const hears = m.FindFunction(whom, m.NameFrom(u"TakeDamage")); // 826A34C0
            if (!hears)
                throw ScriptError("something that cannot be hurt");
            m.Event(whom, *hears, [&](std::byte* block) {
                const auto set = [&](size_t which, const auto& value) {
                    if (which >= hears->parameters.size() || hears->parameters[which]->element_size != sizeof(value))
                        throw ScriptError("damage with other parameters");
                    std::memcpy(block + hears->parameters[which]->offset, &value, sizeof(value));
                };
                set(0, harm.amount), set(1, Field<ScriptObject*>(m, *harm.person, u"Controller")), set(2, hit.location), set(3, harm.speed), set(4, harm.type), set(6, harm.person);
                const ObjectVariable& where = *hears->parameters.at(5);
                const Members at(m, *where.structure, block + where.offset);
                at.Get<int32_t>(u"Item") = hit.item, at.Get<ScriptName>(u"BoneName") = hit.bone, at.Get<ScriptObject*>(u"HitComponent") = hit.component;
            });
        }

        // 82B09978: a weapon meets a target, or the building if there is none
        void Strike(ScriptMachine& m, EngineState& state, ScriptObject& blow, const std::optional<Members>& target, bool wards, const LineHit& met, const Stroke& stroke)
        {
            ScriptObject& person = Part(m, blow, u"m_Pawn");
            ScriptObject* const whom = target ? m.Use(target->Get<ScriptObject*>(u"m_Actor")) : nullptr;
            ScriptObject &weapon = Part(m, blow, u"m_Weapon"), &spec = Part(m, weapon, u"m_WeaponSpec"), &model = Part(m, blow, u"m_DmgModel"), &action = Part(m, blow, u"m_AttackAction");
            const Members strikes = Inside(m, spec, u"m_30Melee"), power = Inside(m, Needed(m.Use(Inside(m, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition"))), u"m_XMelee");
            Harm harm;
            harm.person = &person, harm.type = Field<ScriptObject*>(m, blow, u"m_DmgType"), harm.wards = wards;
            harm.motion = Inside(m, Part(m, model, u"m_AnimCacheRec"), u"m_AnimData").InList(u"m_Parts", Field<int32_t>(m, model, u"m_CurrPart")).Get<uint8_t>(u"m_Type");
            harm.character = strikes.Get<uint8_t>(u"m_WpnCharacter"), harm.material = Field<uint8_t>(m, weapon, u"m_MaterialID");
            harm.charge = Field<float>(m, action, u"m_PowerAttackCharge"), harm.reaction = Field<int32_t>(m, blow, u"m_HitReaction");
            const bool strong = !(harm.charge < Field<float>(m, blow, u"m_PowerAttackThreshold"));
            harm.reaction += strong;
            const int32_t usual = power.Inside(strong ? u"m_PowerAttack" : u"m_Attack").Get<int32_t>(u"m_HitDamage");
            harm.amount = WholeNumber(float(std::floor(double(MulAdd(Field<float>(m, blow, u"m_DmgCoef"), float(usual), 0.5f)))));
            if (Field<ScriptObject*>(m, action, u"m_Target") == whom && Field<bool>(m, action, u"m_Finishing"))
                harm.amount = kLastOfAll;
            harm.speed = SpeedOfSwing(m, model, stroke);

            const bool somebody = whom && Is(m, *whom, u"SHGame.SHPawn");
            if (somebody)
            {
                ScriptObject& hits = Needed(m.MakeObject(m.Program().Find(u"SHGame.PawnActionHit"), state.transient, {}, nullptr));
                Field<ScriptObject*>(m, hits, u"m_Actor") = whom;
                Append(m, person, u"m_NewActions", &hits); // function 1228
                if (wards)
                    Append(m, person, u"m_NewActions", m.MakeObject(m.Program().Find(u"SHGame.PawnActionBlocked"), state.transient, {}, nullptr));
            }

            LineHit hit = met;
            if (constexpr float kThin = 8.0f; stroke.extent > kThin) // from the middle of a thick weapon to where its side is
            {
                hit.location = { hit.location.x - hit.normal.x * stroke.extent, hit.location.y - hit.normal.y * stroke.extent, hit.location.z - hit.normal.z * stroke.extent };
                if (target)
                {
                    LineHit closer;
                    bool again = false;
                    if (ScriptObject* const component = m.Use(target->Get<ScriptObject*>(u"m_Component")))
                    {
                        const Matrix& at = Field<Matrix>(m, *component, u"LocalToWorld");
                        again = ComponentLine(m, state, *component, hit.location, { at.m[3][0], at.m[3][1], at.m[3][2] }, {}, kOnComponent, closer);
                    }
                    else
                    {
                        Vector middle = Field<Vector>(m, *whom, u"Location");
                        middle.z = hit.location.z;
                        bool ignored = false;
                        again = Meets(m, state, *whom, person, hit.location, middle, 0.0f, ignored, closer);
                    }
                    if (again)
                        hit.location = closer.location, hit.normal = closer.normal;
                }
            }
            if (whom)
                Hurt(m, state, *whom, harm, hit);
            if (!somebody)
            {
                float least = hit.time > 0.0f ? -0.2f : 1.0f; // how much a surface has to face the person to be marked
                if (hit.component && Is(m, *hit.component, u"Engine.SkeletalMeshComponent"))
                    least = 2.0f;
                Impact(m, state, person, harm.material, hit, hit.location, least);
            }

            Vector& sum = Field<Vector>(m, blow, u"m_HitNormalsAccum");
            sum = Plus(hit.normal, sum);
            if (bool& first = Field<bool>(m, blow, u"m_FirstHit"); first)
            {
                first = false;
                PlayFor(m, state, person, strikes.Inside(u"m_XEffects").Get<ScriptObject*>(u"m_Sound"), hit.location, false, false);
                if (ScriptObject* const mind = m.Use(Field<ScriptObject*>(m, person, u"Controller")); mind && Is(m, *mind, u"Engine.PlayerController")) // 82B0DC40
                    m.Tell(*mind, u"ClientPlayForceFeedbackWaveform", Field<ScriptObject*>(m, blow, u"m_FFWaveform"), static_cast<ScriptObject*>(nullptr));
            }
            for (const Vector& one : { met.location, hit.normal, stroke.a, stroke.b, hit.location, harm.speed })
                AddVector(m, blow, u"m_DbgHits", one);
        }

        // 82B095F8: what a piece of the way meets
        bool Meet(ScriptMachine& m, EngineState& state, ScriptObject& blow, const Stroke& stroke)
        {
            ScriptObject& person = Part(m, blow, u"m_Pawn");
            Field<Vector>(m, blow, u"m_HitNormalsAccum") = {};
            const Vector extent{ stroke.extent, stroke.extent, stroke.extent };
            bool any = false;
            if (Field<bool>(m, blow, u"m_TestLevel"))
            {
                Field<int32_t>(m, blow, u"m_DbgLevelChecksNum")++;
                if (const LineHit hit = WorldLine(m, state, &person, stroke.a, stroke.b, extent, kInTheWay); hit.actor || hit.component)
                {
                    Field<bool>(m, blow, u"m_TestLevel") = false; // once is enough
                    Strike(m, state, blow, std::nullopt, false, hit, stroke);
                    any = true;
                }
            }
            const Vector eyes = Field<Vector>(m, blow, u"m_VisCheckOrigin");
            const auto struck = [&](int32_t i) {
                ScriptArray& all = Field<ScriptArray>(m, blow, u"m_Hits");
                InsertInArray(ElementOf(m, blow, u"m_Hits"), all, all.count, 1);
                reinterpret_cast<int32_t*>(all.data)[all.count - 1] = i;
            };
            for (int32_t i = 0; i < Field<ScriptArray>(m, blow, u"m_Targets").count; i++)
            {
                const Members one = InList(m, blow, u"m_Targets", Field<ScriptArray>(m, blow, u"m_Targets"), i);
                if (one.Get<int32_t>(u"m_Flags") != 0)
                    continue;
                ScriptObject& actor = Needed(m.Use(one.Get<ScriptObject*>(u"m_Actor")));
                Field<int32_t>(m, blow, u"m_DbgActorChecksNum")++;
                LineHit hit;
                bool wards = false;
                if (ScriptObject* const component = m.Use(one.Get<ScriptObject*>(u"m_Component"))) // 82B09898
                {
                    if (!ComponentLine(m, state, *component, stroke.a, stroke.b, extent, kOnComponent, hit))
                        continue;
                    if (hit.time == 0.0f) // it starts inside: from the other end
                    {
                        Field<int32_t>(m, blow, u"m_DbgActorChecksNum")++;
                        if (LineHit back; ComponentLine(m, state, *component, stroke.b, stroke.a, extent, kOnComponent, back))
                            hit = back;
                    }
                }
                else if (!Meets(m, state, actor, person, stroke.a, stroke.b, stroke.extent, wards, hit))
                    continue;
                if (!Sees(m, state, person, eyes, actor, hit.location, kSeen))
                    continue;
                struck(i);
                one.Get<int32_t>(u"m_Flags") |= kStruck;
                Strike(m, state, blow, one, wards, hit, stroke);
                any = true;
            }
            return any;
        }

        // 82B00890: a weapon wears off. True if it breaks.
        bool Wears(ScriptMachine& m, EngineState& state, ScriptObject& weapon, float amount)
        {
            if (!(amount > 0.0f))
                return false;
            if (ScriptObject* const game = m.Use(Field<ScriptObject*>(m, Needed(m.Use(WorldInfo(state))), u"Game")); game && Is(m, *game, u"SHGame.SHGameInfo"))
            {
                const uint8_t difficulty = GameDifficulty(m, state, *game);
                const ObjectVariable& factors = *game->type->by_name.at({ m.World().Names().Index(u"m_WeaponDurabilityMultiplier"), 0 });
                if (difficulty >= 3)
                    throw ScriptError("a difficulty without a factor for how weapons wear off");
                amount = float(WholeNumber(float(std::floor(double(amount / reinterpret_cast<const float*>(game->data + factors.offset)[difficulty] + 0.5f)))));
            }
            ScriptObject& spec = Part(m, weapon, u"m_WeaponSpec");
            if (Field<int32_t>(m, Needed(m.Use(Inside(m, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition"))), u"m_Durability") < 1)
                return false; // it lasts for ever
            float& left = Field<float>(m, weapon, u"m_Durability");
            left -= amount;
            if (left <= 0.0f && !Inside(m, spec, u"m_30Melee").Get<bool>(u"m_Stuck"))
                throw NotWritten("a weapon that breaks");
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, weapon, u"m_Owner"));
            if (!owner || !Is(m, *owner, u"SHGame.SHPawn") || left > amount)
                return false;
            const Members effects = Inside(m, spec, u"m_40Destruction").Inside(u"m_XEffects");
            if (effects.Get<ScriptObject*>(u"m_WearOutParticle"))
                throw NotWritten("what flies off a weapon that nearly breaks");
            PlayFor(m, state, *owner, effects.Get<ScriptObject*>(u"m_WearOutSound"), Field<Vector>(m, *owner, u"Location"), false, false);
            return false;
        }

        // 82B09F58: by how much
        void WearOut(ScriptMachine& m, EngineState& state, ScriptObject& blow)
        {
            float most = 0.0f;
            const ScriptArray &hits = Field<ScriptArray>(m, blow, u"m_Hits"), &targets = Field<ScriptArray>(m, blow, u"m_Targets");
            for (int32_t i = hits.count; i-- > 0;)
                // The original never forgets the hits of earlier blows, whose numbers may be too high for the targets of this one. It reads what was there before then.
                if (const int32_t which = reinterpret_cast<const int32_t*>(hits.data)[i]; which < targets.count)
                    most = std::max(most, InList(m, blow, u"m_Targets", targets, which).Get<float>(u"m_WearOutCoef"));
            ScriptObject& weapon = Part(m, blow, u"m_Weapon");
            const Members power = Inside(m, Needed(m.Use(Inside(m, Part(m, weapon, u"m_WeaponSpec"), u"m_10Basic").Get<ScriptObject*>(u"m_Definition"))), u"m_XMelee");
            const int32_t usual = power.Inside(u"m_Attack").Get<int32_t>(u"m_WearOut"), strong = power.Inside(u"m_PowerAttack").Get<int32_t>(u"m_WearOut");
            const float wear = MulAdd(float(strong - usual), Field<float>(m, Part(m, blow, u"m_AttackAction"), u"m_PowerAttackCharge"), float(usual));
            Wears(m, state, weapon, float(WholeNumber(float(std::floor(double(MulAdd(wear, most, 0.5f)))))));
        }
    }

    void GoOnWithBlow(ScriptMachine& m, EngineState& state, ScriptObject& blow, float seconds)
    {
        const std::vector<Stroke> strokes = FollowSwing(m, state, Part(m, blow, u"m_DmgModel"), seconds);
        const ObjectVariable& kept = ElementOf(m, blow, u"m_Segments"); // SHAttack_Melee.MeleeAttack_Segment
        static_assert(sizeof(Stroke) == 36);
        if (kept.element_size != sizeof(Stroke))
            throw ScriptError("pieces of a blow's way that are laid out in another way");
        ScriptArray& all = Field<ScriptArray>(m, blow, u"m_Segments");
        ResizeArray(kept, all, int32_t(strokes.size()));
        if (!strokes.empty())
            std::memcpy(all.data, strokes.data(), strokes.size() * sizeof(Stroke));
        Field<int32_t>(m, blow, u"m_DbgGenSegNum") += int32_t(strokes.size());
        Sift(m, blow, strokes);
        ScriptObject& person = Part(m, blow, u"m_Pawn");
        Vector& eyes = Field<Vector>(m, blow, u"m_VisCheckOrigin"); // function 1476, 82C203A0
        eyes = Field<Vector>(m, person, u"Location"), eyes.z += Field<float>(m, person, u"EyeHeight");
        for (const Stroke& one : strokes)
        {
            if (!Meet(m, state, blow, one))
                continue;
            if (bool& wears = Field<bool>(m, blow, u"m_ApplyWearOut"); wears)
                WearOut(m, state, blow), wears = false;
            if (Field<bool>(m, blow, u"m_StopOnHit"))
            {
                Field<bool>(m, Part(m, blow, u"m_AttackAction"), u"m_StoppedDueToCollision") = true;
                Field<float>(m, Part(m, person, u"Mesh"), u"ForcedDeltaTime") = one.time;
                EndBlow(m, blow);
                break;
            }
        }
    }
}
