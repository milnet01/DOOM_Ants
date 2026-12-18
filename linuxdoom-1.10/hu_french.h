// hu_french.h — the French (AZERTY) chat key map.
//
// With language == french, HU_Responder passes each chat key through
// ForeignTranslation, which swaps the AZERTY letters (A/Q, Z/W, M/;) and
// punctuation for the ones a French keyboard means. Kept here, rather than in
// hu_stuff.c, so tests/hu_french_test.cpp can check it with no HUD and no WAD.
#ifndef HU_FRENCH_H
#define HU_FRENCH_H

static const char frenchKeyMap[128]=
{
    0,
    1,2,3,4,5,6,7,8,9,10,
    11,12,13,14,15,16,17,18,19,20,
    21,22,23,24,25,26,27,28,29,30,
    31,
    ' ','!','"','#','$','%','&','%','(',')','*','+',';','-',':','!',
    '0','1','2','3','4','5','6','7','8','9',':','M','<','=','>','?',
    '@','Q','B','C','D','E','F','G','H','I','J','K','L',',','N','O',
    'P','A','R','S','T','U','V','Z','X','Y','W','^','\\','$','^','_',
    '@','Q','B','C','D','E','F','G','H','I','J','K','L',',','N','O',
    'P','A','R','S','T','U','V','Z','X','Y','W','^','\\','$','^',127
};

// Maps an ASCII key through the table; a key code of 128 or more (arrows,
// function keys) passes through unchanged.
static inline char ForeignTranslation(unsigned char ch)
{
    return ch < 128 ? frenchKeyMap[ch] : ch;
}

#endif
