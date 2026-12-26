//
// sdl_audio.cpp - the SDL2 audio API used by ft2-clone, on Circle
//
// Output and input go through the Audio Injector Zero (WM8731 codec, I2S). The codec is the
// I2S clock master, driven by its own 12 MHz crystal; the Pi's PCM/I2S block is the slave. DMA
// moves the samples in "chunks", two alternating buffers per direction. Output and input share
// the one I2S link, so they always run at the same sample rate.
//
// Output: when a chunk has been played, the DMA interrupt asks for the next one, and ft2's SDL
// audio callback runs right there, in interrupt context, like SDL's audio thread, which
// pre-empts the GUI. (This needs Circle built with SAVE_VFP_REGS_ON_IRQ, because the mixer uses
// floating point.) One chunk is half the buffer size chosen in ft2's config (512 -> 256 frames,
// 5.3 ms at 48 kHz). Two chunks are queued, so the output latency is one to two chunks.
//
// SDL_LockAudioDevice() does not disable interrupts: a chunk that comes due while ft2 holds the
// lock is first filled with silence, and rendered when the lock is released, if that happens
// soon enough (normally it does; ft2 only locks for short moments).
//
// Input: the DMA interrupt only copies the received chunk into a ring buffer. ft2's capture
// callback grows the sample with realloc(), which must not run in an interrupt, so a task
// passes the ring buffer's contents on to it.
//
// If no codec answers on the I2C bus (QEMU, or no sound card fitted), a "null" link pulls the
// output samples from a kernel timer and discards them, and delivers silence as input, so that
// playback, the visuals and sampling still work.
//
// cmdline.txt options:
//   ft2input=line|mic|mic20   input source (mic20: microphone with +20 dB boost); default line
//   ft2linein=N               line input gain 0..31 (23 = 0 dB, 1.5 dB steps); default 23
//
#include "platform.h"
#include "wm8731.h"
#include <circle/sound/i2ssoundbasedevice.h>
#include <circle/bcm2835.h>
#include <circle/i2cmaster.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/memio.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "../compat/sdl_circle_config.h"
#include <SDL2/SDL.h>

static const char From[] = "audio";

static const SDL_AudioDeviceID PLAYBACK_DEVICE_ID = 2;
static const SDL_AudioDeviceID CAPTURE_DEVICE_ID  = 3;
static const unsigned DEFAULT_RATE         = 48000;
static const unsigned DEFAULT_CHUNK_FRAMES = 256;
static const unsigned MIN_CHUNK_FRAMES     = 64;
static const unsigned MAX_CHUNK_FRAMES     = 2048;
static const unsigned MAX_CAPTURE_FRAMES   = 8192;	// per capture callback
static const unsigned CAPTURE_RING_FRAMES  = 1 << 17;	// 2.7 s at 48 kHz
static const unsigned I2C_DEVICE           = 1;		// GPIO 2 (SDA) and 3 (SCL)

// ---------------------------------------------------------------------------------------------
// state

// the output ft2 opened
static volatile boolean   s_bOpen   = FALSE;
static volatile boolean   s_bPaused = TRUE;
static SDL_AudioCallback  s_pCallback;
static void              *s_pUserData;
static SDL_AudioFormat    s_Format;
static unsigned           s_nOutputRate;
static unsigned           s_nOutputChunkFrames;
static void              *s_pSDLBuffer;		// one chunk in ft2's format

static volatile unsigned  s_nLockCount = 0;
static u32 * volatile     s_pPendingChunk = nullptr;	// came due while locked
static unsigned           s_nPendingWords;
static unsigned           s_nPendingTicks;

// the input ft2 opened
static volatile boolean   s_bCaptureOpen   = FALSE;
static volatile boolean   s_bCapturePaused = TRUE;
static SDL_AudioCallback  s_pCaptureCallback;
static void              *s_pCaptureUserData;
static unsigned           s_nCaptureChannels;
static unsigned           s_nCaptureFrames;		// at most per callback
static s16               *s_pCaptureBuffer;		// for the callback
static u32               *s_pCaptureRing;		// left | right << 16
static volatile unsigned  s_nCaptureIn  = 0;		// written by the interrupt
static volatile unsigned  s_nCaptureOut = 0;		// read by the capture task
static volatile unsigned  s_nCaptureOverruns = 0;
static boolean            s_bCaptureTaskStarted = FALSE;

