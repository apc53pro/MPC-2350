from pathlib import Path

from hlconv.sdkscan import ALWAYS, scan_sdk
from tests.fixtures import TempCase

SDK = Path(__file__).resolve().parents[2] / "vendor/halflife/dlls"


class ScanTest(TempCase):
    def scan(self, text):
        (self.tmp / "x.cpp").write_text(text)
        return scan_sdk(self.tmp)

    def test_direct(self):
        n = self.scan('''LINK_ENTITY_TO_CLASS( monster_x, CX );
            // PRECACHE_MODEL("models/no.mdl")
            void CX :: Precache( void ) { PRECACHE_MODEL("models/X.mdl"); if (a) { PRECACHE_SOUND( "x/A.wav" ); } }
            void CX::Other() { PRECACHE_MODEL("models/other.mdl"); }''')["monster_x"]
        self.assertEqual((n.models, n.sounds), ({"models/x.mdl"}, {"sound/x/a.wav"}))

    def test_other(self):
        needs = self.scan('''LINK_ENTITY_TO_CLASS( a, CA ); LINK_ENTITY_TO_CLASS( b, CB );
            void CA::Precache() { UTIL_PrecacheOther( "b" ); PRECACHE_MODEL("models/a.mdl"); }
            void CB::Precache() { UTIL_PrecacheOther( "a" ); PRECACHE_MODEL("models/b.mdl"); }''')
        both = {"models/a.mdl", "models/b.mdl"}
        self.assertEqual((needs["a"].models, needs["b"].models), (both, both))

    def test_sound_array_and_define(self):
        n = self.scan('''#define GLOW "sprites/glow.spr"
            LINK_ENTITY_TO_CLASS( a, CA );
            const char *CA::pHit[] = { "a/1.wav", "a/2.wav", };
            void CA::Precache() { PRECACHE_SOUND_ARRAY( pHit ); PRECACHE_MODEL( GLOW ); }''')["a"]
        self.assertEqual(n.sounds, {"sound/a/1.wav", "sound/a/2.wav"})
        self.assertEqual(n.models, {"sprites/glow.spr"})

    def test_inherited(self):
        needs = self.scan('''class CB : public CEntity { void Precache( void ); }; class CD : public CB { int x; };
            LINK_ENTITY_TO_CLASS( d, CD );
            void CB::Precache() { PRECACHE_MODEL("models/b.mdl"); }''')
        self.assertEqual(needs["d"].models, {"models/b.mdl"})

    def test_calls_base_and_free_function(self):
        n = self.scan('''class CB { }; class CD : public CB { };
            LINK_ENTITY_TO_CLASS( d, CD );
            void Shared( void ) { PRECACHE_MODEL("models/s.mdl"); }
            void CB::Precache() { PRECACHE_MODEL("models/b.mdl"); }
            void CD::Precache() { CB::Precache(); Shared(); }''')["d"]
        self.assertEqual(n.models, {"models/b.mdl", "models/s.mdl"})

    def test_spawn_and_const_method(self):
        n = self.scan('''LINK_ENTITY_TO_CLASS( a, CA );
            char* CA::GetModel() const { return "models/a.mdl"; }
            void CA::Spawn() { PRECACHE_MODEL(GetModel()); }''')["a"]
        self.assertEqual(n.models, {"models/a.mdl"})

    def test_method_inside_class(self):
        needs = self.scan('''class CA : public CI { void Precache( void ) { PRECACHE_MODEL("models/a.mdl"); } };
            class CB : public CI { void Precache( void ) { PRECACHE_MODEL("models/b.mdl"); } };
            LINK_ENTITY_TO_CLASS( a, CA ); LINK_ENTITY_TO_CLASS( b, CB );''')
        self.assertEqual((needs["a"].models, needs["b"].models), ({"models/a.mdl"}, {"models/b.mdl"}))

    def test_same_array_name_in_two_classes(self):
        needs = self.scan('''LINK_ENTITY_TO_CLASS( a, CA ); LINK_ENTITY_TO_CLASS( b, CB );
            const char *CA::pHit[] = { "a.wav" }; const char *CB::pHit[] = { "b.wav" };
            void CA::Precache() { PRECACHE_SOUND_ARRAY( pHit ); }
            void CB::Precache() { PRECACHE_SOUND_ARRAY( pHit ); }''')
        self.assertEqual((needs["a"].sounds, needs["b"].sounds), ({"sound/a.wav"}, {"sound/b.wav"}))

    def test_debug_flag_is_off(self):
        n = self.scan('''LINK_ENTITY_TO_CLASS( g, CG ); void CG::Precache() { PRECACHE_MODEL("models/g.mdl"); }
            void ClientPrecache( void ) { PRECACHE_MODEL("models/p.mdl");
              if (giPrecacheGrunt) UTIL_PrecacheOther("g"); }''')[ALWAYS]
        self.assertEqual(n.models, {"models/p.mdl"})

    def test_other_by_macro(self):
        n = self.scan('''#define CHILD "b"
            LINK_ENTITY_TO_CLASS( a, CA ); LINK_ENTITY_TO_CLASS( b, CB );
            void CA::Precache() { UTIL_PrecacheOther( CHILD ); }
            void CB::Precache() { PRECACHE_MODEL("models/b.mdl"); }''')["a"]
        self.assertEqual(n.models, {"models/b.mdl"})

    def test_spawn_objects(self):
        needs = self.scan('''LINK_ENTITY_TO_CLASS( b, CB );
            const char *CBreakable::pSpawnObjects[] = { NULL, "none", "b", };
            void CB::Precache() { PRECACHE_MODEL("models/b.mdl"); }''')
        self.assertEqual(needs["spawnobject:2"].models, {"models/b.mdl"})
        self.assertNotIn("spawnobject:0", needs)

    def test_real_sdk(self):
        needs = scan_sdk(SDK)
        self.assertIn("models/zombie.mdl", needs["monster_zombie"].models)
        self.assertIn("models/headcrab.mdl", needs["monster_headcrab"].models)
        self.assertIn("models/scientist.mdl", needs["monster_scientist"].models)
        self.assertIn("models/w_battery.mdl", needs["item_battery"].models)
        self.assertNotIn("sound/headcrab/hc_attack1.wav", needs["monster_zombie"].sounds)
        self.assertIn("models/v_shotgun.mdl", needs[ALWAYS].models)
        self.assertIn("sound/player/pl_step1.wav", needs[ALWAYS].sounds)
        self.assertNotIn("models/zombie.mdl", needs[ALWAYS].models)
        self.assertNotIn("models/hgrunt.mdl", needs[ALWAYS].models)
        self.assertIn("models/baby_headcrab.mdl", needs["monster_bigmomma"].models)
        self.assertIn("models/w_battery.mdl", needs["spawnobject:1"].models)
