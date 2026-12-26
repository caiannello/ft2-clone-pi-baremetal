//
// sdl_circle.cpp - the subset of the SDL2 API used by ft2-clone, implemented on Circle
//
// ft2-clone is compiled unchanged against the real SDL2 headers (from vs2026_project);
// this file provides the functions behind them:
//
//  - video:   one fixed "window"; the 632x400 ARGB8888 texture is copied into a 640x400x32
//             frame buffer (image centered), which the GPU stretches to the HDMI mode, keeping
//             the aspect ratio; or scales by an integer factor with black borders (cmdline.txt: ft2scale=N)
//  - input:   USB keyboard (raw HID reports -> SDL scancodes, US keymap, key repeat, text input)
//             and USB mouse (relative motion -> absolute position), with plug-and-play
//  - timing:  1 MHz system timer; sleeping yields to Circle's cooperative scheduler
//  - threads: SDL threads are Circle tasks (cooperative; they run while other tasks sleep)
//  - audio:   in sdl_audio.cpp
//
#include "platform.h"
#include <circle/bcmpropertytags.h>
#include <circle/koptions.h>
#include <circle/macros.h>
#include <circle/devicenameservice.h>
#include <circle/logger.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <circle/input/mouse.h>
#include <circle/input/mousebehaviour.h>
#include <circle/usb/usbkeyboard.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/util.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../compat/sdl_circle_config.h"
#include <SDL2/SDL.h>

static const char From[] = "sdl";

// ---------------------------------------------------------------------------------------------
// opaque SDL types

struct SDL_Window   { int nDummy; };
struct SDL_Renderer { int nDummy; };
struct SDL_Texture  { int nWidth, nHeight; };
struct SDL_Cursor   { int nDummy; };

struct SDL_Thread
{
	int nStatus;
	volatile bool bDone;
	bool bDetached;
};

// ---------------------------------------------------------------------------------------------
// state

static const unsigned FB_WIDTH  = 640;
static const unsigned FB_HEIGHT = 400;

static CUSBHCIDevice *s_pUSBHCI = nullptr;

static u32 *s_pFB = nullptr;		// frame buffer base
static unsigned s_nFBPitch = 0;		// in pixels
static SDL_Window s_Window;
static SDL_Renderer s_Renderer;
static SDL_Texture s_Texture = { 632, 400 };
static bool s_bFullscreen = false;

static char s_Error[256] = "";
static char *s_pClipboard = nullptr;
static bool s_bTextInput = false;

// event queue: written from USB interrupt handlers, read by ft2's main loop
static const unsigned EVENT_QUEUE_SIZE = 256;
static SDL_Event s_EventQueue[EVENT_QUEUE_SIZE];
static volatile unsigned s_nEventIn = 0, s_nEventOut = 0;

// Several keyboards and mice can be used at once (also needed for keyboards that present more
// than one keyboard interface, or a keyboard and a mouse, as many wireless ones do).
static const unsigned MAX_KEYBOARDS = 4;
static const unsigned MAX_MICE      = 4;

// mouse
struct TMouse
{
	CMouseDevice *pDevice;
	unsigned nDeviceIndex;		// n of "mouse<n>"
	unsigned nButtons;		// SDL button mask
};
static TMouse s_Mice[MAX_MICE];
static volatile int s_nMouseX = 316, s_nMouseY = 200;
static volatile unsigned s_nMouseButtons = 0;	// SDL button mask, all mice

// keyboard
struct TKeyboard
{
	CUSBKeyboardDevice *pDevice;
	unsigned nDeviceIndex;		// n of "ukbd<n>"
	unsigned char ucModifiers;
	unsigned char PrevKeys[6];
	volatile unsigned nReports;
	unsigned nLoggedReports;
};
static TKeyboard s_Keyboards[MAX_KEYBOARDS];
static volatile unsigned char s_ucModifiers = 0;	// all keyboards
static volatile bool s_bCapsLock = false;
static volatile SDL_Scancode s_RepeatKey = SDL_SCANCODE_UNKNOWN;
static volatile u64 s_nRepeatTime = 0;		// clock ticks (us) of the next repeat

static const unsigned KEY_REPEAT_DELAY_US    = 500000;
static const unsigned KEY_REPEAT_INTERVAL_US = 33000;

// ---------------------------------------------------------------------------------------------
// helpers

static void SetError (const char *pMsg)
{
	strncpy (s_Error, pMsg, sizeof s_Error - 1);
	s_Error[sizeof s_Error - 1] = '\0';
}

void PlatformSetError (const char *pMsg)
{
	SetError (pMsg);
}

static void QueueEvent (const SDL_Event &rEvent)	// may be called from IRQ context
{
	EnterCritical (IRQ_LEVEL);

	unsigned nNext = (s_nEventIn + 1) % EVENT_QUEUE_SIZE;
	if (nNext != s_nEventOut)	// drop the event if the queue is full
	{
		s_EventQueue[s_nEventIn] = rEvent;
		s_nEventIn = nNext;
	}

	LeaveCritical ();
}

static u32 GetTimestamp (void)
{
	return (u32) (CTimer::GetClockTicks64 () / 1000);
}