// the running link
enum TLink
{
	LinkNone,
	LinkI2S,
	LinkNull
};

class CI2SLink;

static TLink       s_Link = LinkNone;
static unsigned    s_nRate;
static unsigned    s_nChunkFrames;
static unsigned    s_nChunkMicros;

static boolean     s_bProbed = FALSE;
static CI2CMaster *s_pI2CMaster = nullptr;
static CWM8731    *s_pCodec = nullptr;
static CI2SLink   *s_pI2S = nullptr;

static volatile boolean   s_bNullRunning = FALSE;
static TKernelTimerHandle s_hNullTimer;
static unsigned           s_nNullLastTicks;
static u64                s_nNullFraction;
static u32               *s_pNullBuffer = nullptr;

// ---------------------------------------------------------------------------------------------
// output rendering (interrupt context, or task context with interrupts disabled)

// Fills nWords 32-bit words (stereo frames: left, right) with 24-bit samples
static void Render (u32 *pBuffer, unsigned nWords)
{
	if (!s_bOpen || s_bPaused)
	{
		memset (pBuffer, 0, nWords * sizeof (u32));

		return;
	}

	assert (nWords / 2 <= MAX_CHUNK_FRAMES);
	const int nBytesPerWord = SDL_AUDIO_BITSIZE (s_Format) / 8;
	(*s_pCallback) (s_pUserData, (Uint8 *) s_pSDLBuffer, nWords * nBytesPerWord);

	if (s_Format == AUDIO_F32)
	{
		const float *pIn = (const float *) s_pSDLBuffer;
		for (unsigned i = 0; i < nWords; i++)
		{
			float fSample = pIn[i] * 8388607.0f;
			if (fSample > 8388607.0f)
			{
				fSample = 8388607.0f;
			}
			else if (fSample < -8388607.0f)
			{
				fSample = -8388607.0f;
			}

			pBuffer[i] = (u32) (s32) fSample;
		}
	}
	else
	{
		const s16 *pIn = (const s16 *) s_pSDLBuffer;
		for (unsigned i = 0; i < nWords; i++)
		{
			pBuffer[i] = (u32) ((s32) pIn[i] * 256);
		}
	}
}

// ---------------------------------------------------------------------------------------------
// input (interrupt context: into the ring buffer; task context: out to ft2)

// pBuffer: nWords 32-bit words (left, right, ...) of sign-extended 24-bit samples, or nullptr
// for silence
static void CaptureChunk (const u32 *pBuffer, unsigned nWords)
{
	if (   !s_bCaptureOpen
	    || s_bCapturePaused)
	{
		return;
	}

	unsigned nIn = s_nCaptureIn;
	for (unsigned i = 0; i + 1 < nWords; i += 2)
	{
		const unsigned nNext = (nIn + 1) & (CAPTURE_RING_FRAMES - 1);
		if (nNext == s_nCaptureOut)
		{
			s_nCaptureOverruns++;

			break;
		}

		u32 nFrame = 0;
		if (pBuffer != nullptr)
		{
			const s16 nLeft  = (s16) ((s32) pBuffer[i]     >> 8);
			const s16 nRight = (s16) ((s32) pBuffer[i + 1] >> 8);
			nFrame = (u16) nLeft | ((u32) (u16) nRight << 16);
		}

		s_pCaptureRing[nIn] = nFrame;
		nIn = nNext;
	}

	DataMemBarrier ();
	s_nCaptureIn = nIn;
}

