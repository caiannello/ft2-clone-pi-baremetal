//
// rtmidi_circle.cpp - the part of RtMidi's C API that ft2-clone uses (MIDI input), on Circle's
//                     USB MIDI driver (class-compliant USB MIDI devices: "umidi1", "umidi2", ...)
//
// Circle calls the packet handler in interrupt context. ft2's MIDI callback edits the pattern
// and plays notes, like on other systems from RtMidi's own thread, so the messages go through
// a queue to a task, which calls ft2's callback.
//
// The ports are the USB MIDI devices present when ft2 asks for them (ft2 does that at start-up).
// A port is named after the device's USB product string.
//
#include <circle/usb/usbmidi.h>
#include <circle/devicenameservice.h>
#include <circle/logger.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/rtmidi/rtmidi_c.h"

static const char From[] = "midi";

static const unsigned MAX_PORTS      = 8;
static const unsigned MAX_DEVICE_NUM = 16;	// "umidi1" .. "umidi16"
static const unsigned QUEUE_SIZE     = 1024;	// power of 2

// ---------------------------------------------------------------------------------------------
// state

struct TPort
{
	CUSBMIDIDevice *pDevice;
	unsigned nDeviceNum;		// n of "umidi<n>"
	char Name[80];
};

static TPort    s_Ports[MAX_PORTS];
static unsigned s_nPorts = 0;

// devices with our packet handler (it can only be registered once per device)
static CUSBMIDIDevice *s_pRegistered[MAX_DEVICE_NUM + 1];

// the open port
static volatile unsigned s_nOpenDeviceNum = 0;		// 0: none
static RtMidiCCallback   s_pCallback = nullptr;
static void             *s_pUserData = nullptr;

// interrupt -> task queue
struct TMessage
{
	u8 Data[3];
	u8 nLength;
};

static TMessage          s_Queue[QUEUE_SIZE];
static volatile unsigned s_nQueueIn = 0, s_nQueueOut = 0;
static volatile unsigned s_nDropped = 0;

static boolean s_bTaskStarted = FALSE;

// ---------------------------------------------------------------------------------------------

static void PacketHandler (unsigned nCable, u8 *pPacket, unsigned nLength,
			   unsigned nDevice, void *pParam)	// interrupt context
{
	if (   nDevice != s_nOpenDeviceNum
	    || nLength == 0
	    || nLength > 3
	    || pPacket[0] < 0x80
	    || pPacket[0] >= 0xF0)	// only channel messages (ft2 ignores the rest)
	{
		return;
	}

	const unsigned nNext = (s_nQueueIn + 1) & (QUEUE_SIZE - 1);
	if (nNext == s_nQueueOut)
	{
		s_nDropped++;

		return;
	}

	TMessage *pMessage = &s_Queue[s_nQueueIn];
	memcpy (pMessage->Data, pPacket, nLength);
	pMessage->nLength = (u8) nLength;

	DataMemBarrier ();
	s_nQueueIn = nNext;
}

static void DeviceRemovedHandler (CDevice *pDevice, void *pContext)
{
	for (unsigned i = 0; i <= MAX_DEVICE_NUM; i++)
	{
		if (s_pRegistered[i] == pDevice)
		{
			s_pRegistered[i] = nullptr;
		}
	}

	for (unsigned i = 0; i < s_nPorts; i++)
	{
		if (s_Ports[i].pDevice == pDevice)
		{
			s_Ports[i].pDevice = nullptr;

			if (s_nOpenDeviceNum == s_Ports[i].nDeviceNum)
			{
				s_nOpenDeviceNum = 0;
			}

			CLogger::Get ()->Write (From, LogNotice, "%s removed", s_Ports[i].Name);
		}
	}
}

class CMIDITask : public CTask
{
public:
	CMIDITask (void)
	:	CTask (32 * 1024)
	{
		SetName ("midi");
	}

	void Run (void) override
	{
		unsigned nReportedDropped = 0;

		while (TRUE)
		{
			while (s_nQueueOut != s_nQueueIn)
			{
				TMessage Message = s_Queue[s_nQueueOut];
				DataMemBarrier ();
				s_nQueueOut = (s_nQueueOut + 1) & (QUEUE_SIZE - 1);

				RtMidiCCallback pCallback = s_pCallback;
				if (pCallback != nullptr)
				{
					(*pCallback) (0.0, Message.Data, Message.nLength, s_pUserData);
				}
			}

			if (s_nDropped != nReportedDropped)
			{
				nReportedDropped = s_nDropped;
				CLogger::Get ()->Write (From, LogWarning, "MIDI messages dropped");
			}

			CScheduler::Get ()->MsSleep (1);
		}
	}
};

