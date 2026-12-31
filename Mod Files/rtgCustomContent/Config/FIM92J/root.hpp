// FIM-92J Stinger, ported from Shrike's SHR_FIM92J (sst_main + sst_ace) into the RTG mod. Prefix rtgsst_.
// Root-level classes (included from config.cpp before cfgAmmo.hpp).
class SensorTemplateIR;
class ace_missileguidance_type_Stinger;

class Extended_FiredBIS_EventHandlers {
	class CAManBase {
		class rtgsst_main {
			firedBIS = "_this call rtgsst_fnc_fired";
		};
	};
};

class CfgSounds {
	// Seeker sounds (synthesized). Growl clips come in five volume levels (_1 quiet to _5 loud) because
	// playSound has no volume argument; rtgsst_fnc_seeker picks the level from the IR signal.
	class rtgsst_growl_weak_1 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_weak.ogg", 0.15, 1}; titles[] = {}; };
	class rtgsst_growl_weak_2 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_weak.ogg", 0.3, 1}; titles[] = {}; };
	class rtgsst_growl_weak_3 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_weak.ogg", 0.5, 1}; titles[] = {}; };
	class rtgsst_growl_weak_4 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_weak.ogg", 0.7, 1}; titles[] = {}; };
	class rtgsst_growl_weak_5 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_weak.ogg", 0.9, 1}; titles[] = {}; };
	class rtgsst_growl_mid_1 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_mid.ogg", 0.15, 1}; titles[] = {}; };
	class rtgsst_growl_mid_2 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_mid.ogg", 0.3, 1}; titles[] = {}; };
	class rtgsst_growl_mid_3 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_mid.ogg", 0.5, 1}; titles[] = {}; };
	class rtgsst_growl_mid_4 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_mid.ogg", 0.7, 1}; titles[] = {}; };
	class rtgsst_growl_mid_5 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_mid.ogg", 0.9, 1}; titles[] = {}; };
	class rtgsst_growl_steady_1 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_steady.ogg", 0.15, 1}; titles[] = {}; };
	class rtgsst_growl_steady_2 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_steady.ogg", 0.3, 1}; titles[] = {}; };
	class rtgsst_growl_steady_3 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_steady.ogg", 0.5, 1}; titles[] = {}; };
	class rtgsst_growl_steady_4 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_steady.ogg", 0.7, 1}; titles[] = {}; };
	class rtgsst_growl_steady_5 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_steady.ogg", 0.9, 1}; titles[] = {}; };
	class rtgsst_growl_clutter_1 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_clutter.ogg", 0.15, 1}; titles[] = {}; };
	class rtgsst_growl_clutter_2 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_clutter.ogg", 0.3, 1}; titles[] = {}; };
	class rtgsst_growl_clutter_3 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_clutter.ogg", 0.5, 1}; titles[] = {}; };
	class rtgsst_growl_clutter_4 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_clutter.ogg", 0.7, 1}; titles[] = {}; };
	class rtgsst_growl_clutter_5 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_growl_clutter.ogg", 0.9, 1}; titles[] = {}; };
	class rtgsst_lock_1 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_lock.ogg", 0.15, 1}; titles[] = {}; };
	class rtgsst_lock_2 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_lock.ogg", 0.3, 1}; titles[] = {}; };
	class rtgsst_lock_3 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_lock.ogg", 0.5, 1}; titles[] = {}; };
	class rtgsst_lock_4 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_lock.ogg", 0.7, 1}; titles[] = {}; };
	class rtgsst_lock_5 { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_lock.ogg", 0.9, 1}; titles[] = {}; };
	class rtgsst_iff_friend { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_iff_friend.ogg", 0.8, 1}; titles[] = {}; };
	class rtgsst_iff_unknown { name = ""; sound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_iff_unknown.ogg", 0.8, 1}; titles[] = {}; };
};
