// FIM-92J Stinger, ported from Shrike's SHR_FIM92J (sst_main + sst_ace) into the RTG mod. Prefix rtgsst_.
	// Parent chain declared down to the IR sensor so rtgsst_ammo_fim92j can override nested classes.
	// Bases match vanilla (M_Titan_AA) and RHS (rhs_ammo_fim92_missile) exactly; changing a base here would
	// re-parent their classes.
	class MissileBase;
	class M_Titan_AA: MissileBase {
		class Components;
	};
	class rhs_ammo_fim92_missile: M_Titan_AA {
		class Components: Components {
			class SensorsManagerComponent {
				class Components {
					class IRSensorComponent: SensorTemplateIR {
						class AirTarget;
						class GroundTarget;
					};
				};
			};
		};
	};
	class rtgsst_ammo_fim92j: rhs_ammo_fim92_missile {
		// ACE (from sst_ace)
		maneuvrability = 0;
		class ace_missileguidance: ace_missileguidance_type_Stinger {
			enabled = 1;
			flareDistanceFilter = 50;
			flareAngleFilter = 0.8;
			seekerAccuracy = 0.9;
			seekerMaxRange = 4800;
			seekerMinRange = 100;
		};

		ace_frag_skip = 0;
		ace_frag_charge = 1500;
		ace_frag_metal = 2500;
		ace_frag_gurney_c = 2501;
		ace_frag_gurney_k = 0.5;
		ace_frag_classes[] = {"ace_frag_tiny_HD", "ace_frag_small_HD", "ace_frag_small_HD", "ace_frag_medium_HD"};

		// TDD proximity fuze (read by rtgsst_fnc_fired / rtgsst_fnc_fuzePFH)
		rtgsst_fuze_enabled = 1;
		rtgsst_fuze_range = 5;          // burst if closest approach passes within this of the hull (m)
		rtgsst_fuze_armDistance = 100;  // safe-arm distance from the launch point (m)
		rtgsst_fuze_hullCoef = 0.5;     // share of the bounding radius counted as hull (direct-hit zone)
		proximityExplosionDistance = 0;  // engine proximity fuze off; the TDD script decides

		// warhead
		indirectHit = 80;
		indirectHitRange = 12;
		explosionEffects = "HERocketExplosion";
		submunitionConeType[] = {"randomcenter", 40};

		// seeker and lock
		cmImmunity = 0.97;
		missileLockMinDistance = 200;
		missileLockMaxDistance = 4800;
		maxControlRange = 4800;
		timeToLive = 17;

		class Components: Components {
			class SensorsManagerComponent: SensorsManagerComponent {
				class Components: Components {
					class IRSensorComponent: IRSensorComponent {
						class AirTarget: AirTarget {
							minRange = 200;
							maxRange = 4800;
						};
						class GroundTarget: GroundTarget {
							minRange = 200;
						};
						minTrackableATL = 5;
						// 45 deg field of view (F: 35) so the lock holds while leading by up to 20 deg
						angleRangeHorizontal = 45;
						angleRangeVertical = 45;
					};
				};
			};
		};
	};
