#ifndef SLIP_H
#define SLIP_H

#include <stdint.h>

/*
 * The two SLIP primitives ELIZA depends on.
 *
 * Weizenbaum's 1966 paper says the MEMORY transformation is "randomly
 * selected". The recovered MAD-SLIP source shows it is not random at all: the
 * rule is chosen by the SLIP HASH of the last word of the user's input. These
 * two functions reproduce that, so memory selection is deterministic and
 * testable.
 */

/*
 * slip_last_chunk_as_bcd(s):
 * SLIP packs a string into 36-bit words of six 6-bit Hollerith characters.
 * This returns the LAST such word: the characters from offset
 * ((len - 1) / 6) * 6 to the end, right-padded with spaces to six.
 *
 * Note this is not "the last six characters" -- for a 7-character string it is
 * the 7th character plus five spaces, because that is what fell into SLIP's
 * final word.
 */
uint64_t slip_last_chunk_as_bcd(const char *s);

/*
 * slip_hash(d, n):
 * The SLIP HASH function: the middle n bits of d squared (a mid-square hash),
 * as computed on the IBM 7094 where only the low 35 bits take part.
 * Requires 0 <= n <= 15.
 */
uint16_t slip_hash(uint64_t d, int n);

#endif // SLIP_H
