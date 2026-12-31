// FIM-92J Stinger, ported from Shrike's SHR_FIM92J (sst_main + sst_ace) into the RTG mod. Prefix rtgsst_.
	class rhs_weap_fim92;
	class rtgsst_weap_fim92j: rhs_weap_fim92 {
		// ACE overpressure (from sst_ace)
		ace_overpressure_range = 6;
		ace_overpressure_angle = 40;
		ace_overpressure_damage = 0.6;
		ace_overpressure_offset = 1.45;

		author = "Shrike";
		displayName = "FIM-92J Stinger";
		descriptionShort = "Missile launcher<br />Caliber: 70 mm<br />Type: Surface-to-air";
		magazines[] = {"rtgsst_fim92j_mag", "rhs_fim92_mag"};
		maxRange = 4800;

		// Lock: 4 s once the target is in the seeker cone (RHS F: 5 s), about 5 s from first aiming at it.
		// Seeker tone (rtgsst_fnc_seeker): growl while acquiring, so the engine's locking beep is muted; the engine
		// plays the J's ~1300 Hz lock tone when it locks. After lock the target is held within rtgsst_keepCone
		// degrees of the aim so the gunner can lead before firing.
		weaponLockDelay = 4;
		rtgsst_seeker = 1;
		rtgsst_keepCone = 20;     // after the lock starts it is held within this of the aim, for leading (deg)
		lockingTargetSound[] = {"A3\Sounds_F\arsenal\weapons\Launchers\Titan\locking_Titan", 0, 1};
		lockedTargetSound[] = {"\rtgCustomContent\FIM92J\sounds\rtgsst_lock.ogg", 0.5, 1};   // engine plays the J lock tone when it locks

		class Library {
			libTextDesc = "The FIM-92J is a remanufactured Block I Stinger with a new flight motor and a proximity fuze. It still goes for a direct hit, but bursts at closest approach when it would miss, so it can kill small drones. Range 4.8 km.";
		};
	};
