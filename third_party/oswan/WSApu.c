#include <stdlib.h>

#include <stdio.h>
#include <string.h>

#include "WSHard.h"
#include "WS.h"
#include "WSApu.h"



    #define WS_NO_SPLASH
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#endif

// -----------------------------------------------------------------------------
// Config
// -----------------------------------------------------------------------------
#define WAV_FREQ    12000
#define WAV_VOLUME  40
// -----------------------------------------------------------------------------
// State APU
// -----------------------------------------------------------------------------
unsigned long WaveMap;
SOUND Ch[4];
int   VoiceOn;
SWEEP Swp;
NOISE Noise;
int   Sound[7] = {1, 1, 1, 1, 1, 1, 1};

// Stereo ring produced by the APU 
unsigned char* PData[4] = { NULL, NULL, NULL, NULL };// static unsigned char PDataN[8][BUFSIZEN];
int16_t* sndbuffer[2] = { NULL, NULL };  // [L/R]
int32_t rBuf = 0, wBuf = 0;
static int   StartupFlag;
static int point[4], preindex[4];
static int voice_index, voice_bank, hyper_index;
static int ShiftReg = 3;

// -----------------------------------------------------------------------------
// Allocation buffers sound
// -----------------------------------------------------------------------------
int apuAllocateBuffers(void) {
    for (int channel = 0; channel < 2; ++channel) {
        sndbuffer[channel] = calloc(SND_RNGSIZE, sizeof(int16_t));
        if (!sndbuffer[channel]) { apuEnd(); return -1; }
    }
    for (int channel = 0; channel < 4; ++channel) {
        PData[channel] = calloc(32, 1);
        if (!PData[channel]) { apuEnd(); return -1; }
    }
    return 0;
}

// -----------------------------------------------------------------------------
// Ring helpers 
// -----------------------------------------------------------------------------
int apuBufLen(void)
{
  if (wBuf >= rBuf) return wBuf - rBuf;
  return SND_RNGSIZE + wBuf - rBuf;
}

// -----------------------------------------------------------------------------
// Init / End
// -----------------------------------------------------------------------------
void apuWaveCreate(void)
{
  // No more SDL: nothing to do here
}

void apuWaveDel(void)
{
  // No more SDL: nothing to do here
}


void apuWaveClear(void)
{
  memset(Ch, 0, sizeof(Ch));
  memset(&Swp, 0, sizeof(Swp));
  memset(&Noise, 0, sizeof(Noise));
  memset(point, 0, sizeof(point));
  memset(preindex, 0, sizeof(preindex));
  voice_index = voice_bank = hyper_index = VoiceOn = StartupFlag = 0;
  WaveMap = 0;
  ShiftReg = 3;
  rBuf = wBuf = 0;
  for (int channel = 0; channel < 4; ++channel)
    if (PData[channel]) memset(PData[channel], 8, 32);
}

int apuInit(void)
{
  if (apuAllocateBuffers() != 0) return -1;
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 32; j++)
      PData[i][j] = 8;

  rBuf = 0;
  wBuf = 0;
  apuWaveClear();
  apuWaveCreate();
  return 0;
}

void apuEnd(void)
{
  apuWaveDel();
  for (int channel = 0; channel < 2; ++channel) { free(sndbuffer[channel]); sndbuffer[channel] = NULL; }
  for (int channel = 0; channel < 4; ++channel) { free(PData[channel]); PData[channel] = NULL; }
  rBuf = wBuf = 0;
}

