/* OPENMPK3 — chord styles, built diatonically from each style's scale (degrees are 0-based: 0 = I/i, 4 = V/v). */
#include "packs.h"
#include "theory.h"
#include <string.h>

const char *const FLAVOUR_NAMES[F_COUNT] = { "Triads", "7ths", "9ths", "Add9", "Sus2", "Sus4", "6ths", "11ths", "Power", "4ths" };

/* scale steps stacked above the chord degree */
static const int8_t STACK[F_COUNT][6] = {
    [F_TRI]  = { 0, 2, 4, -1 },        [F_7]    = { 0, 2, 4, 6, -1 },     [F_9]   = { 0, 2, 4, 6, 8, -1 },
    [F_ADD9] = { 0, 2, 4, 8, -1 },     [F_SUS2] = { 0, 1, 4, -1 },        [F_SUS4] = { 0, 3, 4, -1 },
    [F_6]    = { 0, 2, 4, 5, -1 },     [F_11]   = { 0, 4, 6, 8, 10, -1 }, [F_5]   = { 0, 4, 7, -1 },
    [F_QRT]  = { 0, 3, 6, 9, -1 },
};

static const struct { int8_t iv[5]; uint8_t n; } XQ[] = {
    { { 0, 4, 7 }, 3 }, { { 0, 3, 7 }, 3 }, { { 0, 2, 7 }, 3 }, { { 0, 5, 7 }, 3 }, { { 0, 7, 12 }, 3 },
    { { 0, 4, 7, 11 }, 4 }, { { 0, 3, 7, 10 }, 4 }, { { 0, 4, 7, 10 }, 4 }, { { 0, 4, 7, 14 }, 4 }, { { 0, 3, 7, 14 }, 4 },
    { { 0, 5, 7, 10 }, 4 }, { { 0, 3, 6, 10 }, 4 }, { { 0, 3, 7, 9 }, 4 }, { { 0, 4, 7, 10, 14 }, 5 },
};

