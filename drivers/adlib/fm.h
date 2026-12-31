/**
 * @file fm.h
 * @brief w16 ADLIB.DRV: the synthesizer, MIDI messages to an OPL2's registers. No Windows in it (tests/host/fmtest.c).
 */
#ifndef ADLIB_FM_H
#define ADLIB_FM_H

typedef unsigned char FM_BYTE;
typedef unsigned short FM_WORD;

/** @brief A sound: two operators, the modulator (m) and the carrier (c), as the chip's registers have them. */
struct patch {
    FM_BYTE mMult, cMult;       /* 20h: tremolo 80, vibrato 40, sustained 20, shorter when high 10, multiple */
    FM_BYTE mLevel, cLevel;     /* 40h: softer when high C0, attenuation 3F (0.75 dB each) */
    FM_BYTE mAD, cAD;           /* 60h: attack, decay (15 is the fastest) */
    FM_BYTE mSR, cSR;           /* 80h: sustain level (0 is the loudest), release */
    FM_BYTE waves;              /* E0h: the modulator's * 16 + the carrier's: 0 sine, 1 half, 2 rectified, 3 quarter */
    FM_BYTE link;               /* C0h: feedback * 2 + 1: both are heard */
    FM_BYTE off;                /* the release once the key is up */
    signed char shift;          /* semitones */
};

struct drum { FM_BYTE patch, note; };           /* of drum_patches; the pitch it is played at */

#define DRUM_FIRST 35
#define DRUM_LAST  81
extern const struct patch patches[128];         /* General MIDI's programs */
extern const struct patch drum_patches[];
extern const struct drum drums[DRUM_LAST - DRUM_FIRST + 1];

enum { CH_AUTO, CH_ALL, CH_BASE, CH_EXTENDED }; /* which channels are played */
extern FM_BYTE fm_channels;

void opl(FM_BYTE reg, FM_BYTE value);           /* the caller's: to the chip */

void fm_start(void);                            /* everything as after power on */
void fm_message(unsigned long m);               /* a MIDI channel message, status lowest */
void fm_silence(void);                          /* all notes off at once */
void fm_reset(void);                            /* that, and the controllers */
void fm_master(FM_WORD volume);                 /* 0 to FFFFh */

#endif