// ---------------------------------------------------------------------------------------------
// frame buffer
//
// Allocated with the firmware's property tags directly (instead of Circle's CBcmFrameBuffer),
// because it also needs the overscan tag: the 640x400 frame buffer is scaled by the GPU to
// fill the display minus the overscan borders. Borders chosen so that the scaled image is an
// exact integer multiple (e.g. 1280x800 centered on a 1920x1080 display) keep all pixels the
// same size with nearest-neighbour scaling (config.txt: scaling_kernel=8).

#define PROPTAG_SET_OVERSCAN	0x0004800A

struct TPropertyTagOverscan
{
	TPropertyTag	Tag;
	u32		nTop;
	u32		nBottom;
	u32		nLeft;
	u32		nRight;
}
PACKED;

struct TFrameBufferTags
{
	TPropertyTagDisplayDimensions	SetPhysWidthHeight;
	TPropertyTagDisplayDimensions	SetVirtWidthHeight;
	TPropertyTagSimple		SetDepth;
	TPropertyTagVirtualOffset	SetVirtOffset;
	TPropertyTagOverscan		SetOverscan;
	TPropertyTagAllocateBuffer	AllocateBuffer;
	TPropertyTagSimple		GetPitch;
}
PACKED;

static TPropertyTag MakeTag (u32 nTagId, u32 nValueBufSize, u32 nRequestLength)
{
	TPropertyTag Tag;
	Tag.nTagId = nTagId;
	Tag.nValueBufSize = nValueBufSize;
	Tag.nValueLength = nRequestLength;
	return Tag;
}

static bool AllocateFrameBuffer (void)
{
	CBcmPropertyTags Tags;
	CLogger *pLogger = CLogger::Get ();

	// Before a frame buffer is allocated, the firmware reports the display's resolution here
	// (the HDMI mode; unless config.txt sets framebuffer_width/height).
	unsigned nDisplayWidth = 0, nDisplayHeight = 0;
	TPropertyTagDisplayDimensions Dimensions;
	if (Tags.GetTag (PROPTAG_GET_DISPLAY_DIMENSIONS, &Dimensions, sizeof Dimensions))
	{
		nDisplayWidth = Dimensions.nWidth;
		nDisplayHeight = Dimensions.nHeight;
	}

	// cmdline.txt options:
	//   ft2margin=P  keep P percent of the display's width and height free at each edge, for
	//                monitors that crop the picture (TV-style overscan). Default 0, at most 20.
	//   ft2scale=N   integer scale factor (clamped to the largest that fits). Default 0: the
	//                GPU stretches the image to fill the display, keeping its aspect ratio
	//                (nearest neighbour with scaling_kernel=8 in config.txt).
	// The image is placed by setting the borders ("overscan") around it, in display pixels.
	unsigned nMargin = CKernelOptions::Get ()->GetAppOptionDecimal ("ft2margin", 0);
	if (nMargin > 20)
	{
		nMargin = 20;
	}

	unsigned nScale = CKernelOptions::Get ()->GetAppOptionDecimal ("ft2scale", 0);

	unsigned nTop = 0, nBottom = 0, nLeft = 0, nRight = 0;
	unsigned nImageWidth = 0, nImageHeight = 0;
	if (nDisplayWidth >= FB_WIDTH && nDisplayHeight >= FB_HEIGHT)
	{
		const unsigned nAvailWidth = nDisplayWidth - 2 * (nDisplayWidth * nMargin / 100);
		const unsigned nAvailHeight = nDisplayHeight - 2 * (nDisplayHeight * nMargin / 100);

		unsigned nMaxScale = nAvailWidth / FB_WIDTH;
		if (nAvailHeight / FB_HEIGHT < nMaxScale)
		{
			nMaxScale = nAvailHeight / FB_HEIGHT;
		}
		if (nScale > nMaxScale)
		{
			nScale = nMaxScale;
		}

		if (nScale > 0)
		{
			nImageWidth = FB_WIDTH * nScale;
			nImageHeight = FB_HEIGHT * nScale;
		}
		else if (nAvailWidth * FB_HEIGHT > nAvailHeight * FB_WIDTH)	// display wider than 16:10
		{
			nImageHeight = nAvailHeight;
			nImageWidth = nAvailHeight * FB_WIDTH / FB_HEIGHT;
		}
		else
		{
			nImageWidth = nAvailWidth;
			nImageHeight = nAvailWidth * FB_HEIGHT / FB_WIDTH;
		}

		nLeft = (nDisplayWidth - nImageWidth) / 2;
		nRight = nDisplayWidth - nImageWidth - nLeft;
		nTop = (nDisplayHeight - nImageHeight) / 2;
		nBottom = nDisplayHeight - nImageHeight - nTop;
	}
	else
	{
		nScale = 0;	// unknown or tiny display: let the GPU stretch the image
	}

	TFrameBufferTags FB;
	memset (&FB, 0, sizeof FB);
	FB.SetPhysWidthHeight.Tag = MakeTag (PROPTAG_SET_PHYS_WIDTH_HEIGHT, 8, 8);
	FB.SetPhysWidthHeight.nWidth = FB_WIDTH;
	FB.SetPhysWidthHeight.nHeight = FB_HEIGHT;
	FB.SetVirtWidthHeight.Tag = MakeTag (PROPTAG_SET_VIRT_WIDTH_HEIGHT, 8, 8);
	FB.SetVirtWidthHeight.nWidth = FB_WIDTH;
	FB.SetVirtWidthHeight.nHeight = FB_HEIGHT;
	FB.SetDepth.Tag = MakeTag (PROPTAG_SET_DEPTH, 4, 4);
	FB.SetDepth.nValue = 32;
	FB.SetVirtOffset.Tag = MakeTag (PROPTAG_SET_VIRTUAL_OFFSET, 8, 8);
	FB.SetOverscan.Tag = MakeTag (PROPTAG_SET_OVERSCAN, 16, 16);
	FB.SetOverscan.nTop = nTop;
	FB.SetOverscan.nBottom = nBottom;
	FB.SetOverscan.nLeft = nLeft;
	FB.SetOverscan.nRight = nRight;
	FB.AllocateBuffer.Tag = MakeTag (PROPTAG_ALLOCATE_BUFFER, 8, 4);
	FB.GetPitch.Tag = MakeTag (PROPTAG_GET_PITCH, 4, 0);

	if (   !Tags.GetTags (&FB, sizeof FB)
	    || FB.AllocateBuffer.nBufferBaseAddress == 0
	    || FB.GetPitch.nValue == 0)
	{
		return false;
	}

	s_pFB = (u32 *) (uintptr) (FB.AllocateBuffer.nBufferBaseAddress & 0x3FFFFFFF);
	s_nFBPitch = FB.GetPitch.nValue / sizeof (u32);

	for (unsigned y = 0; y < FB_HEIGHT; y++)
	{
		memset (s_pFB + y * s_nFBPitch, 0, FB_WIDTH * sizeof (u32));
	}

	pLogger->Write (From, LogNotice, "Display %ux%u, margin %u%%, scale %u%s, image %ux%u",
			nDisplayWidth, nDisplayHeight, nMargin, nScale, nScale == 0 ? " (stretched)" : "",
			nImageWidth, nImageHeight);
	pLogger->Write (From, LogNotice, "Frame buffer %ux%u, pitch %u, overscan T%u B%u L%u R%u",
			FB.SetPhysWidthHeight.nWidth, FB.SetPhysWidthHeight.nHeight, s_nFBPitch,
			FB.SetOverscan.nTop, FB.SetOverscan.nBottom, FB.SetOverscan.nLeft, FB.SetOverscan.nRight);

	return true;
}