static void DeliverCapture (void)	// capture task
{
	while (   s_bCaptureOpen
	       && !s_bCapturePaused)
	{
		const unsigned nAvailable = (s_nCaptureIn - s_nCaptureOut) & (CAPTURE_RING_FRAMES - 1);
		if (nAvailable < MIN_CHUNK_FRAMES)
		{
			break;
		}

		const unsigned nFrames = nAvailable < s_nCaptureFrames ? nAvailable : s_nCaptureFrames;

		unsigned nOut = s_nCaptureOut;
		s16 *pOut = s_pCaptureBuffer;
		for (unsigned i = 0; i < nFrames; i++)
		{
			const u32 nFrame = s_pCaptureRing[nOut];
			nOut = (nOut + 1) & (CAPTURE_RING_FRAMES - 1);

			const s16 nLeft  = (s16) (nFrame & 0xFFFF);
			const s16 nRight = (s16) (nFrame >> 16);
			if (s_nCaptureChannels == 2)
			{
				*pOut++ = nLeft;
				*pOut++ = nRight;
			}
			else
			{
				*pOut++ = (s16) (((s32) nLeft + nRight) / 2);
			}
		}

		DataMemBarrier ();
		s_nCaptureOut = nOut;

		// ft2's callback does not yield, so the device cannot be closed while it runs
		(*s_pCaptureCallback) (s_pCaptureUserData, (Uint8 *) s_pCaptureBuffer,
				       nFrames * s_nCaptureChannels * sizeof (s16));
	}
}

class CCaptureTask : public CTask
{
public:
	CCaptureTask (void)
	:	CTask (32 * 1024)
	{
		SetName ("capture");
	}

	void Run (void) override
	{
		unsigned nReportedOverruns = 0;

		while (TRUE)
		{
			DeliverCapture ();

			if (s_nCaptureOverruns != nReportedOverruns)
			{
				nReportedOverruns = s_nCaptureOverruns;
				CLogger::Get ()->Write (From, LogWarning, "Input overrun");
			}

			CScheduler::Get ()->MsSleep (2);
		}
	}
};

// ---------------------------------------------------------------------------------------------
// I2S link

// PCM / I2S registers (BCM2835 peripherals, chapter 8)
#define CS_A_EN			(1 << 0)
#define MODE_A_CLKI		(1 << 22)
#define MODE_A_CLKM		(1 << 23)
#define MODE_A_FSI		(1 << 20)
#define MODE_A_FSM		(1 << 21)
#define MODE_A_FLEN__SHIFT	10
#define MODE_A_FSLEN__SHIFT	0
#define XC_CHWEX		(1 << 15)	// channel width +16 bits
#define XC_CHEN			(1 << 14)
#define XC_CHPOS__SHIFT		4
#define XC_CH1__SHIFT		16

class CI2SLink : public CI2SSoundBaseDevice
{
public:
	CI2SLink (unsigned nSampleRate, unsigned nChunkFrames)
	:	CI2SSoundBaseDevice (CInterruptSystem::Get (), nSampleRate, nChunkFrames * 2,
				     TRUE,		// slave: the codec makes the clocks
				     nullptr, 0,	// the codec is set up separately (wm8731.cpp)
				     DeviceModeTXRX)
	{
		SetFrameFormat (CWM8731::GetFrameLength (nSampleRate));
	}

protected:
	using CI2SSoundBaseDevice::GetChunk;
	using CI2SSoundBaseDevice::PutChunk;

	unsigned GetChunk (u32 *pBuffer, unsigned nChunkSize) override
	{
		if (s_nLockCount != 0)
		{
			memset (pBuffer, 0, nChunkSize * sizeof (u32));

			s_pPendingChunk = pBuffer;
			s_nPendingWords = nChunkSize;
			s_nPendingTicks = CTimer::GetClockTicks ();

			return nChunkSize;
		}

		s_pPendingChunk = nullptr;
		Render (pBuffer, nChunkSize);

		return nChunkSize;
	}