#define P(d, f) { d, F_##f }
#define X(semi, q) { semi, X_##q }
const pack_t PACKS[] = {
    /* pop */
    { "Pop 1",        SC_MAJOR,      { P(0,TRI), P(4,TRI), P(5,TRI), P(3,TRI), P(1,TRI), P(2,TRI), P(4,SUS4), P(0,ADD9) } },
    { "Pop 2",        SC_MAJOR,      { P(0,ADD9), P(3,7), P(5,7), P(4,SUS4), P(1,7), P(2,7), P(3,ADD9), P(4,TRI) } },
    { "Pop 3",        SC_MIXOLYDIAN, { P(0,TRI), P(6,TRI), P(3,TRI), P(4,TRI), P(1,TRI), P(5,TRI), P(0,SUS4), P(3,ADD9) } },
    { "Dance / EDM",  SC_MAJOR,      { P(5,TRI), P(3,TRI), P(0,TRI), P(4,TRI), P(1,TRI), P(2,TRI), P(4,SUS4), P(3,ADD9) } },
    { "K-Pop Anime",  SC_MAJOR,      { P(3,7), P(4,TRI), P(2,7), P(5,TRI), P(1,7), P(4,SUS4), P(0,ADD9), P(2,TRI) } },
    /* emotional */
    { "Sad 1",        SC_MINOR,      { P(0,TRI), P(5,TRI), P(2,TRI), P(6,TRI), P(3,TRI), P(4,TRI), P(5,7), P(0,ADD9) } },
    { "Sad 2",        SC_MINOR,      { P(0,9), P(5,7), P(3,7), P(6,SUS4), P(2,7), P(4,7), P(1,7), P(6,TRI) } },
    { "Sad 3",        SC_MAJOR,      { P(5,7), P(3,7), P(0,ADD9), P(4,SUS4), P(2,7), P(1,9), P(3,6), P(4,TRI) } },
    { "Cinematic 1",  SC_MINOR,      { P(0,TRI), P(5,TRI), P(2,TRI), P(6,TRI), P(3,TRI), P(0,5), P(5,ADD9), P(3,ADD9) } },
    { "Cinematic 2",  SC_HARM_MINOR, { P(0,TRI), P(5,TRI), P(3,TRI), P(4,TRI), P(0,ADD9), P(5,7), P(3,ADD9), P(4,SUS4) } },
    { "Cinematic 3",  SC_LYDIAN,     { P(0,ADD9), P(1,TRI), P(4,SUS2), P(2,TRI), P(5,ADD9), P(0,9), P(4,TRI), P(1,ADD9) } },
    { "Dark Thriller",SC_HARM_MINOR, { P(0,TRI), P(0,7), P(6,7), P(5,TRI), P(3,TRI), P(4,7), P(1,7), P(5,7) } },
    { "Ambient",      SC_LYDIAN,     { P(0,SUS2), P(4,SUS2), P(1,ADD9), P(5,ADD9), P(0,9), P(2,SUS4), P(6,QRT), P(0,QRT) } },
    /* jazz & soul */
    { "Jazz 1",       SC_MAJOR,      { P(1,9), P(4,9), P(0,9), P(5,9), P(2,7), P(3,9), P(6,7), P(4,7) } },
    { "Jazz 2",       SC_HARM_MINOR, { P(1,7), P(4,7), P(0,9), P(3,7), P(5,7), P(0,TRI), P(4,TRI), P(6,7) } },
    { "Jazz 3",       SC_MAJOR,      { P(0,7), P(1,7), P(2,7), P(3,7), P(4,7), P(5,9), P(0,6), P(3,9) } },
    { "Jazz 4",       SC_DORIAN,     { P(0,QRT), P(1,QRT), P(2,QRT), P(3,QRT), P(4,QRT), P(5,QRT), P(6,QRT), P(0,11) } },
    { "Bossa",        SC_MAJOR,      { P(0,6), P(5,7), P(1,9), P(4,9), P(2,7), P(3,9), P(1,7), P(0,9) } },
    { "Bebop",        SC_MAJOR,      { P(1,7), P(4,7), P(0,6), P(5,7), P(2,7), P(3,6), P(6,7), P(4,9) } },
    { "Neo Soul 1",   SC_MAJOR,      { P(0,9), P(2,9), P(5,11), P(1,9), P(4,11), P(3,9), P(3,7), P(5,9) } },
    { "Neo Soul 2",   SC_DORIAN,     { P(0,9), P(3,9), P(6,9), P(2,9), P(4,7), P(1,7), P(0,11), P(3,7) } },
    { "Gospel",       SC_MAJOR,      { P(0,9), P(2,7), P(5,9), P(1,9), P(4,11), P(3,9), P(3,6), P(0,ADD9) } },
    { "Lo-Fi 1",      SC_MAJOR,      { P(0,7), P(5,9), P(1,9), P(4,9), P(3,9), P(2,7), P(5,7), P(4,SUS4) } },
    { "Lo-Fi 2",      SC_MINOR,      { P(0,9), P(2,7), P(5,7), P(4,7), P(3,9), P(6,6), P(1,7), P(0,7) } },
    { "City Pop",     SC_MAJOR,      { P(3,7), P(2,7), P(5,7), P(4,9), P(0,9), P(1,9), P(3,9), P(2,9) } },
    { "Blues",        SC_DORIAN,     { P(0,7), P(3,7), P(4,7), P(0,9), P(3,9), P(6,TRI), P(2,7), P(0,11) } },
    /* retro / electronic */
    { "Vaporwave 1",  SC_MAJOR,      { P(3,7), P(2,7), P(1,9), P(0,9), P(5,9), P(3,9), P(4,ADD9), P(2,9) } },
    { "Vaporwave 2",  SC_LYDIAN,     { P(0,9), P(1,9), P(4,9), P(2,9), P(5,9), P(0,7), P(6,7), P(1,TRI) } },
    { "Synthwave 1",  SC_MINOR,      { P(0,TRI), P(5,TRI), P(2,TRI), P(6,TRI), P(3,TRI), P(4,SUS4), P(0,5), P(5,ADD9) } },
    { "Synthwave 2",  SC_HARM_MINOR, { P(0,ADD9), P(5,7), P(3,7), P(3,TRI), P(4,TRI), P(6,7), P(0,TRI), P(4,7) } },
    { "Synthwave 3",  SC_LYDIAN,     { P(0,TRI), P(1,TRI), P(5,TRI), P(2,TRI), P(0,9), P(4,ADD9), P(4,7), P(6,TRI) } },
    { "Techno 1",     SC_MINOR,      { P(0,7), P(3,7), P(4,7), P(5,7), P(2,7), P(6,7), P(0,9), P(0,11) } },
    { "Techno 2",     SC_DORIAN,     { P(0,9), P(0,11), P(3,9), P(4,9), P(6,SUS4), P(2,9), P(0,QRT), P(1,7) } },
    { "House",        SC_DORIAN,     { P(0,7), P(3,9), P(0,9), P(6,TRI), P(2,7), P(4,7), P(3,7), P(1,7) } },
    { "Disco Funk",   SC_DORIAN,     { P(0,9), P(3,9), P(1,7), P(4,7), P(6,9), P(2,7), P(3,7), P(0,11) } },
    { "Amapiano",     SC_MAJOR,      { P(0,9), P(5,9), P(2,7), P(3,9), P(1,11), P(4,11), P(3,7), P(4,9) } },
    { "Rave",         SC_PHRYGIAN,   { P(0,5), P(1,5), P(2,5), P(3,5), P(5,5), P(6,5), P(0,TRI), P(1,TRI) } },
    { "Metal",        SC_PHRYGIAN,   { P(0,5), P(1,5), P(2,5), P(3,5), P(4,5), P(5,5), P(6,5), P(0,TRI) } },
    { "Trap Dark",    SC_HARM_MINOR, { P(0,TRI), P(5,TRI), P(4,TRI), P(3,TRI), P(0,7), P(6,7), P(1,TRI), P(5,7) } },
    /* world */
    { "Napoli 1",     SC_HARM_MINOR, { P(0,TRI), P(3,TRI), P(4,7), P(5,TRI), P(1,7), P(3,7), P(4,TRI), P(0,ADD9) } },
    { "Napoli 2",     SC_NEAP_MINOR, { P(0,TRI), P(1,TRI), P(3,TRI), P(1,7), P(5,TRI), P(0,SUS4), P(3,7), P(5,7) } },
    { "Flamenco",     SC_HIJAZ,      { P(0,TRI), P(1,TRI), P(3,TRI), P(6,TRI), P(0,7), P(1,7), P(3,7), P(0,SUS4) } },
    { "Middle East",  SC_HIJAZ,      { P(0,TRI), P(1,TRI), P(3,TRI), P(6,TRI), P(0,SUS4), P(1,7), P(0,5), P(3,ADD9) } },
    { "Indian 1",     SC_BHAIRAV,    { P(0,TRI), P(1,TRI), P(3,TRI), P(2,TRI), P(0,5), P(0,SUS4), P(1,7), P(0,7) } },
    { "Indian 2",     SC_DORIAN,     { P(0,TRI), P(3,TRI), P(6,TRI), P(4,TRI), P(2,TRI), P(0,SUS2), P(1,TRI), P(0,5) } },
    { "Japan",        SC_HIRAJOSHI,  { X(0,MIN), X(8,MAJ), X(8,MAJ7), X(7,SUS4), X(0,SUS2), X(0,MADD9), X(7,5), X(0,5) } },
    { "Japan In",     SC_JAPANESE,   { X(5,MIN), X(1,MAJ), X(1,MAJ7), X(0,SUS4), X(5,MADD9), X(5,SUS2), X(0,5), X(5,5) } },
    { "Bali Gamelan", SC_PELOG,      { X(0,MIN), X(8,MAJ), X(8,MAJ7), X(8,SUS4), X(1,SUS2), X(0,5), X(8,5), X(1,5) } },
    { "Afrobeat",     SC_DORIAN,     { P(0,7), P(3,9), P(0,9), P(3,7), P(6,TRI), P(2,TRI), P(4,7), P(1,7) } },
    { "Highlife",     SC_DOM_PENTA,  { X(0,MAJ), X(7,MIN), X(0,7), X(0,SUS2), X(7,SUS4), X(0,ADD9), X(4,M7B5), X(0,9) } },
    { "Ethio Jazz",   SC_EGYPTIAN,   { X(7,MIN), X(10,MAJ), X(0,SUS4), X(5,SUS2), X(7,M7), X(0,7SUS4), X(0,SUS2), X(10,ADD9) } },
    { "Celtic",       SC_MIXOLYDIAN, { P(0,TRI), P(6,TRI), P(3,TRI), P(4,TRI), P(1,TRI), P(0,5), P(0,SUS4), P(6,ADD9) } },
    { "Lydian Dream", SC_LYD_DOM,    { P(0,9), P(1,TRI), P(5,7), P(4,TRI), P(0,7), P(1,7), P(2,TRI), P(0,6) } },
};
const int PACK_COUNT = (int)(sizeof PACKS / sizeof PACKS[0]);