// ---------------------------------------------------------------------------------------------
// keyboard (US layout)

static SDL_Keycode ScancodeToKeycode (SDL_Scancode Scancode)
{
	if (Scancode >= SDL_SCANCODE_A && Scancode <= SDL_SCANCODE_Z)
	{
		return 'a' + (Scancode - SDL_SCANCODE_A);
	}

	if (Scancode >= SDL_SCANCODE_1 && Scancode <= SDL_SCANCODE_9)
	{
		return '1' + (Scancode - SDL_SCANCODE_1);
	}

	switch (Scancode)
	{
	case SDL_SCANCODE_0:		return '0';
	case SDL_SCANCODE_RETURN:	return SDLK_RETURN;
	case SDL_SCANCODE_ESCAPE:	return SDLK_ESCAPE;
	case SDL_SCANCODE_BACKSPACE:	return SDLK_BACKSPACE;
	case SDL_SCANCODE_TAB:		return SDLK_TAB;
	case SDL_SCANCODE_SPACE:	return SDLK_SPACE;
	case SDL_SCANCODE_MINUS:	return SDLK_MINUS;
	case SDL_SCANCODE_EQUALS:	return SDLK_EQUALS;
	case SDL_SCANCODE_LEFTBRACKET:	return SDLK_LEFTBRACKET;
	case SDL_SCANCODE_RIGHTBRACKET:	return SDLK_RIGHTBRACKET;
	case SDL_SCANCODE_BACKSLASH:	return SDLK_BACKSLASH;
	case SDL_SCANCODE_NONUSHASH:	return SDLK_HASH;
	case SDL_SCANCODE_SEMICOLON:	return SDLK_SEMICOLON;
	case SDL_SCANCODE_APOSTROPHE:	return SDLK_QUOTE;
	case SDL_SCANCODE_GRAVE:	return SDLK_BACKQUOTE;
	case SDL_SCANCODE_COMMA:	return SDLK_COMMA;
	case SDL_SCANCODE_PERIOD:	return SDLK_PERIOD;
	case SDL_SCANCODE_SLASH:	return SDLK_SLASH;
	case SDL_SCANCODE_DELETE:	return SDLK_DELETE;
	case SDL_SCANCODE_NONUSBACKSLASH: return SDLK_LESS;
	default:			return SDL_SCANCODE_TO_KEYCODE (Scancode);
	}
}

static char KeycodeToText (SDL_Keycode Key, bool bShift, bool bCapsLock)	// 0: no text
{
	if (Key >= 'a' && Key <= 'z')
	{
		return (bShift != bCapsLock) ? (char) (Key - 'a' + 'A') : (char) Key;
	}

	if (!bShift)
	{
		return (Key >= ' ' && Key < 0x7F) ? (char) Key : 0;
	}

	static const char Unshifted[] = "1234567890-=[]\\;'`,./#<";
	static const char Shifted[]   = "!@#$%^&*()_+{}|:\"~<>?~>";
	const char *p = (Key > 0 && Key < 0x7F) ? strchr (Unshifted, (char) Key) : nullptr;
	if (p != nullptr)
	{
		return Shifted[p - Unshifted];
	}

	return (Key == ' ') ? ' ' : 0;
}

