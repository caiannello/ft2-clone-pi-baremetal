//
// wm8731.cpp - control of the WM8731(S) codec on the Audio Injector Zero
//
// Register values follow the WM8731 data sheet and Linux's wm8731 / audioinjector-pi-soundcard
// drivers: the board has a 12 MHz crystal, so the codec runs in "USB mode", where it makes the
// standard sample rates directly from 12 MHz. It is the I2S master: BCLK = 12 MHz, with 250
// (48 kHz), 272 (44.1 kHz) or 125 (96 kHz) bit clocks per frame.
//
#include "wm8731.h"
#include <circle/timer.h>

// registers (7-bit address, 9-bit value)
#define REG_LINVOL	0x00	// left line input volume
#define REG_RINVOL	0x01
#define REG_LOUT1V	0x02	// left headphone output volume
#define REG_ROUT1V	0x03
#define REG_APANA	0x04	// analogue audio path
#define REG_APDIGI	0x05	// digital audio path
#define REG_PWR		0x06	// power down (1 = off)
#define REG_IFACE	0x07	// digital audio interface format
#define REG_SRATE	0x08	// sampling control
#define REG_ACTIVE	0x09
#define REG_RESET	0x0F

// REG_LINVOL / REG_LOUT1V
#define VOL_BOTH	(1 << 8)	// write to left and right channel at once
#define LINVOL_MUTE	(1 << 7)
#define HPVOL_0DB	0x79

// REG_APANA
#define APANA_MICBOOST	(1 << 0)
#define APANA_MUTEMIC	(1 << 1)
#define APANA_INSEL_MIC	(1 << 2)
#define APANA_BYPASS	(1 << 3)
#define APANA_DACSEL	(1 << 4)

// REG_APDIGI
#define APDIGI_DACMU	(1 << 3)

// REG_PWR
#define PWR_LINEIN	(1 << 0)
#define PWR_MIC		(1 << 1)
#define PWR_ADC		(1 << 2)
#define PWR_DAC		(1 << 3)
#define PWR_OUT		(1 << 4)
#define PWR_OSC		(1 << 5)
#define PWR_CLKOUT	(1 << 6)
#define PWR_POWEROFF	(1 << 7)
#define PWR_ALL		0xFF

// REG_IFACE
#define IFACE_I2S	(2 << 0)
#define IFACE_24BIT	(2 << 2)
#define IFACE_MASTER	(1 << 6)

// REG_SRATE: (SR << 2) | (BOSR << 1) | USB, for a 12 MHz clock
#define SRATE_USB	(1 << 0)
#define SRATE_BOSR	(1 << 1)
#define SRATE(sr)	((sr) << 2)

CWM8731::CWM8731 (CI2CMaster *pI2CMaster, u8 ucAddress)
:	m_pI2CMaster (pI2CMaster),
	m_ucAddress (ucAddress)
{
}

boolean CWM8731::Probe (void)
{
	return WriteReg (REG_RESET, 0);
}

boolean CWM8731::IsSupportedRate (unsigned nSampleRate)
{
	return GetFrameLength (nSampleRate) != 0;
}

unsigned CWM8731::GetFrameLength (unsigned nSampleRate)
{
	switch (nSampleRate)
	{
	case 44100:	return 272;
	case 48000:	return 250;
	case 96000:	return 125;
	default:	return 0;
	}
}

boolean CWM8731::Start (unsigned nSampleRate, TInput Input, unsigned nLineVolume)
{
	unsigned nSRate;
	switch (nSampleRate)
	{
	case 44100:	nSRate = SRATE (0x8) | SRATE_BOSR | SRATE_USB;	break;
	case 48000:	nSRate = SRATE (0x0) | SRATE_USB;		break;
	case 96000:	nSRate = SRATE (0x7) | SRATE_USB;		break;
	default:	return FALSE;
	}

	if (nLineVolume > 31)
	{
		nLineVolume = 31;
	}

	// The power-up order follows the data sheet: everything but the outputs, set up the
	// interface, activate, then the outputs (avoids pops).
	unsigned nPower = PWR_ALL & ~(PWR_POWEROFF | PWR_OSC | PWR_DAC | PWR_ADC);
	unsigned nPath = APANA_DACSEL;
	if (Input == InputLine)
	{
		nPower &= ~PWR_LINEIN;
		nPath |= APANA_MUTEMIC;		// mic input muted
	}
	else
	{
		nPower &= ~PWR_MIC;
		nPath |= APANA_INSEL_MIC;
		if (Input == InputMicBoost)
		{
			nPath |= APANA_MICBOOST;
		}
	}

	if (   !WriteReg (REG_RESET, 0)
	    || !WriteReg (REG_PWR, nPower)
	    || !WriteReg (REG_LINVOL, VOL_BOTH | nLineVolume)
	    || !WriteReg (REG_LOUT1V, VOL_BOTH | HPVOL_0DB)
	    || !WriteReg (REG_APANA, nPath)		// DAC to outputs, input to ADC, no bypass
	    || !WriteReg (REG_APDIGI, 0)		// DAC unmuted, no de-emphasis, ADC high-pass on
	    || !WriteReg (REG_IFACE, IFACE_MASTER | IFACE_24BIT | IFACE_I2S)
	    || !WriteReg (REG_SRATE, nSRate)
	    || !WriteReg (REG_ACTIVE, 1))
	{
		return FALSE;
	}

	CTimer::SimpleMsDelay (5);

	return WriteReg (REG_PWR, nPower & ~PWR_OUT);
}

void CWM8731::Stop (void)
{
	WriteReg (REG_APDIGI, APDIGI_DACMU);
	WriteReg (REG_PWR, PWR_ALL & ~PWR_POWEROFF);
	WriteReg (REG_ACTIVE, 0);
	WriteReg (REG_PWR, PWR_ALL);
}

boolean CWM8731::WriteReg (unsigned nReg, unsigned nValue)
{
	u8 Buffer[2] =
	{
		(u8) ((nReg << 1) | ((nValue >> 8) & 1)),
		(u8) (nValue & 0xFF)
	};

	return m_pI2CMaster->Write (m_ucAddress, Buffer, sizeof Buffer) == (int) sizeof Buffer;
}
