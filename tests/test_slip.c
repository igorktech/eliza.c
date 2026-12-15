/*
 * Tests for the two SLIP primitives ELIZA's MEMORY selection depends on.
 *
 * These are fidelity tests, not just sanity checks. ELIZA picks which of the
 * four MEMORY transformations to apply with
 *
 *     slip_hash(slip_last_chunk_as_bcd(last_input_word), 2)
 *
 * so if either function drifts, the engine silently starts choosing different
 * memories and stops reproducing the published transcript. The vectors below
 * come from Weizenbaum's paper and from the recovered MAD-SLIP source
 * (anthay/ELIZA); the octal literals are the 36-bit words the IBM 7094 held.
 */
#include "slip.h"
#include "test.h"
#include <stdio.h>

/* ---------------- slip_hash ---------------- */

// CACM 9(1) p.38 states this one outright: the SLIP HASH of "ALWAYS" taking 7
// bits is 14. It is the only hash value Weizenbaum published, so it is the
// anchor for everything else here.
static int test_hash_published_value(void) {
    TEST_ASSERT_EQUAL_INT(14, slip_hash(0214366217062ULL, 7));
    return 0;
}

// Word vectors recovered from the original source.
static int test_hash_word_vectors(void) {
    TEST_ASSERT_EQUAL_INT(3, slip_hash(0302551256060ULL, 2));       // "HERE"
    TEST_ASSERT_EQUAL_INT(1, slip_hash(0423124626060ULL, 2));       // "KIDS"
    TEST_ASSERT_EQUAL_INT(0, slip_hash(0633144256060ULL, 2));       // "TIME  "
    TEST_ASSERT_EQUAL_INT(0x70EE, slip_hash(0214366217062ULL, 15)); // "ALWAYS"
    TEST_ASSERT_EQUAL_INT(0x252E, slip_hash(0633144256060ULL, 15)); // "TIME  "
    return 0;
}

// Bit-pattern edge cases: all ones, alternating, nibble-striped, zero.
static int test_hash_bit_patterns(void) {
    TEST_ASSERT_EQUAL_INT(0x70, slip_hash(0777777777777ULL, 7));
    TEST_ASSERT_EQUAL_INT(0x7F00, slip_hash(0777777777777ULL, 15));
    TEST_ASSERT_EQUAL_INT(0x46E3, slip_hash(0x555555555ULL, 15));
    TEST_ASSERT_EQUAL_INT(0x7788, slip_hash(0xF0F0F0F0FULL, 15));
    TEST_ASSERT_EQUAL_INT(0, slip_hash(0ULL, 7));
    return 0;
}

/* ---------------- slip_last_chunk_as_bcd ---------------- */

/*
 * The encoding has to be Hollerith, not "the low six bits of the ASCII byte".
 * Under raw ASCII the anchor above comes out as 97 instead of 14, and "HERE"
 * selects MEMORY rule 0 instead of 3 -- which changes the last line of the
 * paper's conversation.
 */
static int test_bcd_matches_7094_words(void) {
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("ALWAYS") == 0214366217062ULL);
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("HERE") == 0302551256060ULL);
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("KIDS") == 0423124626060ULL);
    // Short words are right-padded with spaces to fill the 36-bit word, so
    // "TIME" and "TIME  " must encode identically.
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("TIME") == 0633144256060ULL);
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("TIME  ") == 0633144256060ULL);
    return 0;
}

/*
 * SLIP packs six characters per word, so a string longer than six leaves a
 * PARTIAL final word -- and it is that partial word we hash, not "the last six
 * characters". For a 9-letter word the last chunk is characters 6..8 plus three
 * spaces. Getting this wrong changes the memory chosen for any input ending in
 * a long word.
 */
static int test_bcd_uses_last_chunk_not_last_six(void) {
    // "BOYFRIEND" is 9 characters: chunk boundary at 6, so the last word holds
    // "END" + three spaces -- identical to encoding "END" on its own.
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("BOYFRIEND") ==
                     slip_last_chunk_as_bcd("END"));
    // If it took the last six characters it would equal "FRIEND" instead.
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("BOYFRIEND") !=
                     slip_last_chunk_as_bcd("FRIEND"));
    // Exactly six characters is one full word, no partial chunk.
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("ALWAYS") !=
                     slip_last_chunk_as_bcd("S"));
    return 0;
}

static int test_bcd_empty_string(void) {
    // Six spaces.
    TEST_ASSERT_TRUE(slip_last_chunk_as_bcd("") ==
                     slip_last_chunk_as_bcd("      "));
    return 0;
}

/* ---------------- the two composed ---------------- */

/*
 * The selection the engine actually performs. "HERE" is the last word of
 * "Well, my boyfriend made me come here." once the delimiter rule has trimmed
 * the sentence, and rule 3 is
 *     (0 YOUR 0 = DOES THAT HAVE ANYTHING TO DO WITH THE FACT THAT YOUR 3)
 * which is the reply printed in the paper nine exchanges later.
 */
static int test_memory_rule_selection(void) {
    TEST_ASSERT_EQUAL_INT(3, slip_hash(slip_last_chunk_as_bcd("HERE"), 2));
    return 0;
}

int main(void) {
    TEST_VERIFY(test_hash_published_value);
    TEST_VERIFY(test_hash_word_vectors);
    TEST_VERIFY(test_hash_bit_patterns);
    TEST_VERIFY(test_bcd_matches_7094_words);
    TEST_VERIFY(test_bcd_uses_last_chunk_not_last_six);
    TEST_VERIFY(test_bcd_empty_string);
    TEST_VERIFY(test_memory_rule_selection);

    printf("test_slip: all %d tests passed\n", tests_run);
    return 0;
}