	void PutChunk (const u32 *pBuffer, unsigned nChunkSize) override
	{
		CaptureChunk (pBuffer, nChunkSize);
	}

private:
	// Circle's driver assumes 64 bit clocks per frame. The WM8731 in USB mode sends 250
	// (48 kHz), 272 (44.1 kHz) or 125 (96 kHz), so the right channel starts later; this is the
	// set-up that Linux's bcm2835-i2s driver uses for the Audio Injector (bclk_ratio).
	void SetFrameFormat (unsigned nFrameLength)
	{
		assert (nFrameLength >= 64);
		const unsigned nHalf = nFrameLength / 2;

		const u32 nChannel = XC_CHWEX | XC_CHEN;	// 24 bits wide
		const u32 nChannels =   ((nChannel | (1 << XC_CHPOS__SHIFT)) << XC_CH1__SHIFT)
				      |  (nChannel | ((nHalf + 1) << XC_CHPOS__SHIFT));

		PeripheralEntry ();

		const u32 nCS = read32 (ARM_PCM_CS_A);
		write32 (ARM_PCM_CS_A, nCS & ~CS_A_EN);
		CTimer::SimpleusDelay (10);

		write32 (ARM_PCM_TXC_A, nChannels);
		write32 (ARM_PCM_RXC_A, nChannels);
		write32 (ARM_PCM_MODE_A,   MODE_A_CLKI | MODE_A_FSI | MODE_A_CLKM | MODE_A_FSM
					 | ((nFrameLength - 1) << MODE_A_FLEN__SHIFT)
					 | (nHalf << MODE_A_FSLEN__SHIFT));

		write32 (ARM_PCM_CS_A, nCS);
		CTimer::SimpleusDelay (10);

		PeripheralExit ();
	}
};

// ---------------------------------------------------------------------------------------------
// null link (no sound card): runs at the right rate from a kernel timer

static void NullTimerHandler (TKernelTimerHandle hTimer, void *pParam, void *pContext)
{
	if (!s_bNullRunning)
	{
		return;
	}

	const unsigned nNow = CTimer::GetClockTicks ();
	unsigned nElapsed = nNow - s_nNullLastTicks;
	s_nNullLastTicks = nNow;
	if (nElapsed > 100000)
	{
		nElapsed = 100000;
	}

	s_nNullFraction += (u64) nElapsed * s_nRate;
	unsigned nFrames = (unsigned) (s_nNullFraction / 1000000);
	s_nNullFraction %= 1000000;

	while (nFrames > 0)
	{
		const unsigned nPart = nFrames < s_nChunkFrames ? nFrames : s_nChunkFrames;
		if (s_nLockCount == 0)
		{
			Render (s_pNullBuffer, nPart * 2);
		}
		CaptureChunk (nullptr, nPart * 2);
		nFrames -= nPart;
	}

	s_hNullTimer = CTimer::Get ()->StartKernelTimer (1, NullTimerHandler);
}

// ---------------------------------------------------------------------------------------------
// link management (task context)

static void ProbeCodec (void)
{
	if (s_bProbed)
	{
		return;
	}
	s_bProbed = TRUE;

#ifdef CIRCLE_QEMU
	// QEMU's Pi Zero has no I2C controller, and Circle's I2C transfer waits for it without a
	// timeout (on real hardware a missing device ends the transfer with a NACK).
	CLogger::Get ()->Write (From, LogNotice, "QEMU: no sound card, audio is silent");

	return;
#endif

	s_pI2CMaster = new CI2CMaster (I2C_DEVICE);
	if (   s_pI2CMaster == nullptr
	    || !s_pI2CMaster->Initialize ())
	{
		CLogger::Get ()->Write (From, LogError, "Cannot initialize I2C");

		return;
	}

	s_pCodec = new CWM8731 (s_pI2CMaster);
	if (   s_pCodec != nullptr
	    && s_pCodec->Probe ())
	{
		CLogger::Get ()->Write (From, LogNotice, "WM8731 codec found (I2C 0x%02X)",
					(unsigned) CWM8731::DefaultAddress);

		return;
	}

	delete s_pCodec;
	s_pCodec = nullptr;

	CLogger::Get ()->Write (From, LogWarning, "No WM8731 codec found, audio is silent");
}

static boolean StartCodec (unsigned nRate)
{
	CKernelOptions *pOptions = CKernelOptions::Get ();

	CWM8731::TInput Input = CWM8731::InputLine;
	const char *pInput = pOptions->GetAppOptionString ("ft2input", "line");
	if (strcmp (pInput, "mic") == 0)
	{
		Input = CWM8731::InputMic;
	}
	else if (strcmp (pInput, "mic20") == 0)
	{
		Input = CWM8731::InputMicBoost;
	}

	unsigned nLineVolume = pOptions->GetAppOptionDecimal ("ft2linein", 23);
	if (nLineVolume > 31)
	{
		nLineVolume = 23;
	}

	return s_pCodec->Start (nRate, Input, nLineVolume);
}