// -----------------------------------------------------------------------------
// LFSR util
// -----------------------------------------------------------------------------
unsigned int apuMrand(unsigned int Degree)
{
#define BIT(n) (1U<<(n))
  typedef struct {
    unsigned int N;
    int          InputBit;
    int          Mask;
  } POLYNOMIAL;

  static POLYNOMIAL TblMask[] =
  {
    { 2, BIT(2),  BIT(0)|BIT(1)},
    { 3, BIT(3),  BIT(0)|BIT(1)},
    { 4, BIT(4),  BIT(0)|BIT(1)},
    { 5, BIT(5),  BIT(0)|BIT(2)},
    { 6, BIT(6),  BIT(0)|BIT(1)},
    { 7, BIT(7),  BIT(0)|BIT(1)},
    { 8, BIT(8),  BIT(0)|BIT(2)|BIT(3)|BIT(4)},
    { 9, BIT(9),  BIT(0)|BIT(4)},
    {10, BIT(10), BIT(0)|BIT(3)},
    {11, BIT(11), BIT(0)|BIT(2)},
    {12, BIT(12), BIT(0)|BIT(1)|BIT(4)|BIT(6)},
    {13, BIT(13), BIT(0)|BIT(1)|BIT(3)|BIT(4)},
    {14, BIT(14), BIT(0)|BIT(1)|BIT(4)|BIT(5)},
    {15, BIT(15), BIT(0)|BIT(1)},
    { 0, 0, 0},
  };
  static POLYNOMIAL *pTbl   = TblMask;

  int XorReg = 0;
  int Masked;

  if (pTbl->N != Degree) {
    pTbl = TblMask;
    while (pTbl->N) {
      if (pTbl->N == Degree) break;
      pTbl++;
    }
    if (!pTbl->N) pTbl--;
    ShiftReg &= pTbl->InputBit - 1;
    if (!ShiftReg) ShiftReg = pTbl->InputBit - 1;
  }

  Masked = ShiftReg & pTbl->Mask;
  while (Masked) {
    XorReg ^= Masked & 1;
    Masked >>= 1;
  }
  if (XorReg) ShiftReg |=  pTbl->InputBit;
  else        ShiftReg &= ~pTbl->InputBit;

  ShiftReg >>= 1;
  return (unsigned int)ShiftReg;
}

// -----------------------------------------------------------------------------
// Tables PData
// -----------------------------------------------------------------------------
void apuSetPData(int addr, unsigned char val)
{
  int i = (addr & 0x30) >> 4;   // channel
  int j = (addr & 0x0F) << 1;   // two packed nibbles
  PData[i][j]     = (unsigned char)(val & 0x0F);
  PData[i][j + 1] = (unsigned char)((val & 0xF0) >> 4);
}

// -----------------------------------------------------------------------------
// DMA / Hyper Voice
// -----------------------------------------------------------------------------
unsigned char apuVoice(void)
{
  unsigned char v;

  if ((SDMACTL & 0x98) == 0x98) {  // Hyper voice
    v = Page[SDMASB + voice_bank][SDMASA + voice_index++];
    if ((SDMASA + voice_index) == 0) voice_bank++;
    v = (v < 0x80) ? (v + 0x80) : (v - 0x80);
    if (SDMACNT <= voice_index) {
      voice_index = 0;
      voice_bank     = 0;
    }
    return v;
  }
  else if ((SDMACTL & 0x88) == 0x80) { // DMA start
    IO[0x89] = Page[SDMASB + voice_bank][SDMASA + voice_index++];
    if ((SDMASA + voice_index) == 0) voice_bank++;
    if (SDMACNT <= voice_index) {
      SDMACTL &= 0x7F; // DMA end
      SDMACNT  = 0;
      voice_index    = 0;
      voice_bank        = 0;
    }
  }
  return ((VoiceOn && Sound[4]) ? IO[0x89] : 0x80);
}

unsigned char ws_apuhVoice(int count, BYTE *hvoice)
{

  if ((IO[0x52] & 0x98) == 0x98) { // Hyper Voice On?
    int address = (IO[0x4c] << 16) | (IO[0x4b] << 8) | IO[0x4a];
    int size    =                   (IO[0x4f] << 8) | IO[0x4e];

    int value1  = cpu_readmem20(address + hyper_index);
    if (value1 < 0x80) *hvoice = (BYTE)(value1 + 0x80);
    else               *hvoice = (BYTE)(value1 - 0x80);

    if (count == 0) {
      if (size <= (++hyper_index)) hyper_index = 0;
    }
  } else {
    *hvoice = 0x80;
    hyper_index   = 0;
  }
  return *hvoice;
}

