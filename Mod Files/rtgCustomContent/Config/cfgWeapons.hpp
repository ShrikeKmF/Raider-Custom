class CfgWeapons {
    class ItemCore;
    class ACE_ItemCore;
    class CBA_MiscItem_ItemInfo;
    class Rifle_Base_F;
    class Rifle_Short_Base_F;
    class Rifle_Long_Base_F;
    class Pistol_Base_F;
    class ItemInfo;
    class ItemRadio;
    class VestItem;
    class InventoryOpticsItem_Base_F;
    class InventoryMuzzleItem_Base_F;
    class InventoryUnderItem_Base_F;
    class Vest_Camo_Base: ItemCore
    {
        class ItemInfo;
    };
    class UniformItem;
    class Binocular;
    class NVGoggles: Binocular
    {
        class ItemInfo;
    };
    class Mode_SemiAuto;
    class Mode_FullAuto;
    class Mode_Burst;
    class WeaponSlotsInfo;
    class Launcher_Base_F;

    // Equipment
    #include "\rtgCustomContent\Config\Equipment\Medical Equipment.hpp"
    #include "\rtgCustomContent\Config\Equipment\Night Vision.hpp"
    #include "\rtgCustomContent\Config\Equipment\RTG Armbands.hpp"
    // Modset V6.1 gear: BLACK JACK uniforms, MIG vests
    #include "\rtgCustomContent\Config\Equipment\Uniforms\BJ Uniforms.hpp"
    #include "\rtgCustomContent\Config\Equipment\Vests\MIG Vests.hpp"
    #include "\rtgCustomContent\Config\Equipment\Vests\EF.hpp"

    // Weapons
    #include "\rtgCustomContent\Config\Weapons\xm7.hpp"
    #include "\rtgCustomContent\Config\FIM92J\weapons.hpp"
};