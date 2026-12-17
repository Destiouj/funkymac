/* FunkyMac Data Installer resources (4 MB partition, dialogs, alerts). */
#include "Processes.r"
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
	4 * 1024 * 1024,
	2 * 1024 * 1024
};

/* 128: Confirm Install */
resource 'ALRT' (128) {
	{0, 0, 146, 420}, 128,
	{
		OK, visible, silent;
		OK, visible, silent;
		OK, visible, silent;
		OK, visible, silent
	},
	alertPositionMainScreen
};

resource 'DITL' (128) {
	{
		{110, 326, 130, 404}, Button { enabled, "Install" };
		{110, 238, 130, 314}, Button { enabled, "Cancel" };
		{14, 70, 96, 404}, StaticText { disabled,
			"FunkyMac Base Data Installer\r\r"
			"Extract Data/ (Weeks 1-6) and Mods/ into the current folder next to this installer?" }
	}
};

/* 129: Done */
resource 'ALRT' (129) {
	{0, 0, 138, 420}, 129,
	{
		OK, visible, sound1;
		OK, visible, sound1;
		OK, visible, sound1;
		OK, visible, sound1
	},
	alertPositionMainScreen
};

resource 'DITL' (129) {
	{
		{102, 336, 122, 404}, Button { enabled, "OK" };
		{14, 70, 90, 404}, StaticText { disabled, "^0" }
	}
};

/* 130: Error */
resource 'ALRT' (130) {
	{0, 0, 138, 420}, 130,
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
		{102, 336, 122, 404}, Button { enabled, "Quit" };
		{14, 70, 90, 404}, StaticText { disabled, "^0" }
	}
};