static Uint16 GetModState (void)
{
	unsigned char m = s_ucModifiers;	// USB HID: LCtrl, LShift, LAlt, LGUI, RCtrl, RShift, RAlt, RGUI
	Uint16 Mod = KMOD_NONE;
	if (m & 0x01) Mod |= KMOD_LCTRL;
	if (m & 0x02) Mod |= KMOD_LSHIFT;
	if (m & 0x04) Mod |= KMOD_LALT;
	if (m & 0x08) Mod |= KMOD_LGUI;
	if (m & 0x10) Mod |= KMOD_RCTRL;
	if (m & 0x20) Mod |= KMOD_RSHIFT;
	if (m & 0x40) Mod |= KMOD_RALT;
	if (m & 0x80) Mod |= KMOD_RGUI;
	if (s_bCapsLock) Mod |= KMOD_CAPS;
	return Mod;
}

static void QueueKeyEvent (SDL_Scancode Scancode, bool bDown, bool bRepeat)
{
	SDL_Event Event;
	memset (&Event, 0, sizeof Event);
	Event.type = bDown ? SDL_KEYDOWN : SDL_KEYUP;
	Event.key.timestamp = GetTimestamp ();
	Event.key.windowID = 1;
	Event.key.state = bDown ? SDL_PRESSED : SDL_RELEASED;
	Event.key.repeat = bRepeat ? 1 : 0;
	Event.key.keysym.scancode = Scancode;
	Event.key.keysym.sym = ScancodeToKeycode (Scancode);
	Event.key.keysym.mod = GetModState ();
	QueueEvent (Event);

	// text input (ASCII is the same in CP850, which ft2 expects here; see compat/iconv_passthrough.c)
	const unsigned char m = s_ucModifiers;
	if (bDown && s_bTextInput && !(m & (0x01 | 0x04 | 0x10 | 0x40)))	// no text with Ctrl/Alt held
	{
		char c = KeycodeToText (Event.key.keysym.sym, (m & (0x02 | 0x20)) != 0, s_bCapsLock);
		if (c != 0)
		{
			SDL_Event Text;
			memset (&Text, 0, sizeof Text);
			Text.type = SDL_TEXTINPUT;
			Text.text.timestamp = Event.key.timestamp;
			Text.text.windowID = 1;
			Text.text.text[0] = c;
			QueueEvent (Text);
		}
	}
}

static void UpdateModifiers (void)
{
	unsigned char ucModifiers = 0;
	for (unsigned i = 0; i < MAX_KEYBOARDS; i++)
	{
		if (s_Keyboards[i].pDevice != nullptr)
		{
			ucModifiers |= s_Keyboards[i].ucModifiers;
		}
	}

	s_ucModifiers = ucModifiers;
}

static void KeyStatusHandlerRaw (unsigned char ucModifiers, const unsigned char RawKeys[6], void *pArg)	// IRQ context
{
	TKeyboard *pKeyboard = (TKeyboard *) pArg;
	pKeyboard->nReports++;

	// modifier keys are reported as bits; SDL has scancodes 224..231 for them, in the same order
	unsigned char ucChanged = ucModifiers ^ pKeyboard->ucModifiers;
	pKeyboard->ucModifiers = ucModifiers;
	UpdateModifiers ();
	for (unsigned i = 0; i < 8; i++)
	{
		if (ucChanged & (1 << i))
		{
			QueueKeyEvent ((SDL_Scancode) (SDL_SCANCODE_LCTRL + i), (ucModifiers & (1 << i)) != 0, false);
		}
	}

	unsigned char *pPrevKeys = pKeyboard->PrevKeys;

	// released keys
	for (unsigned i = 0; i < 6; i++)
	{
		unsigned char k = pPrevKeys[i];
		if (k > 3 && memchr (RawKeys, k, 6) == nullptr)
		{
			QueueKeyEvent ((SDL_Scancode) k, false, false);
			if (s_RepeatKey == (SDL_Scancode) k)
			{
				s_RepeatKey = SDL_SCANCODE_UNKNOWN;
			}
		}
	}

	// pressed keys (USB HID usage IDs are SDL scancodes; 1..3 are error codes)
	for (unsigned i = 0; i < 6; i++)
	{
		unsigned char k = RawKeys[i];
		if (k > 3 && memchr (pPrevKeys, k, 6) == nullptr)
		{
			if (k == SDL_SCANCODE_CAPSLOCK)
			{
				s_bCapsLock = !s_bCapsLock;
			}

			QueueKeyEvent ((SDL_Scancode) k, true, false);

			s_RepeatKey = (SDL_Scancode) k;
			s_nRepeatTime = CTimer::GetClockTicks64 () + KEY_REPEAT_DELAY_US;
		}
	}

	memcpy (pPrevKeys, RawKeys, 6);
}

