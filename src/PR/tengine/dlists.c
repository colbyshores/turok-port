// dlists.c

#include "cppu64.h"
#include "tengine.h"
#include "dlists.h"

// Remember, viewport structures have 2 bits of fraction in them
/*
Vp vp =
{
  SCREEN_WD*2, SCREEN_HT*2, G_MAXZ/2, 0,	// scale
  SCREEN_WD*2, SCREEN_HT*2, G_MAXZ/2, 0,	// translate
};
*/

// this version gives better precision
Vp vp =
{
  SCREEN_WD*2, SCREEN_HT*2, G_MAXZ, 0,		// scale
  SCREEN_WD*2, SCREEN_HT*2, 0,		0,		// translate
};


Lights1 thelight = gdSPDefLights1(0x38,0x38,0x38,	// Ambient
				  							 0xff, 0xff, 0xff, 	// Color
				  							 -42, 30, -36);   	// Normal


// initialize the RSP state:

