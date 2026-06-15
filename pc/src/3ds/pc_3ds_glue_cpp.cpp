/* pc_3ds_glue_cpp.cpp - C++ symbols the game references that the decomp never
 * defines (or defines only in an SDL/GL path excluded on 3DS). */
#include "JSystem/JUtility/JUTFont.h"

/* JUTRomFont's font header: not used until text rendering is wired up; provide
 * the storage so the link resolves. */
OSFontHeader* JUTRomFont::spFontHeader_ = nullptr;
