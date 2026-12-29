#ifndef TEXT_H
#define TEXT_H

#include "raylib.h"

// Smooth text with a soft dark edge, so it can be read against any sky. It appears at the next TextShow.
void TextLoad(void); // needs an open window
void TextUnload(void);
void TextDraw(const char *text, float x, float y, float size, Color color);     // from its top left
void TextCentered(const char *text, float x, float y, float size, Color color); // around its middle
void TextShow(void); // over everything drawn so far

#endif
