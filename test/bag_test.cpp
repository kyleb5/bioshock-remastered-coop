// What a friend carries, without a game.
#include "../src/bag.h"

static int failures = 0;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

int main()
{
    Bag b;
    b.weapons = {"ShockGame.Wrench", "ShockGame.Pistol"};
    b.items = {{"ShockGame.Pistol_Bullet", 4}, {"ShockDesignerClasses.MedHypo", 6}};
    b.map = "1-Welcome", b.credits = 35, b.adam = 160, b.health = 80, b.maxHealth = 200, b.eve = 12.5f, b.maxEve = 35, b.slots[1] = 2;
    b.plasmids.push_back("Incinerate");
    Bag c;
    std::string text = WriteBag(b);
    Check(ReadBag(text, c) && c.map == b.map && c.weapons == b.weapons && c.items == b.items && c.credits == 35 && c.adam == 160 &&
          c.health == 80 && c.eve == 12.5f && c.slots[1] == 2 && c.plasmids == b.plasmids, "written and read back the same");
    Check(!ReadBag(text.substr(0, text.size() - 10), c) && !ReadBag("", c) && !ReadBag("bag 9\nend\n", c), "a broken file is refused");
    Bag later = b;
    later.items.erase("ShockDesignerClasses.MedHypo");
    Remember(b, later);
    Check(later.items["ShockDesignerClasses.MedHypo"] == 0 && later.items.size() == 2, "used up is remembered as none");
    {   // a leftover dose of Lot 192
        Bag had, none;
        had.items = {{kLot192, 1}, {"ShockGame.Pistol_Bullet", 4}}, none.items = {{kLot192, 0}, {"ShockGame.Pistol_Bullet", 4}};
        const auto taken = BagChanges(none, had);
        Check(BagChanges(had, none).empty() && taken.size() == 1 && taken[0].by == -1, "a dose of Lot 192 is never given back, only taken");
    }
    {   // a level that does not know some of it
        Bag now;
        now.map = "4-Recreation", now.items = {{"ShockGame.Pistol_Bullet", 7}}, now.weapons = {"ShockGame.Wrench"};
        Absent a;
        a.items["ShockDesignerClasses.MedHypo"] = 6, a.items["ShockGame.Pistol_Bullet"] = 4, a.weapons = {"ShockGame.Pistol"}, a.plasmids = {"Incinerate"};
        for (int i = 0; i < 2; ++i) Remember(b, now), CarryOn(a, now);
        Check(now.items["ShockDesignerClasses.MedHypo"] == 6 && now.items["ShockGame.Pistol_Bullet"] == 7 && now.weapons.size() == 2 && now.plasmids.size() == 1,
              "what a level does not know is kept for the next one, once");
        Check(TooMuch(300, 200, 100) == 100 && TooMuch(300, 200, 40) == 40 && TooMuch(200, 200, 50) == 0 && TooMuch(150, 200, 50) == 0 && TooMuch(300, 0, 100) == 0,
              "only what the host bought is taken off, and never more");
    }
    {
        Bag mine, theirs;
        mine.progress = theirs.progress = true;
        mine.slots[1] = theirs.slots[1] = 2, mine.maxHealth = theirs.maxHealth = 200, mine.maxEve = theirs.maxEve = 35;
        mine.plasmids = {"ElectricBolt", "Telekinesis"};
        theirs.plasmids = {"ElectricBolt", "Telekinesis", "AirBlast", "SneakAttack", "HackingExpert", "BloodLust"};
        Check(HostBought(mine, theirs, false, {}) == std::vector<std::string>({"AirBlast"}), "coming back: only what cannot be found was surely bought");
        Check(HostBought(mine, theirs, true, {}) == std::vector<std::string>({"AirBlast", "SneakAttack"}), "together all the time: what was not shared was bought");
        Check(HostBought(mine, theirs, true, {"sneakattack"}) == std::vector<std::string>({"AirBlast"}), "found a moment before leaving: it stays");
        mine.plasmids = {"Telekinesis", "Incineration"}, theirs.plasmids = {"IncinerationTwo", "ElectricBoltTwo", "IcicleAssaultTwo"};
        Check(HostBought(mine, theirs, true, {}) == std::vector<std::string>({"IncinerationTwo", "IcicleAssaultTwo"}), "nobody is left without a bolt the story needs");
        // The host bought for 300; the friend has all of it, and 300 of their own.
        theirs.plasmids = {"AirBlast", "ArmoredBody", "MedHypoOmnisynthesis", "BioAmmoEfficiency", "IcicleAssault", "SneakAttack"};
        mine.plasmids = theirs.plasmids;
        mine.adam = 300;
        mine.equipped[1][0] = "ArmoredBody", mine.inHand = "ShockGame.AirBlast";
        Check(NeverPaidFor(mine, theirs) == std::vector<std::string>({"MedHypoOmnisynthesis", "BioAmmoEfficiency", "IcicleAssault"}), "taken back up to what is over; not what is in use or was found");
        mine.adam = 210;
        Check(NeverPaidFor(mine, theirs).empty(), "a little more than the host is no proof");
        mine.adam = 300, theirs.maxHealth = 270;
        Check(NeverPaidFor(mine, theirs).empty(), "nor when the host spent it on health");
        theirs.maxHealth = 200;
        mine.own = true;
        Bag again;
        mine.map = "2-Fisheries";
        Check(NeverPaidFor(mine, theirs).empty() && ReadBag(WriteBag(mine), again) && again.own, "and it is done once only");
        mine.own = false;
        Check(ReadBag(WriteBag(mine), again) && !again.own, "a file from before says nothing");
    }
    Bag host = b;
    host.items["ShockGame.Pistol_Bullet"] = 10, host.items["New.Thing"] = 3;
    auto change = BagChanges(later, host);
    int bullets = 0, meds = 0, fresh = 0;
    for (auto& x : change) (x.item == "ShockGame.Pistol_Bullet" ? bullets : x.item == "New.Thing" ? fresh : meds) = x.by;
    Check(bullets == -6 && meds == -6 && fresh == 0, "their own amounts, and new kinds of things stay");
    Bag start;
    start.map = "1-Welcome";
    Check(!SameStory(b, start), "not for a host who started again");
    Bag on = b;
    on.map = "1-Medical", on.weapons.push_back("ShockGame.MachineGun");
    Check(SameStory(b, on) && !SameStory(on, b), "forward in the story, not back");

    {   // the friend finds more weapons than the host has
        Bag kept = b, host2 = b;
        kept.map = host2.map = "1-Medical";
        host2.weapons = {"ShockGame.Wrench", "ShockGame.Pistol", "ShockGame.MachineGun"};
        kept.weapons = {"ShockGame.Wrench", "ShockGame.Pistol", "ShockGame.MachineGun", "ShockGame.Shotgun", "ShockGame.Crossbow", "ShockGame.ChemicalThrower"};
        kept.hostWeapons = host2.weapons;
        kept.reach = 20;
        Bag again;
        Check(ReadBag(WriteBag(kept), again) && again.hostWeapons == kept.hostWeapons && again.reach == 20, "what the host had is written down, too");
        Check(SameStory(kept, host2), "more weapons than the host: still the same game");
        Check(!SameStory(kept, start), "the host started again: not the same");
        kept.map = "2-Fisheries";
        Check(SameStory(kept, host2), "the host went back a level: still the same game");
        host2.weapons.pop_back();
        Check(!SameStory(kept, host2), "an older save of the host: not");
        kept.hostWeapons.clear();
        host2.map = "2-Fisheries";
        host2.weapons = {"ShockGame.Wrench", "ShockGame.Pistol", "ShockGame.Shotgun"};
        Check(SameStory(kept, host2), "a file from before, further on in the story");
        Bag now;
        now.map = "1-Medical";
        Remember(kept, now);
        Check(now.reach == 20 && Reach(now) == 20 && BetterFile({true, Reach(now), 9}, {true, 20, 8}), "back in an earlier level: the newer things count");
    }

    // Upgrades, research and what is equipped.
    Bag full = b;
    full.progress = true, full.combatSlots = 3, full.slots[0] = 9;
    full.research["MeleeThug"] = {140, "MedicalMeleeThugResistanceSet"}, full.research["Bouncer"] = {0, ""};
    full.upgrades = {"ShockGame.Pistol Damage"};
    full.bonuses = {"ShockPlayerResearchLevelUp_MeleeThug_1_spec", "pistolAllocatedWeaponStat_Damage_spec"};
    full.equipped[0][1] = "ElectricBoltTwo", full.equipped[3][5] = "WrenchJockey", full.inHand = "ShockGame.ElectricBoltTwo";
    text = WriteBag(full);
    bool same = ReadBag(text, c) && c.progress && c.combatSlots == 3 && c.upgrades == full.upgrades && c.bonuses == full.bonuses && c.inHand == full.inHand &&
                c.research.size() == 2 && c.research["meleethug"].score == 140 && c.research["MeleeThug"].resistance == "MedicalMeleeThugResistanceSet" && c.research["Bouncer"].resistance.empty();
    for (int t = 0; t < kTracks; ++t) for (int i = 0; i < kTrackSlots; ++i) same &= c.equipped[t][i] == full.equipped[t][i];
    Check(same && c.weapons == full.weapons && c.items == full.items && WriteBag(c) == text, "upgrades, research and equipped things read back the same");

    Check(ReadBag("bag 1\nmap 1-Welcome\nbody 80.0 200.0 12.5 35.0\nmoney 35 160\nslots 8 2 2 1\nweapon ShockGame.Pistol\nitem 4 ShockGame.Pistol_Bullet\nend\n", c) &&
          !c.progress && c.upgrades.empty() && c.Has("ShockGame.Pistol") && c.SlotsOf(0) == 2 && c.SlotsOf(2) == 1 && c.SlotsOf(3) == 3, "a file from the version before still loads");
    Check(!ReadBag("bag 1\nmap 1-Welcome\nequip 4 0 Incinerate\nend\n", c) && !ReadBag("bag 1\nmap 1-Welcome\nequip 0 6 Incinerate\nend\n", c) &&
          !ReadBag("bag 1\nmap 1-Welcome\nresearch -5 Bouncer\nend\n", c), "slots and scores that cannot be are refused");

    Bag without = full;
    without.weapons = {"ShockGame.Wrench"}, without.upgrades.clear();
    Remember(full, without);
    Bag stripped = full;
    stripped.upgrades.clear();
    Remember(full, stripped);
    Check(without.upgrades == full.upgrades && stripped.upgrades.empty(), "upgrades wait for a gun that is not carried, and only then");

    Check(IsProgressBonus("ShockPlayerResearchLevelUp_MeleeThug_1_spec") && IsProgressBonus("pistolAllocatedWeaponStat_Damage_spec") &&
          IsProgressBonus("ShockPlayerAppliedStrictlySuperiorMod_Shotgun_spec") && !IsProgressBonus("ShockPlayerPlasmidEquipped_ArmoredBody_spec") &&
          !IsProgressBonus("ShockPlayerAppliedMedHypoOmniSynthesis_spec") && !IsProgressBonus("") && !IsProgressBonus("_spec") &&
          BonusName("ShockPlayerResearchLevelUp_MeleeThug_1_spec_") == "ShockPlayerResearchLevelUp_MeleeThug_1_spec" && BonusName("A_spec") == "A_spec" && BonusName("").empty(), "only the bonuses of research and upgrades are touched");
    // The Big Daddy suit is part of the host's world, so a friend has whatever parts the host has; none of that is ours to take off.
    bool suit = true;
    for (const char* n : {"ShockPlayerScriptTrigger_BigDaddyArmor_spec", "ShockPlayerScriptTrigger_PlayerIsAProtector_spec", "ShockPlayerScriptTrigger_GaveResiBigDaddy_spec"}) suit &= !IsProgressBonus(n);
    Check(suit, "the Big Daddy suit is left alone");
    Check(OlderPlasmid("ElectricBolt", "ElectricBoltTwo") && OlderPlasmid("electricboltTwo", "ElectricBoltThree") && !OlderPlasmid("ElectricBoltTwo", "ElectricBolt") &&
          !OlderPlasmid("ElectricBolt", "ElectricBolt") && !OlderPlasmid("Incinerate", "ElectricBoltTwo"), "versions of one plasmid are known");

    // The host's set becomes the friend's, whatever was there; numbers stand for names.
    int want[kTrackSlots] = {7, 0, 9, 3}, have[kTrackSlots] = {9, 5, 7, 3};
    bool offFirst = true, putting = false;
    for (const EquipStep& s : EquipSteps(want, have)) {
        putting |= s.on;
        offFirst &= s.on == putting && (s.on || have[s.slot] == s.plasmid);
        have[s.slot] = s.on ? s.plasmid : 0;
    }
    Check(offFirst && std::equal(want, want + kTrackSlots, have) && EquipSteps(want, have).empty(), "slots end up as wanted, and a second time changes nothing");
    Check(BetterFile({true, 10, 5}, {false, 20, 4}) && !BetterFile({false, 20, 9}, {true, 0, 1}), "what was kept since the last new game together goes first");
    Check(BetterFile({true, 11, 1}, {true, 10, 9}) && BetterFile({false, 10, 9}, {false, 10, 8}) && !BetterFile({false, 10, 7}, {false, 10, 8}), "then the furthest, then the newest");
    Bag searched, after, back;
    searched.map = after.map = "1-Welcome";
    searched.emptied = {1, 0xFEDCBA9876543210ull};
    after.emptied = {7};
    Remember(searched, after);
    Check(ReadBag(WriteBag(after), back) && back.emptied == std::set<uint64_t>({1, 7, 0xFEDCBA9876543210ull}), "what was emptied is remembered, over later visits too");
    printf("%d failures\n", failures);
    return failures != 0;
}
