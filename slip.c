#include "slip.h"
#include <string.h>

/*
 * Hollerith / BCD character encoding of the IBM 7094, indexed by 6-bit code.
 * Table from https://github.com/anthay/ELIZA (doc/Eliza_part_3.md); the
 * original is given in octal.
 */
static const char bcd[64] = {
    '0',  '1',  '2',  '3',  '4',  '5',  '6',  '7',  '8',  '9',  '\0', '=', '\'',
    '\0', '\0', '\0', '+',  'A',  'B',  'C',  'D',  'E',  'F',  'G',  'H', 'I',
    '\0', '.',  ')',  '\0', '\0', '\0', '-',  'J',  'K',  'L',  'M',  'N', 'O',
    'P',  'Q',  'R',  '\0', '$',  '*',  '\0', '\0', '\0', ' ',  '/',  'S', 'T',
    'U',  'V',  'W',  'X',  'Y',  'Z',  '\0', ',',  '(',  '\0', '\0', '\0'};

static uint8_t ascii_to_6bit_hollerith(char c) {
    for (int i = 0; i < 64; i++) {
        if (bcd[i] == c)
            return (uint8_t)i;
    }
    // Not in the Hollerith set, so we are not reproducing an original 1966
    // conversation anyway; any stable encoding will do.
    return (uint8_t)(c & 0x3F);
}

uint64_t slip_last_chunk_as_bcd(const char *s) {
    uint64_t result = 0;
    size_t len = s ? strlen(s) : 0;
    size_t start = len ? ((len - 1) / 6) * 6 : 0;

    int count = 0;
    for (size_t i = start; i < len; i++, count++) {
        result <<= 6;
        result |= ascii_to_6bit_hollerith(s[i]);
    }
    while (count++ < 6) {
        result <<= 6;
        result |= ascii_to_6bit_hollerith(' ');
    }
    return result;
}

uint16_t slip_hash(uint64_t d, int n) {
    if (n < 0)
        n = 0;
    if (n > 15)
        n = 15;

    d &= 0x7FFFFFFFFULL; // the 7094 squares only the low 35 magnitude bits
    d *= d;              // unsigned overflow wraps, which is what we want
    d >>= 35 - n / 2;    // bring the middle n bits down
    return (uint16_t)(d & (((uint64_t)1 << n) - 1));
}