static void StopLink (void)
{
	switch (s_Link)
	{
	case LinkI2S:
		assert (s_pI2S != nullptr);
		s_pI2S->Cancel ();
		for (unsigned i = 0; i < 500 && s_pI2S->IsActive (); i++)
		{
			CScheduler::Get ()->MsSleep (1);
		}

		if (!s_pI2S->IsActive ())
		{
			delete s_pI2S;
		}
		else
		{
			CLogger::Get ()->Write (From, LogError, "I2S does not stop");
		}
		s_pI2S = nullptr;

		assert (s_pCodec != nullptr);
		s_pCodec->Stop ();
		break;

	case LinkNull:
		EnterCritical (IRQ_LEVEL);
		s_bNullRunning = FALSE;
		CTimer::Get ()->CancelKernelTimer (s_hNullTimer);
		LeaveCritical ();
		break;

	default:
		break;
	}

	s_Link = LinkNone;
}

// (Re)starts the link with the given settings, if it does not run with them already
static boolean StartLink (unsigned nRate, unsigned nChunkFrames)
{
	if (   s_Link != LinkNone
	    && s_nRate == nRate
	    && s_nChunkFrames == nChunkFrames)
	{
		return TRUE;
	}

	StopLink ();

	s_nRate = nRate;
	s_nChunkFrames = nChunkFrames;
	s_nChunkMicros = (unsigned) ((u64) nChunkFrames * 1000000 / nRate);

	ProbeCodec ();

	if (s_pCodec != nullptr)
	{
		// set up the I2S receiver before the codec starts sending clocks
		s_pI2S = new CI2SLink (nRate, nChunkFrames);
		if (   s_pI2S != nullptr
		    && StartCodec (nRate)
		    && s_pI2S->Start ())
		{
			CLogger::Get ()->Write (From, LogNotice, "I2S link: %u Hz, %u frames per chunk",
						nRate, nChunkFrames);
			s_Link = LinkI2S;

			return TRUE;
		}

		CLogger::Get ()->Write (From, LogError, "Cannot start I2S");

		if (   s_pI2S != nullptr
		    && !s_pI2S->IsActive ())
		{
			delete s_pI2S;
		}
		s_pI2S = nullptr;
		s_pCodec->Stop ();
	}

	if (s_pNullBuffer == nullptr)
	{
		s_pNullBuffer = (u32 *) malloc (MAX_CHUNK_FRAMES * 2 * sizeof (u32));
		if (s_pNullBuffer == nullptr)
		{
			return FALSE;
		}
	}

	CLogger::Get ()->Write (From, LogNotice, "Null link: %u Hz", nRate);

	s_nNullLastTicks = CTimer::GetClockTicks ();
	s_nNullFraction = 0;
	s_bNullRunning = TRUE;
	s_hNullTimer = CTimer::Get ()->StartKernelTimer (1, NullTimerHandler);
	s_Link = LinkNull;

	return TRUE;
}

static const char *DeviceName (void)
{
	ProbeCodec ();

	return s_pCodec != nullptr ? "Audio Injector (WM8731)" : "No sound card (silent)";
}

// ---------------------------------------------------------------------------------------------
// SDL API