int scale_chord(int scale, int root, int deg, int fl, int voicing, uint8_t *out, char *name)
{
    if (fl < 0 || fl >= F_COUNT) fl = F_TRI;
    int base = scale_degree_offset((uint8_t)scale, deg);
    int8_t iv[6]; int n = 0;
    for (int i = 0; i < 6 && STACK[fl][i] >= 0; i++) {
        int s = scale_degree_offset((uint8_t)scale, deg + STACK[fl][i]) - base;
        if (n && s <= iv[n - 1]) s += 12;               /* keep stacking upward */
        iv[n++] = (int8_t)s;
    }
    int croot = ((root + base) % 12 + 12) % 12;
    if (name) {
        uint8_t rp[6];                                  /* name from root position */
        for (int i = 0; i < n; i++) rp[i] = (uint8_t)(48 + croot + iv[i]);
        chord_name(rp, n, name);
        if (fl == F_QRT) { strcpy(name, NOTE_NAMES[croot]); strcat(name, " 4ths"); }
    }
    return voice_chord(croot, iv, n, voicing, out);
}

int pack_chord(int pack, int pad, int root, int voicing, uint8_t *out, char *name)
{
    const pack_chord_t *c = &PACKS[pack].ch[pad & 7];
    if (c->fl < 0x80) return scale_chord(PACKS[pack].scale, root, c->deg, c->fl, voicing, out, name);
    int q = c->fl - 0x80, croot = (root + c->deg) % 12;
    if (name) {
        uint8_t rp[5];
        for (int i = 0; i < XQ[q].n; i++) rp[i] = (uint8_t)(48 + croot + XQ[q].iv[i]);
        chord_name(rp, XQ[q].n, name);
    }
    return voice_chord(croot, XQ[q].iv, XQ[q].n, voicing, out);
}
