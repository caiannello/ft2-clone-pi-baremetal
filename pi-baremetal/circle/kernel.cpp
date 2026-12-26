//
// kernel.cpp - system setup for the bare-metal Raspberry Pi build of ft2-clone
//
// Brings up the serial log, interrupts, timer, SD card (FatFs + newlib stdio) and USB,
// then runs ft2-clone's original main() in its own task with a large stack.
//
#include "kernel.h"
#include "platform.h"
#include <circle/sched/task.h>
#include <circle_glue.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>

#define FT2_TASK_STACK_SIZE	(1024 * 1024)

// A copy of the log on the SD card, for when no serial cable is attached
#define LOG_FILE		FT2_HOME_DIR "/ft2-pi.log"

static const char FromKernel[] = "kernel";

extern "C" int ft2_main (int argc, char *argv[]);	// ft2-clone's main(), renamed at compile time

// Kept outside the task object: the scheduler deletes a task as soon as it has terminated.
static volatile boolean s_bFT2Done = FALSE;
static int s_nFT2ExitCode = 0;

class CFT2Task : public CTask
{
public:
	CFT2Task (void)
	:	CTask (FT2_TASK_STACK_SIZE)
	{
		SetName ("ft2");
	}

	void Run (void) override
	{
		static char Arg0[] = "ft2-clone";
		char *Argv[] = { Arg0, nullptr };

		s_nFT2ExitCode = ft2_main (1, Argv);
		s_bFT2Done = TRUE;
	}
};

CKernel::CKernel (void)
:	m_Timer (&m_Interrupt),
	m_Logger (m_Options.GetLogLevel (), &m_Timer),
	m_USBHCI (&m_Interrupt, &m_Timer, TRUE),	// TRUE: USB plug-and-play
	m_EMMC (&m_Interrupt, &m_Timer, &m_ActLED),
	m_Console (&m_NullDevice, &m_Serial)		// stdin: nothing, stdout/stderr: serial
{
	m_ActLED.Blink (3);	// show we are alive
}

CKernel::~CKernel (void)
{
}

boolean CKernel::Initialize (void)
{
	if (!m_Serial.Initialize (115200))
	{
		return FALSE;
	}

	// The log goes to the serial port (UART0, GPIO14/15) unless cmdline.txt says otherwise:
	// the screen belongs to ft2.
	CDevice *pTarget = m_DeviceNameService.GetDevice (m_Options.GetLogDevice (), FALSE);
	if (pTarget == 0)
	{
		pTarget = &m_Serial;
	}

	if (!m_Logger.Initialize (pTarget))
	{
		return FALSE;
	}

	if (!m_Interrupt.Initialize ())
	{
		return FALSE;
	}

	if (!m_Timer.Initialize ())
	{
		return FALSE;
	}

	if (!m_EMMC.Initialize ())
	{
		m_Logger.Write (FromKernel, LogError, "SD card initialization failed");
		return FALSE;
	}

	if (f_mount (&m_FileSystem, "SD:", 1) != FR_OK)
	{
		m_Logger.Write (FromKernel, LogError, "Cannot mount SD card partition");
		return FALSE;
	}

	if (!m_USBHCI.Initialize ())
	{
		return FALSE;
	}

	if (!m_Console.Initialize ())
	{
		return FALSE;
	}

	CGlueStdioInit (m_Console);	// newlib stdio and file I/O

	return TRUE;
}

TShutdownMode CKernel::Run (void)
{
	m_Logger.Write (FromKernel, LogNotice, "ft2-clone for Circle, compiled " __DATE__ " " __TIME__);

	if (mkdir (FT2_HOME_DIR, 0777) != 0 && errno != EEXIST)
	{
		m_Logger.Write (FromKernel, LogWarning, "Cannot create " FT2_HOME_DIR);
	}

	if (chdir (FT2_HOME_DIR) != 0)
	{
		m_Logger.Write (FromKernel, LogWarning, "Cannot change to " FT2_HOME_DIR);
	}

	PlatformInit (&m_USBHCI);

	new CFT2Task;	// starts immediately; deleted by the scheduler when it terminates

	for (unsigned nLoop = 0; !s_bFT2Done; nLoop++)
	{
		PlatformPoll ();

		if (nLoop % 50 == 0)	// about once a second
		{
			CopyLogToFile ();
		}

		m_Scheduler.MsSleep (20);
	}

	m_Logger.Write (FromKernel, LogNotice, "ft2-clone exited with code %d", s_nFT2ExitCode);
	CopyLogToFile ();

	return ShutdownHalt;
}

// Appends new log text to LOG_FILE (the file is started fresh at boot).
void CKernel::CopyLogToFile (void)
{
	static boolean bStarted = FALSE;
	char Buffer[512];
	FILE *pFile = nullptr;

	int nBytes;
	while ((nBytes = m_Logger.Read (Buffer, sizeof Buffer, TRUE)) > 0)
	{
		if (pFile == nullptr)
		{
			pFile = fopen (LOG_FILE, bStarted ? "ab" : "wb");
			if (pFile == nullptr)
			{
				return;
			}

			bStarted = TRUE;
		}

		fwrite (Buffer, 1, nBytes, pFile);
	}

	if (pFile != nullptr)
	{
		fclose (pFile);
	}
}