unsigned char ws_apuVoice(int count)
{
  if ((SDMACTL & 0x88) == 0x80) { // DMA start
    int i =                   (IO[0x4f] << 8) | IO[0x4e]; // size
    int j = (IO[0x4c] << 16) | (IO[0x4b] << 8) | IO[0x4a]; // start bank:address
    int k = ((IO[0x52] & 0x03) == 0x03 ? 2 : 1);

    IO[0x89] = (BYTE)cpu_readmem20(j);

    if ((count % (44100 / 12000 / k)) == 0) {
      i--;
      j++;
    }

    if (i <= 0) {
      i = 0;
      IO[0x52] &= 0x7f; // DMA end
    }

    IO[0x4a] = (BYTE)  j;
    IO[0x4b] = (BYTE) (j >>  8);
    IO[0x4c] = (BYTE) (j >> 16);
    IO[0x4e] = (BYTE)  i;
    IO[0x4f] = (BYTE) (i >>  8);
  }
  return ((VoiceOn && Sound[4]) ? IO[0x89] : 0x80);
}

// -----------------------------------------------------------------------------
// Sweep / Noise stubs
// -----------------------------------------------------------------------------
void apuSweep(void)
{
  if ((Swp.step) && Swp.on) { // sweep on
    if (Swp.cnt < 0) {
      Swp.cnt   = Swp.time;
      Ch[2].freq += Swp.step;
      Ch[2].freq &= 0x7ff;
    }
    Swp.cnt--;
  }
}

WORD apuShiftReg(void)
{
  return 0;
}

// -----------------------------------------------------------------------------
// Mix & push into ring 
// -----------------------------------------------------------------------------
static inline int16_t clamp16(int32_t v)
{
  if (v >  32767) return  32767;
  if (v < -32768) return -32768;
  return (int16_t)v;
}

void WsWaveSet(BYTE voice, BYTE hvoice)
{

  int16_t lVol[4], rVol[4];
  int conv = 4;
  int channel, index;
  int16_t value;

  for (channel = 0; channel < 4; channel++) {
    if (!Ch[channel].on) { lVol[channel]=rVol[channel]=0; continue; }

    if (channel == 1 && VoiceOn && Sound[4])      { lVol[channel]=rVol[channel]=0; continue; }
    if (channel == 2 && Swp.on && !Sound[5])      { lVol[channel]=rVol[channel]=0; continue; }

    if (channel == 3 && Noise.on && Sound[6]) {
      // Bruit 
      value = (apuMrand(15 - Noise.pattern) & 1) ? 7 : -8;
    } else if (Sound[channel] == 0) {
      lVol[channel]=rVol[channel]=0; continue;
    } else {
      index = (3072000 / WAV_FREQ) * point[channel] / (2048 - Ch[channel].freq);
      if ((index %= 32) == 0 && preindex[channel]) point[channel] = 0;
      value = (int16_t)PData[channel][index] - 8;   // <- **PSG actif**
      preindex[channel] = index;
      point[channel]++;
    }

    lVol[channel] = (int16_t)(value * Ch[channel].volL);
    rVol[channel] = (int16_t)(value * Ch[channel].volR);
  }

  int16_t vVol = ((int16_t)voice  - 0x80) * 2;  // DMA voice
  int16_t hVol = ((int16_t)hvoice - 0x80) * 2;  // Hyper voice
  int32_t mixL = (int32_t)(lVol[0]+lVol[1]+lVol[2]+lVol[3] + vVol + hVol) * WAV_VOLUME;
  int32_t mixR = (int32_t)(rVol[0]+rVol[1]+rVol[2]+rVol[3] + vVol + hVol) * WAV_VOLUME;
  for (int i = 0; i < conv; ++i) {
    sndbuffer[0][wBuf] = clamp16(mixL);
    sndbuffer[1][wBuf] = clamp16(mixR);
    if (++wBuf >= SND_RNGSIZE) wBuf = 0;
  }
}

void apuWaveSet(void)
{
  BYTE voice, hvoice;
  apuSweep();

  voice = ws_apuVoice(0);
  ws_apuhVoice(0, &hvoice);
  WsWaveSet(voice, hvoice);
  NCSR = apuShiftReg();
}

void apuStartupSound(void)
{
  StartupFlag = 1;
}