static void UpdateKeyRepeat (void)	// task context
{
	EnterCritical (IRQ_LEVEL);

	SDL_Scancode Key = s_RepeatKey;
	u64 nNow = CTimer::GetClockTicks64 ();
	if (   Key != SDL_SCANCODE_UNKNOWN
	    && Key != SDL_SCANCODE_CAPSLOCK
	    && nNow >= s_nRepeatTime)
	{
		QueueKeyEvent (Key, true, true);

		s_nRepeatTime += KEY_REPEAT_INTERVAL_US;
		if (nNow > s_nRepeatTime + 4 * KEY_REPEAT_INTERVAL_US)	// we were not polled for a while
		{
			s_nRepeatTime = nNow + KEY_REPEAT_INTERVAL_US;
		}
	}

	LeaveCritical ();
}

static void KeyboardRemovedHandler (CDevice *pDevice, void *pContext)
{
	TKeyboard *pKeyboard = (TKeyboard *) pContext;
	pKeyboard->pDevice = nullptr;
	s_RepeatKey = SDL_SCANCODE_UNKNOWN;
	UpdateModifiers ();
}

// ---------------------------------------------------------------------------------------------
// mouse

static void MouseStatusHandler (unsigned nButtons, int nDisplacementX, int nDisplacementY, int nWheelMove,
				void *pArg)	// IRQ context
{
	TMouse *pMouse = (TMouse *) pArg;

	int x = s_nMouseX + nDisplacementX;
	int y = s_nMouseY + nDisplacementY;
	if (x < 0) x = 0;
	if (y < 0) y = 0;
	if (x >= s_Texture.nWidth)  x = s_Texture.nWidth - 1;
	if (y >= s_Texture.nHeight) y = s_Texture.nHeight - 1;
	s_nMouseX = x;
	s_nMouseY = y;

	unsigned nSDLButtons = 0;
	if (nButtons & MOUSE_BUTTON_LEFT)   nSDLButtons |= SDL_BUTTON_LMASK;
	if (nButtons & MOUSE_BUTTON_MIDDLE) nSDLButtons |= SDL_BUTTON_MMASK;
	if (nButtons & MOUSE_BUTTON_RIGHT)  nSDLButtons |= SDL_BUTTON_RMASK;

	unsigned nChanged = nSDLButtons ^ pMouse->nButtons;
	pMouse->nButtons = nSDLButtons;

	unsigned nAllButtons = 0;
	for (unsigned i = 0; i < MAX_MICE; i++)
	{
		if (s_Mice[i].pDevice != nullptr)
		{
			nAllButtons |= s_Mice[i].nButtons;
		}
	}
	s_nMouseButtons = nAllButtons;

	for (unsigned nButton = SDL_BUTTON_LEFT; nButton <= SDL_BUTTON_RIGHT; nButton++)
	{
		if (nChanged & SDL_BUTTON (nButton))
		{
			bool bDown = (nSDLButtons & SDL_BUTTON (nButton)) != 0;

			SDL_Event Event;
			memset (&Event, 0, sizeof Event);
			Event.type = bDown ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
			Event.button.timestamp = GetTimestamp ();
			Event.button.windowID = 1;
			Event.button.button = (Uint8) nButton;
			Event.button.state = bDown ? SDL_PRESSED : SDL_RELEASED;
			Event.button.clicks = 1;
			Event.button.x = x;
			Event.button.y = y;
			QueueEvent (Event);
		}
	}

	if (nWheelMove != 0)
	{
		SDL_Event Event;
		memset (&Event, 0, sizeof Event);
		Event.type = SDL_MOUSEWHEEL;
		Event.wheel.timestamp = GetTimestamp ();
		Event.wheel.windowID = 1;
		Event.wheel.y = nWheelMove;
		Event.wheel.preciseY = (float) nWheelMove;
		Event.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
		Event.wheel.mouseX = x;
		Event.wheel.mouseY = y;
		QueueEvent (Event);
	}
}

static void MouseRemovedHandler (CDevice *pDevice, void *pContext)
{
	TMouse *pMouse = (TMouse *) pContext;
	pMouse->pDevice = nullptr;
	pMouse->nButtons = 0;
}

// ---------------------------------------------------------------------------------------------
// platform interface (called by the kernel)

void PlatformInit (CUSBHCIDevice *pUSBHCI)
{
	s_pUSBHCI = pUSBHCI;
	PlatformPoll ();
}

