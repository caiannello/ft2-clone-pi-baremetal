//
// wm8731.h - control of the Wolfson/Cirrus WM8731(S) codec over I2C, as fitted to the
//            Audio Injector Zero (12 MHz crystal, codec is I2S bit clock and frame clock master)
//
#ifndef _ft2_circle_wm8731_h
#define _ft2_circle_wm8731_h

#include <circle/i2cmaster.h>
#include <circle/types.h>

class CWM8731
{
public:
	static const u8 DefaultAddress = 0x1A;	// CSB pin low (Audio Injector Zero)

	CWM8731 (CI2CMaster *pI2CMaster, u8 ucAddress = DefaultAddress);

	// Resets the codec. FALSE if it does not answer on the I2C bus.
	boolean Probe (void);

	// Sample rates the codec can make from a 12 MHz crystal (USB mode), that ft2 supports
	static boolean IsSupportedRate (unsigned nSampleRate);

	// Number of bit clocks per frame (BCLK = 12 MHz), which the I2S receiver must be set up for
	static unsigned GetFrameLength (unsigned nSampleRate);

	enum TInput
	{
		InputLine,
		InputMic,		// with mic bias
		InputMicBoost		// mic +20 dB
	};

	// Configures the codec as I2S master, 24-bit words, at the given rate, and powers up the DAC
	// and the outputs (headphone and line out), and the ADC with the given input.
	// nLineVolume: line input gain, 0..31 (23 = 0 dB, 1.5 dB steps)
	boolean Start (unsigned nSampleRate, TInput Input = InputLine, unsigned nLineVolume = 23);

	// Mutes and powers down the codec (I2S clocks stop)
	void Stop (void);

private:
	boolean WriteReg (unsigned nReg, unsigned nValue);

private:
	CI2CMaster *m_pI2CMaster;
	u8 m_ucAddress;
};

#endif
