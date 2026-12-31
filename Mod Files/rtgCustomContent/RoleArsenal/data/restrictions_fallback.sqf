/*
	Mission-template restrictions (class DisallowedEquipment in a mission). RTG missions have none,
	so the fallback lists are empty: nothing blacklisted, restricted or tabbed.
*/
RTGRA_fallbackRestrictions = createHashMapFromArray [
	["blacklisted", []],
	["restrictedItems", []],
	["tabbedItems", []]
];