void PlatformPoll (void)
{
	if (s_pUSBHCI != nullptr)
	{
		s_pUSBHCI->UpdatePlugAndPlay ();
	}

	CDeviceNameService *pNames = CDeviceNameService::Get ();

	// attach new keyboards ("ukbd1", "ukbd2", ...)
	for (unsigned nIndex = 1; nIndex <= MAX_KEYBOARDS + 4; nIndex++)
	{
		CUSBKeyboardDevice *pDevice = (CUSBKeyboardDevice *) pNames->GetDevice ("ukbd", nIndex, FALSE);
		if (pDevice == nullptr)
		{
			continue;
		}

		TKeyboard *pFree = nullptr;
		boolean bKnown = FALSE;
		for (unsigned i = 0; i < MAX_KEYBOARDS; i++)
		{
			if (s_Keyboards[i].pDevice == pDevice)
			{
				bKnown = TRUE;
			}
			else if (s_Keyboards[i].pDevice == nullptr && pFree == nullptr)
			{
				pFree = &s_Keyboards[i];
			}
		}

		if (bKnown || pFree == nullptr)
		{
			continue;
		}

		EnterCritical (IRQ_LEVEL);
		memset (pFree, 0, sizeof *pFree);
		pFree->pDevice = pDevice;
		pFree->nDeviceIndex = nIndex;
		LeaveCritical ();

		pDevice->RegisterRemovedHandler (KeyboardRemovedHandler, pFree);
		pDevice->RegisterKeyStatusHandlerRaw (KeyStatusHandlerRaw, FALSE, pFree);
		CLogger::Get ()->Write (From, LogNotice, "USB keyboard attached (ukbd%u)", nIndex);
	}

	// report once per keyboard that its key reports arrive (helps with unusual keyboards)
	for (unsigned i = 0; i < MAX_KEYBOARDS; i++)
	{
		TKeyboard *pKeyboard = &s_Keyboards[i];
		if (   pKeyboard->pDevice != nullptr
		    && pKeyboard->nReports != 0
		    && pKeyboard->nLoggedReports == 0)
		{
			pKeyboard->nLoggedReports = pKeyboard->nReports;
			CLogger::Get ()->Write (From, LogNotice, "Key reports are arriving from ukbd%u",
						pKeyboard->nDeviceIndex);
		}
	}

	// attach new mice ("mouse1", "mouse2", ...)
	for (unsigned nIndex = 1; nIndex <= MAX_MICE + 4; nIndex++)
	{
		CMouseDevice *pDevice = (CMouseDevice *) pNames->GetDevice ("mouse", nIndex, FALSE);
		if (pDevice == nullptr)
		{
			continue;
		}

		TMouse *pFree = nullptr;
		boolean bKnown = FALSE;
		for (unsigned i = 0; i < MAX_MICE; i++)
		{
			if (s_Mice[i].pDevice == pDevice)
			{
				bKnown = TRUE;
			}
			else if (s_Mice[i].pDevice == nullptr && pFree == nullptr)
			{
				pFree = &s_Mice[i];
			}
		}

		if (bKnown || pFree == nullptr)
		{
			continue;
		}

		EnterCritical (IRQ_LEVEL);
		memset (pFree, 0, sizeof *pFree);
		pFree->pDevice = pDevice;
		pFree->nDeviceIndex = nIndex;
		LeaveCritical ();

		pDevice->RegisterRemovedHandler (MouseRemovedHandler, pFree);
		pDevice->RegisterStatusHandler (MouseStatusHandler, pFree);
		CLogger::Get ()->Write (From, LogNotice, "USB mouse attached (mouse%u)", nIndex);
	}
}

// ---------------------------------------------------------------------------------------------
// threads

class CSDLThreadTask : public CTask
{
public:
	static const unsigned STACK_SIZE = 256 * 1024;

	CSDLThreadTask (SDL_Thread *pHandle, SDL_ThreadFunction pFunc, void *pData)
	:	CTask (STACK_SIZE),
		m_pHandle (pHandle),
		m_pFunc (pFunc),
		m_pData (pData)
	{
	}

	void Run (void) override
	{
		int nStatus = (*m_pFunc) (m_pData);

		// the task object is deleted by the scheduler after this; the handle lives on
		m_pHandle->nStatus = nStatus;
		m_pHandle->bDone = true;
		if (m_pHandle->bDetached)
		{
			delete m_pHandle;
		}
	}

private:
	SDL_Thread *m_pHandle;
	SDL_ThreadFunction m_pFunc;
	void *m_pData;
};

