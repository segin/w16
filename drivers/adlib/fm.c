/**
 * @file fm.c
 * @brief w16 ADLIB.DRV: nine voices of two operators play MIDI.
 *
 * Sources: Yamaha's YM3812 application manual (registers, the frequency's formula: F = fnum * 49716 / 2^(20 - block)),
 * the MIDI 1.0 specification (controllers, registered parameters), General MIDI's channel 10. A note takes a voice that
 * is free, or the one that is missed least. Windows' guidelines have a piece twice in a file, on channels 1 to 10 for
 * larger synthesizers and on 13 to 16, percussion on 16, for ones like this: such files are recognized (split).
 */
#include "fm.h"

#define VOICES 9

static const FM_BYTE op_of[VOICES] = { 0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12 };

/* fnum * 16 of C to C, block 4 */
static const FM_WORD pitches[13] = { 5518, 5847, 6194, 6563, 6953, 7366, 7804, 8268, 8760, 9281, 9833, 10417, 11037 };

/* 40 log10(127 / v) dB, in steps of 0.75 dB */
static const FM_BYTE loss[128] = {
    63, 63, 63, 63, 63, 63, 63, 63, 63, 61, 59, 57, 55, 53, 51, 49, 48, 47, 45, 44, 43, 42, 41, 40, 39, 38, 37, 36, 35, 34, 33, 33,
    32, 31, 31, 30, 29, 29, 28, 27, 27, 26, 26, 25, 25, 24, 24, 23, 23, 22, 22, 21, 21, 20, 20, 19, 19, 19, 18, 18, 17, 17, 17, 16,
    16, 16, 15, 15, 14, 14, 14, 13, 13, 13, 13, 12, 12, 12, 11, 11, 11, 10, 10, 10, 10, 9, 9, 9, 8, 8, 8, 8, 7, 7, 7, 7,
    6, 6, 6, 6, 6, 5, 5, 5, 5, 4, 4, 4, 4, 4, 3, 3, 3, 3, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 0, 0, 0 };

static struct channel {
    FM_BYTE program, volume, expression, wheel, pedal, range, rpn_low, rpn_high;
    short bend;                 /* -8192 to 8191 */
} channels[16];

static struct voice {
    FM_BYTE on;                 /* 0 free (its sound may still fade), 1 the key is down, 2 the pedal holds it */
    FM_BYTE channel, key, velocity, high;       /* high: register B0h */
    const struct patch *patch;
    FM_WORD age;                /* when it began, or ended */
} voices[VOICES];

static FM_BYTE shown[256];      /* the registers as they are */
static FM_WORD clock, seen, master_loss;
FM_BYTE fm_channels = CH_AUTO;

static void set(FM_BYTE reg, FM_BYTE v)
{
    if (shown[reg] != v)
        opl(reg, shown[reg] = v);
}

/** @brief Whether the file is one of Windows' two halves: 13 to 16 are used, 11 and 12 are not, 16 keeps program 0. */
static int split(void)
{
    if (fm_channels != CH_AUTO)
        return fm_channels == CH_BASE;
    return (seen & 0x8000) && (seen & 0x7000) && !(seen & 0x0C00) && channels[15].program == 0;
}

static int is_drum(int c) { return split() ? c == 15 : c == 9; }

static int is_played(int c)
{
    if (split())
        return c >= 12;
    return fm_channels != CH_EXTENDED || c < 10;
}

static void loudness(int n)
{
    struct voice *v = &voices[n];
    const struct patch *p = v->patch;
    struct channel *c = &channels[v->channel];
    int less = loss[v->velocity] / 2 + loss[c->volume] + loss[c->expression] + master_loss, l;
    l = (p->cLevel & 0x3F) + less;
    set((FM_BYTE)(0x43 + op_of[n]), (FM_BYTE)((p->cLevel & 0xC0) | (l > 63 ? 63 : l)));
    l = p->mLevel & 0x3F;
    if (p->link & 1)            /* (it is heard itself) */
        l += less;
    else                        /* (softer is duller) */
        l += loss[v->velocity] / 6;
    set((FM_BYTE)(0x40 + op_of[n]), (FM_BYTE)((p->mLevel & 0xC0) | (l > 63 ? 63 : l)));
}

