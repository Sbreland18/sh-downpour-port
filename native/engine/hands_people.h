// People with hands and a bag, and things for them, for the tests of both (no game data).
#pragma once

#include "character_states_people.h"

#include "hands.h"
#include "player_animations.h"

namespace
{
    struct Holders : People
    {
        using People::People;

        auto slot_of(ScriptObject& o, const char16_t* n, int32_t i = 0) -> ScriptObject*& { return reinterpret_cast<ScriptObject**>(list(o, n).data)[i]; }

        // Somebody with two hands and a bag
        struct Holder
        {
            Actor a;
            ScriptObject *hands = nullptr, *bag = nullptr, *skin = nullptr;
            Person& p() const { return *a.p; }
        };
        auto socket(ScriptObject& mesh, const char16_t* called, const char16_t* bone, const char16_t* cls = u"Engine.SkeletalMeshSocket") -> ScriptObject&
        {
            ScriptObject& one = make(cls);
            named(one, u"SocketName") = name(called), named(one, u"BoneName") = name(bone);
            put(mesh, u"Sockets", &one);
            return one;
        }
        auto holder()
        {
            Holder h{ able(u"SHGame.AnimStateDrop", u"SHGame.PawnActionLand", false) };
            Person& p = h.p();
            // a body of their own, with places for things
            h.skin = in(*p.mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"), p.state.skeletons[h.skin] = p.state.skeletons[&shape];
            for (const char16_t* bone : { u"RightHand", u"LeftHand", u"Belt" })
                socket(*h.skin, bone, bone);
            h.hands = in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands"), h.bag = in(*h.hands, u"m_InvManager") = &make(u"SHGame.Bag");
            in(*h.hands, u"m_Pawn") = p.person, in(*h.bag, u"m_Controller") = h.hands, yes(*h.bag, u"m_InformController") = true;
            for (const char16_t* bone : { u"RightHand", u"LeftHand" })
            {
                const Members hand = more(*h.hands, u"m_AttachPoints");
                hand.Get<ScriptName>(u"m_Socket") = name(bone);
                ScriptObject &blow = *(hand.Get<ScriptObject*>(u"m_AttackM") = &make(u"SHGame.SHAttack_Melee")), &model = *(in(blow, u"m_DmgModel") = &make(u"SHGame.SHMeleeWeaponDamageModel"));
                in(model, u"m_Pawn") = p.person, named(model, u"m_SocketName") = name(bone);
                hand.Get<ScriptObject*>(u"m_AttackF") = &make(u"SHGame.SHAttack_Fire");
            }
            in(*p.person, u"LightEnvironment") = &make(u"Engine.LightEnvironmentComponent");
            return h;
        }
        auto hand(Holder& h, int32_t i) { return at(*h.hands, u"m_AttachPoints", i); }
        auto slot(Holder& h, int32_t i) { return at(*h.bag, u"m_Slots", i); }
        auto slots(Holder& h) { return list(*h.bag, u"m_Slots").count; }
        auto stow(Holder& h, ScriptObject& item, int32_t amount = 1)
        {
            const Members one = more(*h.bag, u"m_Slots");
            one.Get<ScriptObject*>(u"m_Item") = &item, one.Get<int32_t>(u"m_Amount") = amount;
            return slots(h) - 1;
        }
        auto data(ScriptObject& item) { return Inside(machine, *in(item, u"m_Definition"), u"m_Data"); }

        // A weapon, with a shape; all of one name are of one kind
        std::map<std::u16string, std::pair<ScriptObject*, ScriptObject*>> kinds;
        auto weapon(const char16_t* id, bool shoots = false) -> ScriptObject&
        {
            auto& [definition, spec] = kinds[id];
            if (!spec)
            {
                spec = &make(u"SHGame.WeaponSpec"), definition = &make(u"SHGame.ThingDefinition");
                Inside(machine, *definition, u"m_Data").Get<std::u16string>(u"m_ID") = id;
                ScriptObject& does = *(Inside(machine, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &make(u"SHGame.WeaponDefinition"));
                Inside(machine, does, u"m_XFire").Get<bool>(u"m_Allowed") = shoots, Inside(machine, *spec, u"m_30Fire").Get<uint8_t>(u"m_GunType") = 2;
            }
            ScriptObject& one = make(u"SHGame.SHInventory_Weapon");
            in(one, u"m_Definition") = definition, in(one, u"m_WeaponSpec") = spec, count(one, u"m_Amount") = 1, count(one, u"m_Flags") = 8, count(one, u"m_AttachPointIndex") = -1;
            in(one, u"m_Mesh") = &form();
            return one;
        }
        auto form(const char16_t* cls = u"Engine.SkeletalMeshComponent") -> ScriptObject&
        {
            ScriptObject &mesh = make(cls), &skin = make(u"Engine.SkeletalMesh"), &paint = make(u"Engine.MaterialInstanceConstant");
            in(mesh, u"SkeletalMesh") = &skin, put(skin, u"Materials", &paint), put(skin, u"Materials", nullptr), in(paint, u"Parent") = &make(u"Engine.MaterialInterface");
            yes(mesh, u"BlockActors") = yes(mesh, u"CollideActors") = yes(mesh, u"BlockRigidBody") = yes(mesh, u"bSyncActorLocationToRootRigidBody") = yes(mesh, u"bAllowAmbientOcclusion") = true;
            return mesh;
        }
        auto cartridges(const char16_t* id, uint8_t gun) -> ScriptObject&
        {
            ScriptObject& one = thing_called(id, u"SHGame.SHInventory_Ammo");
            byte(*(in(one, u"m_AmmoDef") = &make(u"SHGame.AmmoDefinition")), u"m_GunType") = gun;
            count(one, u"m_Flags") = 8, count(one, u"m_Amount") = 1, in(one, u"m_Mesh") = &form();
            return one;
        }
        auto news(Holder& h) { return list(*h.p().person, u"m_NewActions").count; }
        auto last_news(Holder& h) -> ScriptObject& { return *reinterpret_cast<ScriptObject**>(list(*h.p().person, u"m_NewActions").data)[news(h) - 1]; }
        // Where a thing hangs on the person; "" if nowhere
        auto hangs(Holder& h, ScriptObject& item) -> std::u16string
        {
            std::u16string where;
            for (int32_t i = 0; i < list(*h.p().mesh, u"Attachments").count; i++)
                if (const Members one = at(*h.p().mesh, u"Attachments", i); one.Get<ScriptObject*>(u"Component") == in(item, u"m_Mesh"))
                    where += world.Names().Text(one.Get<ScriptName>(u"BoneName"));
            return where;
        }
        // Whether it is lit, shaded and drawn as a part of the person
        auto belongs(Holder& h, ScriptObject& item)
        {
            ScriptObject& mesh = *in(item, u"m_Mesh");
            return in(mesh, u"LightEnvironment") == in(*h.p().person, u"LightEnvironment") && in(mesh, u"ShadowParent") == h.p().mesh;
        }
        auto free(ScriptObject& item)
        {
            ScriptObject& mesh = *in(item, u"m_Mesh");
            return !in(mesh, u"LightEnvironment") && !in(mesh, u"ShadowParent") && yes(mesh, u"bAllowAmbientOcclusion");
        }

        auto brings(const char16_t* thing_name, const char16_t* set, const char16_t* like = u"")
        {
            const Members row = more(*machine.DefaultObject(kind(u"SHGame.WeaponAnimSetsPlayer")), u"AnimSetTable");
            row.Get<ScriptName>(u"Weapon") = name(thing_name), row.Get<ScriptName>(u"ParentWeapon") = name(like), row.Get<ScriptName>(u"AnimSetName") = name(set);
        }
        auto fresh_cache(Person& p) -> ScriptObject&
        {
            ScriptArray& table = list(*machine.DefaultObject(kind(u"SHGame.WeaponAnimSetsPlayer")), u"AnimSetTable");
            ResizeArray(ElementOf(machine, *machine.DefaultObject(kind(u"SHGame.WeaponAnimSetsPlayer")), u"AnimSetTable"), table, 0);
            return *(p.state.animations = &make(u"SHGame.Cache"));
        }
        auto holds(ScriptObject& kept, const char16_t* id) -> int32_t
        {
            for (int32_t i = 0; i < list(kept, u"m_ItemRecords").count; i++)
                if (at(kept, u"m_ItemRecords", i).Get<std::u16string>(u"m_ItemID") == id)
                    return at(kept, u"m_ItemRecords", i).Get<int32_t>(u"m_RefCount");
            return -1;
        }
        auto breaks_into(ScriptObject& one, const char16_t* id)
        {
            ScriptObject& broken = *(Inside(machine, *in(one, u"m_WeaponSpec"), u"m_40Destruction").Inside(u"m_BrokenVersion").Get<ScriptObject*>(u"m_Definition") = &make(u"SHGame.ThingDefinition"));
            Inside(machine, broken, u"m_Data").Get<std::u16string>(u"m_ID") = id;
        }
    };
}
