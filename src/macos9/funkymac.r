/* FunkyMac resources: 32 MB memory partition, menus, and alerts. */
#include "Processes.r"
#include "Menus.r"
#include "Dialogs.r"
#include "Finder.r"

resource 'SIZE' (-1) {
	reserved,
	acceptSuspendResumeEvents,
	reserved,
	canBackground,
	doesActivateOnFGSwitch,
	backgroundAndForeground,
	dontGetFrontClicks,
	ignoreChildDiedEvents,
	is32BitCompatible,
	isHighLevelEventAware,
	onlyLocalHLEvents,
	notStationeryAware,
	dontUseTextEditServices,
	reserved,
	reserved,
	reserved,
	32 * 1024 * 1024,
	12 * 1024 * 1024
};

resource 'MBAR' (128) {
	{ 128, 129 }
};

resource 'MENU' (128) {
	128, textMenuProc, 0x7FFFFFFD, enabled, apple,
	{
		"About FunkyMac...", noIcon, noKey, noMark, plain;
		"-", noIcon, noKey, noMark, plain
	}
};

resource 'MENU' (129) {
	129, textMenuProc, allEnabled, enabled, "File",
	{
		"Fullscreen", noIcon, "F", noMark, plain;
		"-", noIcon, noKey, noMark, plain;
		"Quit", noIcon, "Q", noMark, plain
	}
};

/* 130: Fatal error alert */
resource 'ALRT' (130) {
	{0, 0, 128, 400}, 130,
	{
		OK, visible, sound1;
		OK, visible, sound1;
		OK, visible, sound1;
		OK, visible, sound1
	},
	alertPositionMainScreen
};

resource 'DITL' (130) {
	{
		{94, 316, 114, 384}, Button { enabled, "Quit" };
		{14, 70, 86, 384}, StaticText { disabled, "^0" }
	}
};

/* 131: About FunkyMac */
resource 'ALRT' (131) {
	{0, 0, 146, 400}, 131,
	{
		OK, visible, silent;
		OK, visible, silent;
		OK, visible, silent;
		OK, visible, silent
	},
	alertPositionMainScreen
};

resource 'DITL' (131) {
	{
		{112, 316, 132, 384}, Button { enabled, "OK" };
		{14, 72, 34, 384}, StaticText { disabled, "FunkyMac ^0" };
		{38, 72, 104, 384}, StaticText { disabled,
			"Native Friday Night Funkin' engine for PowerPC Mac OS 9.\r"
			"Drop base assets in Data/ and mod overrides in Mods/." }
	}
};
