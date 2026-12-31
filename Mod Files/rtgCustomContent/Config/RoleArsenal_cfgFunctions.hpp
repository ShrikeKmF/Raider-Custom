// RTG Role Arsenal - function registration (included inside CfgFunctions by config.cpp)

class RTGRA {
	tag = "RTGRA";
	class core {
		file = "\rtgCustomContent\functions\rolearsenal";
		class init { postInit = 1; };
		class server {};
		class resolveElement {};
		class roleCheck {};
		class buildIndex {};
		class resolve {};
		class glob {};
		class matchList {};
		class readLists {};
		class applyLists {};
		class prepare {};
		class buildPool {};
		class maxMagnification {};
		class open {};
		class applyKit {};
		class findKit {};
		class kitFor {};
		class camoKit {};
		class kitIssues {};
		class saveKit {};
		class restock {};
		class checkLoadout {};
		class log {};
		class addActions {};
		class makeArsenal {};
		class exportKit {};
		class harvest {};
		class arsenalOverlay {};
	};
	class ui {
		file = "\rtgCustomContent\functions\rolearsenal";
		class openUI {};
		class uiOnState {};
		class uiRefresh {};
		class uiDetails {};
		class uiSelect {};
		class uiOnResult {};
	};
};
