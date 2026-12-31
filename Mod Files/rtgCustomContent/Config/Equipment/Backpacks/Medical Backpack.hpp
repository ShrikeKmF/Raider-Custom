// Medical packs on the vanilla carryall (was PTV Delta Pack, which is not in modset V6.1).
// The RTG medical bag textures only fit the Delta Pack model, so these use the carryall's own colours.
class B_Carryall_blk;
class RTG_MedicalBackpack_Black : B_Carryall_blk
{
    scope = 2;
    displayname = "[RTG] Medical Pack (BLK)";
    maximumLoad = RTG_BACKPACK_LOAD;
    tf_hasLRradio = 0;
    class XtdGearInfo { model = "ACEAX_Medical_Pack"; camo = "BLK";};
};
class B_Carryall_khk;
class RTG_MedicalBackpack_Tan : B_Carryall_khk
{
    scope = 2;
    displayname = "[RTG] Medical Pack (TAN)";
    maximumLoad = RTG_BACKPACK_LOAD;
    tf_hasLRradio = 0;
    class XtdGearInfo { model = "ACEAX_Medical_Pack"; camo = "TAN";};
};
class B_Carryall_oli;
class RTG_MedicalBackpack_OD : B_Carryall_oli
{
    scope = 2;
    displayname = "[RTG] Medical Pack (OD)";
    maximumLoad = RTG_BACKPACK_LOAD;
    tf_hasLRradio = 0;
    class XtdGearInfo { model = "ACEAX_Medical_Pack"; camo = "OD";};
};
