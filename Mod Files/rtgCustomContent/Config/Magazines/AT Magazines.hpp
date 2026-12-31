// MAAWS
class MRAWS_HEAT_F;
class rtg_MRAWS_HEAT_F : MRAWS_HEAT_F {
    
    ammo = "rtg_heat_MRAAWS";
    scope = 2;
    displayname = "[RTG] MAAWS HEAT";
    displaynameshort = "84mm HEAT";
    mass = 65;
};

class MRAWS_HE_F;
class rtg_MRAWS_HE_F : MRAWS_HE_F {
    
    ammo = "rtg_hedp_MRAAWS";
    scope = 2;
    displayname = "[RTG] MAAWS HEDP";
    displaynameshort = "84mm HEDP";
    mass = 45;
};

// RPG: now on the RHS RPG-7 rounds (was Reaction Forces PSRL-1, a CDLC not in the modset)
class rhs_rpg7_TBG7V_mag;
class RTG_RPG_HE : rhs_rpg7_TBG7V_mag 
{
    
    scope = 2;
    displayname = "[RTG] OG-7MVL HE";
    displaynameshort = "73mm HE";
    mass = 29.98;
    dlc="raiderTactical";
};

class rhs_rpg7_PG7VM_mag;
class RTG_RPG_HEAT : rhs_rpg7_PG7VM_mag 
{
    
    scope = 2;
    displayname = "[RTG] PG-7M HEAT";
    displaynameshort = "73mm HEAT";
    mass = 61.3;
    dlc="raiderTactical";
};

class rhs_rpg7_OG7V_mag;
class RTG_RPG_Frag : rhs_rpg7_OG7V_mag 
{
    
    scope = 2;
    displayname = "[RTG] OG-7VM FRAG";
    displaynameshort = "40mm FRAG";
    mass = 29.98;
    dlc="raiderTactical";
};