static SDL_AudioDeviceID OpenCapture (const SDL_AudioSpec *desired, SDL_AudioSpec *obtained,
				      int allowed_changes)
{
	if (s_bCaptureOpen)
	{
		PlatformSetError ("The audio input is already open");

		return 0;
	}

	if (   desired == nullptr
	    || desired->callback == nullptr
	    || (desired->channels != 1 && desired->channels != 2)
	    || desired->format != AUDIO_S16)
	{
		PlatformSetError ("Only 16-bit mono or stereo input with a callback is supported");

		return 0;
	}

	unsigned nRate = desired->freq;
	if (!CWM8731::IsSupportedRate (nRate))
	{
		if (!(allowed_changes & SDL_AUDIO_ALLOW_FREQUENCY_CHANGE))
		{
			PlatformSetError ("Sample rate not supported (44100, 48000 or 96000 Hz)");

			return 0;
		}

		nRate = s_Link != LinkNone ? s_nRate : DEFAULT_RATE;
	}

	unsigned nFrames = desired->samples;
	if (nFrames < MIN_CHUNK_FRAMES)
	{
		nFrames = MIN_CHUNK_FRAMES;
	}
	else if (nFrames > MAX_CAPTURE_FRAMES)
	{
		nFrames = MAX_CAPTURE_FRAMES;
	}

	if (s_pCaptureRing == nullptr)
	{
		s_pCaptureRing = (u32 *) malloc (CAPTURE_RING_FRAMES * sizeof (u32));
		s_pCaptureBuffer = (s16 *) malloc (MAX_CAPTURE_FRAMES * 2 * sizeof (s16));
		if (   s_pCaptureRing == nullptr
		    || s_pCaptureBuffer == nullptr)
		{
			PlatformSetError ("Out of memory");

			return 0;
		}
	}

	// Input and output share the link: input at another rate than the output restarts it.
	// (ft2 pauses playback while sampling.) Closing the input restores the output's rate.
	if (!StartLink (nRate, s_Link != LinkNone ? s_nChunkFrames : DEFAULT_CHUNK_FRAMES))
	{
		PlatformSetError ("Cannot start audio input");

		return 0;
	}

	// like SDL, the device starts paused
	EnterCritical (IRQ_LEVEL);
	s_bCapturePaused = TRUE;
	s_pCaptureCallback = desired->callback;
	s_pCaptureUserData = desired->userdata;
	s_nCaptureChannels = desired->channels;
	s_nCaptureFrames = nFrames;
	s_nCaptureIn = s_nCaptureOut = 0;
	s_bCaptureOpen = TRUE;
	LeaveCritical ();

	if (!s_bCaptureTaskStarted)
	{
		s_bCaptureTaskStarted = TRUE;
		new CCaptureTask;
	}

	if (obtained != nullptr)
	{
		*obtained = *desired;
		obtained->freq = nRate;
		obtained->silence = 0;
		obtained->samples = nFrames;
		obtained->size = nFrames * desired->channels * sizeof (s16);
	}

	CLogger::Get ()->Write (From, LogNotice, "Input opened: %u Hz, %s", nRate,
				desired->channels == 2 ? "stereo" : "mono");

	return CAPTURE_DEVICE_ID;
}