static void ScanPorts (void)
{
	CDeviceNameService *pNames = CDeviceNameService::Get ();

	s_nPorts = 0;
	for (unsigned nNum = 1; nNum <= MAX_DEVICE_NUM && s_nPorts < MAX_PORTS; nNum++)
	{
		CUSBMIDIDevice *pDevice = (CUSBMIDIDevice *) pNames->GetDevice ("umidi", nNum, FALSE);
		if (pDevice == nullptr)
		{
			continue;
		}

		TPort *pPort = &s_Ports[s_nPorts];
		pPort->pDevice = pDevice;
		pPort->nDeviceNum = nNum;

		const char *pProduct = pDevice->GetProperty (CDevice::PropertyProduct);
		if (pProduct == nullptr || *pProduct == '\0')
		{
			pProduct = "USB MIDI device";
		}

		// make names unique: "Keyboard", "Keyboard (2)", ...
		unsigned nSame = 1;
		for (unsigned i = 0; i < s_nPorts; i++)
		{
			if (strncmp (s_Ports[i].Name, pProduct, strlen (pProduct)) == 0)
			{
				nSame++;
			}
		}

		if (nSame == 1)
		{
			snprintf (pPort->Name, sizeof pPort->Name, "%s", pProduct);
		}
		else
		{
			snprintf (pPort->Name, sizeof pPort->Name, "%s (%u)", pProduct, nSame);
		}

		s_nPorts++;
	}
}

static void SetError (RtMidiPtr device, const char *pMsg)
{
	device->ok = false;
	device->msg = (char *) pMsg;
}

static void SetOK (RtMidiPtr device)
{
	device->ok = true;
	device->msg = nullptr;
}

// ---------------------------------------------------------------------------------------------
// RtMidi C API

extern "C" {

RtMidiInPtr rtmidi_in_create_default (void)
{
	RtMidiInPtr device = (RtMidiInPtr) calloc (1, sizeof (struct RtMidiWrapper));
	if (device == nullptr)
	{
		return nullptr;
	}

	if (!s_bTaskStarted)
	{
		s_bTaskStarted = TRUE;
		new CMIDITask;
	}

	SetOK (device);

	return device;
}

void rtmidi_in_free (RtMidiInPtr device)
{
	if (device == nullptr)
	{
		return;
	}

	rtmidi_in_cancel_callback (device);
	rtmidi_close_port (device);
	free (device);
}

unsigned int rtmidi_get_port_count (RtMidiPtr device)
{
	ScanPorts ();
	SetOK (device);

	return s_nPorts;
}

int rtmidi_get_port_name (RtMidiPtr device, unsigned int portNumber, char *bufOut, int *bufLen)
{
	if (bufLen == nullptr)
	{
		SetError (device, "Invalid parameter");

		return -1;
	}

	if (portNumber >= s_nPorts)
	{
		SetError (device, "Invalid MIDI port");

		return -1;
	}

	SetOK (device);

	const char *pName = s_Ports[portNumber].Name;
	if (bufOut == nullptr)
	{
		*bufLen = (int) strlen (pName) + 1;

		return 0;
	}

	return snprintf (bufOut, (size_t) *bufLen, "%s", pName);
}

void rtmidi_open_port (RtMidiPtr device, unsigned int portNumber, const char *portName)
{
	if (   portNumber >= s_nPorts
	    || s_Ports[portNumber].pDevice == nullptr)
	{
		SetError (device, "Invalid MIDI port");

		return;
	}

	TPort *pPort = &s_Ports[portNumber];

	if (s_pRegistered[pPort->nDeviceNum] != pPort->pDevice)
	{
		s_pRegistered[pPort->nDeviceNum] = pPort->pDevice;
		pPort->pDevice->RegisterPacketHandler (PacketHandler, nullptr);
		pPort->pDevice->RegisterRemovedHandler (DeviceRemovedHandler);
	}

	EnterCritical (IRQ_LEVEL);
	s_nQueueIn = s_nQueueOut = 0;
	s_nOpenDeviceNum = pPort->nDeviceNum;
	LeaveCritical ();

	CLogger::Get ()->Write (From, LogNotice, "MIDI input: %s (umidi%u)", pPort->Name,
				pPort->nDeviceNum);

	SetOK (device);
}

void rtmidi_close_port (RtMidiPtr device)
{
	s_nOpenDeviceNum = 0;
	SetOK (device);
}

void rtmidi_in_set_callback (RtMidiInPtr device, RtMidiCCallback callback, void *userData)
{
	EnterCritical (IRQ_LEVEL);
	s_pUserData = userData;
	s_pCallback = callback;
	LeaveCritical ();

	SetOK (device);
}

void rtmidi_in_cancel_callback (RtMidiInPtr device)
{
	s_pCallback = nullptr;
	SetOK (device);
}

void rtmidi_in_ignore_types (RtMidiInPtr device, bool midiSysex, bool midiTime, bool midiSense)
{
	// only channel messages are passed on anyway
	SetOK (device);
}

} // extern "C"