static void vibrato(int n)
{
    struct voice *v = &voices[n];
    FM_BYTE more = channels[v->channel].wheel >= 32 ? 0x40 : 0;
    set((FM_BYTE)(0x20 + op_of[n]), (FM_BYTE)(v->patch->mMult | more));
    set((FM_BYTE)(0x23 + op_of[n]), (FM_BYTE)(v->patch->cMult | more));
}

/** @brief The voice's frequency; the key as it is. */
static void pitch(int n)
{
    struct voice *v = &voices[n];
    struct channel *c = &channels[v->channel];
    long p = (long)v->key << 8;
    int semi, block;
    FM_WORD f;
    if (!is_drum(v->channel))
        p += ((long)v->patch->shift << 8) + ((long)c->bend * c->range >> 5);
    if (p < 0)
        p = 0;
    semi = (int)(p >> 8);
    block = semi / 12 - 1;
    semi %= 12;
    f = pitches[semi] + (FM_WORD)((unsigned long)(pitches[semi + 1] - pitches[semi]) * (p & 255) >> 8);
    f = (f + 8) >> 4;
    if (block < 0) {
        f >>= 1;
        block = 0;
    }
    while (block > 7) {
        f = f < 512 ? f << 1 : f;
        block--;
    }
    v->high = (FM_BYTE)((v->high & 0x20) | block << 2 | f >> 8);
    set((FM_BYTE)(0xA0 + n), (FM_BYTE)f);
    set((FM_BYTE)(0xB0 + n), v->high);
}

static void key_off(int n)
{
    struct voice *v = &voices[n];
    v->on = 0;
    v->age = clock++;
    set((FM_BYTE)(0x83 + op_of[n]), (FM_BYTE)((v->patch->cSR & 0xF0) | v->patch->off));
    if (v->patch->link & 1)
        set((FM_BYTE)(0x80 + op_of[n]), (FM_BYTE)((v->patch->mSR & 0xF0) | v->patch->off));
    v->high &= ~0x20;
    set((FM_BYTE)(0xB0 + n), v->high);
}

/** @brief The voice for a new note: a free one, the longest silent; else the oldest, drums and held ones first. */
static int choose(int c, FM_BYTE key)
{
    int n, best = 0;
    FM_WORD most = 0;
    for (n = 0; n < VOICES; n++)
        if (voices[n].on && voices[n].channel == c && voices[n].key == key)
            return n;
    for (n = 0; n < VOICES; n++) {
        FM_WORD old = (FM_WORD)(clock - voices[n].age);
        if (old > 0x3FFF)
            old = 0x3FFF;
        if (!voices[n].on)
            old += 0x8000;
        else if (voices[n].on == 2 || is_drum(voices[n].channel))
            old += 0x4000;
        if (old >= most) {
            most = old;
            best = n;
        }
    }
    return best;
}

static void note_on(int c, FM_BYTE key, FM_BYTE velocity)
{
    const struct patch *p;
    struct voice *v;
    int n, o;
    FM_BYTE played = key;
    if (!is_played(c))
        return;
    if (is_drum(c)) {
        if (key < DRUM_FIRST || key > DRUM_LAST)
            return;
        p = &drum_patches[drums[key - DRUM_FIRST].patch];
        played = drums[key - DRUM_FIRST].note;
    } else
        p = &patches[channels[c].program];
    n = choose(c, played);
    v = &voices[n];
    o = op_of[n];
    if (v->high & 0x20) {
        v->high &= ~0x20;
        set((FM_BYTE)(0xB0 + n), v->high);
    }
    v->on = 1;
    v->channel = (FM_BYTE)c;
    v->key = played;
    v->velocity = velocity;
    v->patch = p;
    v->age = clock++;
    vibrato(n);
    set((FM_BYTE)(0x60 + o), p->mAD);
    set((FM_BYTE)(0x63 + o), p->cAD);
    set((FM_BYTE)(0x80 + o), p->mSR);
    set((FM_BYTE)(0x83 + o), p->cSR);
    set((FM_BYTE)(0xE0 + o), p->waves >> 4);
    set((FM_BYTE)(0xE3 + o), p->waves & 15);
    set((FM_BYTE)(0xC0 + n), p->link);
    loudness(n);
    v->high |= 0x20;
    pitch(n);
}

