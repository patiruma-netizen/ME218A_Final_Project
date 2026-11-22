/* 
 * File:   FontStuff.h
 * Author: Ed
 *
 * Created on July 14, 2021, 4:59 PM
 */

#ifndef FONTSTUFF_H
#define	FONTSTUFF_H

#ifdef	__cplusplus
extern "C" {
#endif

#include <stdint.h>

// 5x7 font: each character is 5 pixels wide plus a 1-column gap on its right
#define FONT_CHAR_WIDTH 6 // columns to scroll per character
#define FONT_HEIGHT     7 // rows used by each character (row 0 = top)

uint8_t getFontLine(unsigned char data, int line_num);
// One column of a character for smooth scrolling: col 0-4 = glyph columns
// (left to right), col 5 = the blank gap. Bit 0 = top row.
uint8_t getFontColumn(unsigned char data, uint8_t col);


#ifdef	__cplusplus
}
#endif

#endif	/* FONTSTUFF_H */

