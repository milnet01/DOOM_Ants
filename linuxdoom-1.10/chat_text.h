// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// chat_text.h -- DOOM-0828: typed text as the characters the chat line can show.
//
// The chat font has capitals, digits and ASCII punctuation, and the network sends one
// byte a character. A letter with an accent becomes the plain letter; one from another
// alphabet has no stand-in and is left out.
//
// No SDL, so tests/hu_chat_test.cpp can call it.
//
//-----------------------------------------------------------------------------

#ifndef CHAT_TEXT_H
#define CHAT_TEXT_H

// The code point starting at *text, which moves past it; 0 at the end. SDL hands over
// UTF-8. A byte that starts no valid character counts as one unknown character.
static inline unsigned ChatNextCodePoint (const char** text)
{
    const unsigned char*	s = (const unsigned char *)*text;
    unsigned			c = s[0];
    int				more = c < 0x80 ? 0 : c < 0xC0 ? -1 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    int				i;

    if (!c)
	return 0;
    *text += 1;
    if (more < 0)
	return 0xFFFD;
    if (more)
	c &= 0x3F >> more;
    for (i=1 ; i<=more ; i++)
    {
	if ((s[i] & 0xC0) != 0x80)	// cut short: the 0 at the end stops here too
	    return 0xFFFD;
	c = c<<6 | (s[i] & 0x3F);
	*text += 1;
    }
    return c;
}

// What the chat line shows for code point c, or 0 for nothing.
static inline int ChatCharFor (unsigned c)
{
    // U+00C0 to U+017F, the accented letters of Latin-1 and Latin Extended-A.
    static const char	plain[] =
	"AAAAAAACEEEEIIIIDNOOOOOXOUUUUYTSAAAAAAACEEEEIIIIDNOOOOO/OUUUUYTY"
	"AAAAAACCCCCCCCDDDDEEEEEEEEEEGGGGGGGGHHHHIIIIIIIIIIIIJJKKKLLLLLLL"
	"LLLNNNNNNNNNOOOOOOOORRRRRRSSSSSSSSTTTTTTUUUUUUUUUUUUWWYYYZZZZZZS";

    if (c >= 'a' && c <= 'z')
	return (int)c - 'a' + 'A';
    if (c >= ' ' && c <= '_')
	return (int)c;
    if (c >= 0xC0 && c < 0xC0 + sizeof plain - 1)
	return plain[c - 0xC0];
    switch (c)
    {
      case '`': case 0xB4: case 0x2018: case 0x2019:	return '\'';
      case 0xAB: case 0xBB: case 0x201C: case 0x201D:	return '"';
      case 0x2013: case 0x2014:				return '-';
    }
    return 0;
}

#endif
