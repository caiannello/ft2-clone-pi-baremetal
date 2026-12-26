//
// platform.h - interface between the Circle kernel and the SDL2 shim (sdl_circle.cpp)
//
#ifndef _ft2_circle_platform_h
#define _ft2_circle_platform_h

class CUSBHCIDevice;

// Called once by the kernel before ft2 starts.
void PlatformInit (CUSBHCIDevice *pUSBHCI);

// Called regularly from the kernel's main task: USB plug-and-play, input device attach/detach.
void PlatformPoll (void);

// Sets the text that SDL_GetError() returns (for the parts of the SDL shim in other files)
void PlatformSetError (const char *pMsg);

// Folder on the SD card that holds FT2.CFG and is the initial disk op. folder.
#define FT2_HOME_DIR	"/ft2"

#endif