static void note_off(int c, FM_BYTE key)
{
    int n;
    if (is_drum(c))
        return;                         /* (a drum rings out by itself) */
    for (n = 0; n < VOICES; n++)
        if (voices[n].on == 1 && voices[n].channel == c && voices[n].key == key) {
            if (channels[c].pedal)
                voices[n].on = 2;
            else
                key_off(n);
        }
}

static void each(int c, void (*what)(int))
{
    int n;
    for (n = 0; n < VOICES; n++)
        if (voices[n].on && voices[n].channel == c)
            what(n);
}

static void controllers_reset(struct channel *c)
{
    c->expression = 127;
    c->wheel = c->pedal = 0;
    c->bend = 0;
    c->rpn_low = c->rpn_high = 127;
}

static void control(int c, FM_BYTE what, FM_BYTE v)
{
    struct channel *ch = &channels[c];
    int n;
    switch (what) {
    case 1: ch->wheel = v; each(c, vibrato); break;
    case 6:
        if (!ch->rpn_low && !ch->rpn_high && v <= 24) {
            ch->range = v;
            each(c, pitch);
        }
        break;
    case 7: ch->volume = v; each(c, loudness); break;
    case 11: ch->expression = v; each(c, loudness); break;
    case 64:
        ch->pedal = v >= 64;
        for (n = 0; n < VOICES && !ch->pedal; n++)
            if (voices[n].on == 2 && voices[n].channel == c)
                key_off(n);
        break;
    case 98: case 99: ch->rpn_low = ch->rpn_high = 127; break;
    case 100: ch->rpn_low = v; break;
    case 101: ch->rpn_high = v; break;
    case 121:
        controllers_reset(ch);
        each(c, loudness);
        each(c, pitch);
        break;
    case 120: case 123: case 124: case 125: case 126: case 127: each(c, key_off); break;
    }
}

void fm_message(unsigned long m)
{
    int c = (int)m & 15;
    FM_BYTE a = (FM_BYTE)(m >> 8) & 127, b = (FM_BYTE)(m >> 16) & 127;
    switch ((int)m & 0xF0) {
    case 0x90:
        if (b) {
            seen |= 1 << c;
            note_on(c, a, b);
            break;
        }
    case 0x80: note_off(c, a); break;
    case 0xB0: control(c, a, b); break;
    case 0xC0:
        seen |= 1 << c;
        channels[c].program = a;
        break;
    case 0xE0:
        channels[c].bend = (short)((b << 7 | a) - 8192);
        each(c, pitch);
        break;
    }
}

void fm_silence(void)
{
    int n;
    for (n = 0; n < VOICES; n++) {
        set((FM_BYTE)(0x83 + op_of[n]), 0xFF);
        set((FM_BYTE)(0x80 + op_of[n]), 0xFF);
        voices[n].on = 0;
        voices[n].high &= ~0x20;
        set((FM_BYTE)(0xB0 + n), voices[n].high);
    }
}

void fm_reset(void)
{
    int n;
    fm_silence();
    for (n = 0; n < 16; n++) {
        controllers_reset(&channels[n]);
        channels[n].volume = 100;
        channels[n].range = 2;
        channels[n].program = 0;
    }
    seen = 0;
}

void fm_master(FM_WORD volume)
{
    int n;
    master_loss = volume < 0x200 ? 63 : loss[volume >> 9];
    for (n = 0; n < VOICES; n++)
        if (voices[n].on)
            loudness(n);
}

void fm_start(void)
{
    int i;
    for (i = 0; i < 256; i++)
        shown[i] = 0;
    for (i = 0x20; i <= 0xF5; i++) {
        shown[i] = 1;                   /* (each is written) */
        set((FM_BYTE)i, 0);
    }
    opl(0x01, 0x20);                    /* the other waves, too */
    opl(0x08, 0);
    opl(0xBD, 0xC0);                    /* the deeper tremolo and vibrato; nine voices, no rhythm */
    for (i = 0; i < VOICES; i++) {
        voices[i].patch = &patches[0];
        voices[i].on = voices[i].high = 0;
        voices[i].age = 0;
    }
    clock = 1;
    fm_reset();
}