extern "C" {

SDL_Thread *SDL_CreateThread (SDL_ThreadFunction fn, const char *name, void *data)
{
	SDL_Thread *pHandle = new SDL_Thread;
	pHandle->nStatus = 0;
	pHandle->bDone = false;
	pHandle->bDetached = false;

	CTask *pTask = new CSDLThreadTask (pHandle, fn, data);	// starts running at the next yield
	pTask->SetName (name != nullptr ? name : "sdl thread");

	return pHandle;
}

void SDL_DetachThread (SDL_Thread *thread)
{
	if (thread == nullptr)
	{
		return;
	}

	if (thread->bDone)
	{
		delete thread;
	}
	else
	{
		thread->bDetached = true;
	}
}

void SDL_WaitThread (SDL_Thread *thread, int *status)
{
	if (thread == nullptr)
	{
		return;
	}

	while (!thread->bDone)
	{
		CScheduler::Get ()->MsSleep (1);
	}

	if (status != nullptr)
	{
		*status = thread->nStatus;
	}

	delete thread;
}

int SDL_SetThreadPriority (SDL_ThreadPriority priority)
{
	return 0;
}

// ---------------------------------------------------------------------------------------------
// timing

Uint64 SDL_GetPerformanceCounter (void)
{
	return CTimer::GetClockTicks64 ();
}

Uint64 SDL_GetPerformanceFrequency (void)
{
	return CLOCKHZ;
}

Uint32 SDL_GetTicks (void)
{
	return (Uint32) (CTimer::GetClockTicks64 () / 1000);
}

Uint64 SDL_GetTicks64 (void)
{
	return CTimer::GetClockTicks64 () / 1000;
}

void SDL_Delay (Uint32 ms)
{
	if (ms == 0)
	{
		CScheduler::Get ()->Yield ();
	}
	else
	{
		CScheduler::Get ()->MsSleep (ms);
	}
}

// not provided by circle-newlib; must yield so that other tasks can run
int usleep (useconds_t useconds)
{
	if (useconds == 0)
	{
		CScheduler::Get ()->Yield ();
	}
	else
	{
		CScheduler::Get ()->usSleep (useconds);
	}

	return 0;
}

unsigned sleep (unsigned seconds)
{
	CScheduler::Get ()->Sleep (seconds);

	return 0;
}

// ---------------------------------------------------------------------------------------------
// init, errors, hints, misc

int SDL_Init (Uint32 flags)
{
	return 0;
}

void SDL_Quit (void)
{
}

const char *SDL_GetError (void)
{
	return s_Error;
}

SDL_bool SDL_SetHint (const char *name, const char *value)
{
	return SDL_TRUE;
}

void SDL_GetVersion (SDL_version *ver)
{
	SDL_VERSION (ver);
}

int SDL_setenv (const char *name, const char *value, int overwrite)
{
	return setenv (name, value, overwrite);
}

void SDL_free (void *mem)
{
	free (mem);
}

SDL_bool SDL_HasSSE (void)
{
	return SDL_FALSE;
}

SDL_bool SDL_HasSSE2 (void)
{
	return SDL_FALSE;
}

void SDL_EnableScreenSaver (void)
{
}

int SDL_ShowSimpleMessageBox (Uint32 flags, const char *title, const char *message, SDL_Window *window)
{
	CLogger::Get ()->Write (From, LogError, "%s: %s", title != nullptr ? title : "", message != nullptr ? message : "");

	return 0;
}

// ---------------------------------------------------------------------------------------------
// window and display

SDL_Window *SDL_CreateWindow (const char *title, int x, int y, int w, int h, Uint32 flags)
{
	if (s_pFB == nullptr && !AllocateFrameBuffer ())
	{
		SetError ("Cannot initialize the frame buffer");
		return nullptr;
	}

	return &s_Window;
}

void SDL_DestroyWindow (SDL_Window *window)
{
}

void SDL_ShowWindow (SDL_Window *window)
{
}

void SDL_RaiseWindow (SDL_Window *window)
{
}

void SDL_RestoreWindow (SDL_Window *window)
{
}

void SDL_SetWindowTitle (SDL_Window *window, const char *title)
{
}

void SDL_SetWindowSize (SDL_Window *window, int w, int h)
{
}

void SDL_SetWindowPosition (SDL_Window *window, int x, int y)
{
}

void SDL_GetWindowPosition (SDL_Window *window, int *x, int *y)
{
	if (x != nullptr) *x = 0;
	if (y != nullptr) *y = 0;
}

// The "window" always has exactly the size of ft2's screen, so ft2 never scales anything:
// mouse coordinates map 1:1, and the GPU does the scaling to the display.
void SDL_GetWindowSize (SDL_Window *window, int *w, int *h)
{
	if (w != nullptr) *w = s_Texture.nWidth;
	if (h != nullptr) *h = s_Texture.nHeight;
}

void SDL_GL_GetDrawableSize (SDL_Window *window, int *w, int *h)
{
	SDL_GetWindowSize (window, w, h);
}

int SDL_SetWindowFullscreen (SDL_Window *window, Uint32 flags)
{
	s_bFullscreen = (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;

	return 0;
}

Uint32 SDL_GetWindowFlags (SDL_Window *window)
{
	Uint32 nFlags = SDL_WINDOW_SHOWN | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
	if (s_bFullscreen)
	{
		nFlags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
	}

	return nFlags;
}

int SDL_GetWindowDisplayIndex (SDL_Window *window)
{
	return 0;
}

int SDL_GetDesktopDisplayMode (int displayIndex, SDL_DisplayMode *mode)
{
	mode->format = SDL_PIXELFORMAT_ARGB8888;
	mode->w = s_Texture.nWidth;
	mode->h = s_Texture.nHeight;
	mode->refresh_rate = 0;		// unknown: ft2 then paces its frames itself (60 Hz)
	mode->driverdata = nullptr;

	return 0;
}

// ---------------------------------------------------------------------------------------------
// renderer and texture

SDL_Renderer *SDL_CreateRenderer (SDL_Window *window, int index, Uint32 flags)
{
	return &s_Renderer;
}

void SDL_DestroyRenderer (SDL_Renderer *renderer)
{
}

int SDL_SetRenderDrawColor (SDL_Renderer *renderer, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
	return 0;
}

int SDL_SetRenderDrawBlendMode (SDL_Renderer *renderer, SDL_BlendMode blendMode)
{
	return 0;
}

int SDL_RenderClear (SDL_Renderer *renderer)
{
	return 0;
}

int SDL_RenderCopy (SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *srcrect, const SDL_Rect *dstrect)
{
	return 0;	// the pixels were already copied by SDL_UpdateTexture()
}

void SDL_RenderPresent (SDL_Renderer *renderer)
{
}

SDL_Texture *SDL_CreateTexture (SDL_Renderer *renderer, Uint32 format, int access, int w, int h)
{
	if (format != SDL_PIXELFORMAT_ARGB8888 || w > (int) FB_WIDTH || h > (int) FB_HEIGHT)
	{
		SetError ("Unsupported texture");
		return nullptr;
	}

	s_Texture.nWidth = w;
	s_Texture.nHeight = h;

	return &s_Texture;
}

void SDL_DestroyTexture (SDL_Texture *texture)
{
}

int SDL_SetTextureBlendMode (SDL_Texture *texture, SDL_BlendMode blendMode)
{
	return 0;
}

int SDL_UpdateTexture (SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch)
{
	if (s_pFB == nullptr || texture == nullptr)
	{
		return -1;
	}

	int x0 = 0, y0 = 0, w = texture->nWidth, h = texture->nHeight;
	if (rect != nullptr)
	{
		x0 = rect->x;
		y0 = rect->y;
		w = rect->w;
		h = rect->h;
	}

	// center the texture in the frame buffer
	const unsigned nOffsetX = (FB_WIDTH - texture->nWidth) / 2;
	const unsigned nOffsetY = (FB_HEIGHT - texture->nHeight) / 2;

	const u8 *pSrcRow = (const u8 *) pixels;
	for (int y = 0; y < h; y++)
	{
		const u32 *pSrc = (const u32 *) pSrcRow;
		u32 *pDst = s_pFB + (nOffsetY + y0 + y) * s_nFBPitch + nOffsetX + x0;

		for (int x = 0; x < w; x++)
		{
			pDst[x] = pSrc[x] | 0xFF000000;	// opaque (ft2's pixels have alpha 0)
		}

		pSrcRow += pitch;
	}

	return 0;
}

// ---------------------------------------------------------------------------------------------
// surfaces and cursors: not supported, so ft2 draws its own (software) mouse pointer

SDL_Surface *SDL_CreateRGBSurface (Uint32 flags, int width, int height, int depth,
				   Uint32 Rmask, Uint32 Gmask, Uint32 Bmask, Uint32 Amask)
{
	SetError ("Surfaces are not supported");
	return nullptr;
}

void SDL_FreeSurface (SDL_Surface *surface)
{
}

int SDL_LockSurface (SDL_Surface *surface)
{
	return -1;
}

void SDL_UnlockSurface (SDL_Surface *surface)
{
}

int SDL_SetColorKey (SDL_Surface *surface, int flag, Uint32 key)
{
	return -1;
}

int SDL_SetSurfaceRLE (SDL_Surface *surface, int flag)
{
	return -1;
}

int SDL_SetSurfaceBlendMode (SDL_Surface *surface, SDL_BlendMode blendMode)
{
	return -1;
}

Uint32 SDL_MapRGB (const SDL_PixelFormat *format, Uint8 r, Uint8 g, Uint8 b)
{
	return 0xFF000000 | ((Uint32) r << 16) | ((Uint32) g << 8) | b;
}

SDL_Cursor *SDL_CreateColorCursor (SDL_Surface *surface, int hot_x, int hot_y)
{
	return nullptr;
}

void SDL_SetCursor (SDL_Cursor *cursor)
{
}

void SDL_FreeCursor (SDL_Cursor *cursor)
{
}

SDL_Cursor *SDL_GetDefaultCursor (void)
{
	return nullptr;
}

int SDL_ShowCursor (int toggle)
{
	return SDL_DISABLE;
}

// ---------------------------------------------------------------------------------------------
// events and input

void SDL_PumpEvents (void)
{
	UpdateKeyRepeat ();
}

int SDL_PollEvent (SDL_Event *event)
{
	UpdateKeyRepeat ();

	EnterCritical (IRQ_LEVEL);

	if (s_nEventOut == s_nEventIn)
	{
		LeaveCritical ();

		return 0;
	}

	if (event != nullptr)
	{
		*event = s_EventQueue[s_nEventOut];
		s_nEventOut = (s_nEventOut + 1) % EVENT_QUEUE_SIZE;
	}

	LeaveCritical ();

	return 1;
}

int SDL_PushEvent (SDL_Event *event)
{
	QueueEvent (*event);

	return 1;
}

Uint8 SDL_EventState (Uint32 type, int state)
{
	return SDL_ENABLE;
}

Uint32 SDL_GetMouseState (int *x, int *y)
{
	if (x != nullptr) *x = s_nMouseX;
	if (y != nullptr) *y = s_nMouseY;

	return s_nMouseButtons;
}

Uint32 SDL_GetGlobalMouseState (int *x, int *y)
{
	return SDL_GetMouseState (x, y);
}

void SDL_WarpMouseInWindow (SDL_Window *window, int x, int y)
{
	s_nMouseX = x;
	s_nMouseY = y;
}

SDL_Keymod SDL_GetModState (void)
{
	return (SDL_Keymod) GetModState ();
}

void SDL_StartTextInput (void)
{
	s_bTextInput = true;
}

void SDL_StopTextInput (void)
{
	s_bTextInput = false;
}

int SDL_SetClipboardText (const char *text)
{
	free (s_pClipboard);
	s_pClipboard = strdup (text != nullptr ? text : "");

	return 0;
}

char *SDL_GetClipboardText (void)
{
	return strdup (s_pClipboard != nullptr ? s_pClipboard : "");
}

SDL_bool SDL_HasClipboardText (void)
{
	return (s_pClipboard != nullptr && s_pClipboard[0] != '\0') ? SDL_TRUE : SDL_FALSE;
}

// audio: see sdl_audio.cpp

} // extern "C"