extern "C" {

int SDL_GetNumAudioDrivers (void)
{
	return 1;
}

const char *SDL_GetAudioDriver (int index)
{
	return index == 0 ? "circle" : nullptr;
}

const char *SDL_GetCurrentAudioDriver (void)
{
	return "circle";
}

int SDL_GetNumAudioDevices (int iscapture)
{
	return 1;
}

const char *SDL_GetAudioDeviceName (int index, int iscapture)
{
	return index == 0 ? DeviceName () : nullptr;
}

SDL_AudioDeviceID SDL_OpenAudioDevice (const char *device, int iscapture,
				       const SDL_AudioSpec *desired, SDL_AudioSpec *obtained,
				       int allowed_changes)
{
	if (iscapture)
	{
		return OpenCapture (desired, obtained, allowed_changes);
	}

	if (s_bOpen)
	{
		PlatformSetError ("The audio device is already open");

		return 0;
	}

	if (   desired == nullptr
	    || desired->callback == nullptr
	    || desired->channels != 2)
	{
		PlatformSetError ("Only stereo output with a callback is supported");

		return 0;
	}

	unsigned nRate = desired->freq;
	if (!CWM8731::IsSupportedRate (nRate))
	{
		if (!(allowed_changes & SDL_AUDIO_ALLOW_FREQUENCY_CHANGE))
		{
			PlatformSetError ("Sample rate not supported (44100, 48000 or 96000 Hz)");

			return 0;
		}

		nRate = DEFAULT_RATE;
	}

	unsigned nChunkFrames = desired->samples / 2;
	if (nChunkFrames < MIN_CHUNK_FRAMES)
	{
		nChunkFrames = MIN_CHUNK_FRAMES;
	}
	else if (nChunkFrames > MAX_CHUNK_FRAMES)
	{
		nChunkFrames = MAX_CHUNK_FRAMES;
	}

	if (s_pSDLBuffer == nullptr)
	{
		s_pSDLBuffer = malloc (MAX_CHUNK_FRAMES * 2 * sizeof (float));
		if (s_pSDLBuffer == nullptr)
		{
			PlatformSetError ("Out of memory");

			return 0;
		}
	}

	// like SDL, the device starts paused
	EnterCritical (IRQ_LEVEL);
	s_bPaused = TRUE;
	s_pCallback = desired->callback;
	s_pUserData = desired->userdata;
	s_Format = desired->format == AUDIO_F32 ? AUDIO_F32 : AUDIO_S16;
	s_nLockCount = 0;
	s_pPendingChunk = nullptr;
	s_bOpen = TRUE;
	LeaveCritical ();

	s_nOutputRate = nRate;
	s_nOutputChunkFrames = nChunkFrames;

	if (!StartLink (nRate, nChunkFrames))
	{
		s_bOpen = FALSE;
		PlatformSetError ("Cannot start audio output");

		return 0;
	}

	if (obtained != nullptr)
	{
		*obtained = *desired;
		obtained->freq = nRate;
		obtained->format = s_Format;
		obtained->channels = 2;
		obtained->silence = 0;
		obtained->samples = nChunkFrames;
		obtained->size = nChunkFrames * 2 * SDL_AUDIO_BITSIZE (s_Format) / 8;
	}

	return PLAYBACK_DEVICE_ID;
}

void SDL_CloseAudioDevice (SDL_AudioDeviceID dev)
{
	if (dev == CAPTURE_DEVICE_ID)
	{
		EnterCritical (IRQ_LEVEL);
		s_bCaptureOpen = FALSE;
		s_bCapturePaused = TRUE;
		s_pCaptureCallback = nullptr;
		LeaveCritical ();

		CLogger::Get ()->Write (From, LogNotice, "Input closed");

		if (s_bOpen)
		{
			StartLink (s_nOutputRate, s_nOutputChunkFrames);
		}

		return;
	}

	if (dev != PLAYBACK_DEVICE_ID)
	{
		return;
	}

	// The link keeps running (silent), so that re-opening with the same settings is quick.
	EnterCritical (IRQ_LEVEL);
	s_bOpen = FALSE;
	s_bPaused = TRUE;
	s_pCallback = nullptr;
	s_nLockCount = 0;
	s_pPendingChunk = nullptr;
	LeaveCritical ();
}

void SDL_PauseAudioDevice (SDL_AudioDeviceID dev, int pause_on)
{
	if (dev == PLAYBACK_DEVICE_ID)
	{
		s_bPaused = pause_on ? TRUE : FALSE;
	}
	else if (dev == CAPTURE_DEVICE_ID)
	{
		s_bCapturePaused = pause_on ? TRUE : FALSE;
	}
}

void SDL_LockAudioDevice (SDL_AudioDeviceID dev)
{
	if (dev != PLAYBACK_DEVICE_ID)
	{
		return;
	}

	EnterCritical (IRQ_LEVEL);
	s_nLockCount++;
	LeaveCritical ();
}

void SDL_UnlockAudioDevice (SDL_AudioDeviceID dev)
{
	if (dev != PLAYBACK_DEVICE_ID)
	{
		return;
	}

	EnterCritical (IRQ_LEVEL);

	if (   s_nLockCount > 0
	    && --s_nLockCount == 0
	    && s_pPendingChunk != nullptr)
	{
		// Render the chunk that came due during the lock, if the DMA is not about to play it.
		if (CTimer::GetClockTicks () - s_nPendingTicks < s_nChunkMicros / 2)
		{
			Render (s_pPendingChunk, s_nPendingWords);
			CleanAndInvalidateDataCacheRange ((uintptr) s_pPendingChunk,
							  s_nPendingWords * sizeof (u32));
		}

		s_pPendingChunk = nullptr;
	}

	LeaveCritical ();
}

} // extern "C"
