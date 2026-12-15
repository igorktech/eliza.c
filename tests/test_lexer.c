/*
 * Lexer tests, using the same Config the ELIZA parser uses.
 *
 * The load-bearing case is test_whole_script_lexes: every token of the real
 * Weizenbaum script must scan without a TOKEN_ERROR. Two bugs used to stop it
 * dead a few lines in -- see the comments on the regression tests below.
 *
 * Run from the repo root: the script path is relative.
 */
#include "lexer.h"
#include "test.h"
#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Must mirror the configuration in eliza.c. */
static const char *sl_comments[] = {";"};
static const char *puncts[] = {"=", "-", "(", ")", ",",
                               ".", "*", "/", "!", "?"};
static const char *keywords[] = {"START", "MEMORY", "DLIST",
                                 "NONE",  "NEWKEY", "PRE"};

static bool kw_start(char c) {
    return isalpha(c) || c == '_' || c == '\'';
}
static bool kw_char(char c) {
    return isalnum(c) || c == '_' || c == '\'';
}

static Config make_config(void) {
    Config c = {
        .sl_comments = sl_comments,
        .sl_comments_size = ARRAY_SIZE(sl_comments),
        .ml_comments = NULL,
        .ml_comments_size = 0,
        .puncts = puncts,
        .puncts_size = ARRAY_SIZE(puncts),
        .keywords = keywords,
        .keywords_size = ARRAY_SIZE(keywords),
        .is_keyword_start = kw_start,
        .is_keyword_char = kw_char,
    };
    return c;
}

// Lex `src` and return the first token whose text equals `want`, or a TOKEN_END
// token if there is none.
static LexerToken find_token(const char *src, const char *want) {
    Config c = make_config();
    Lexer l = lexer_create(src, strlen(src), c);
    LexerToken t;
    while (lexer_next(&l, &t)) {
        size_t len = (size_t)(t.end - t.start);
        if (len == strlen(want) && memcmp(t.start, want, len) == 0)
            return t;
    }
    LexerToken none = {
        .id = make_token_id(TOKEN_END, 0), .start = NULL, .end = NULL};
    return none;
}

/*
 * The keyword test used the scanned token's length as the memcmp count, so any
 * proper prefix of a keyword was accepted as that keyword: "ME" became MEMORY.
 * That is not cosmetic -- parse_script dispatches on the MEMORY token id, so
 * "(ME = YOU)" in the script was handed to the MEMORY rule parser.
 */
static int test_keyword_prefix_is_not_a_keyword(void) {
    LexerToken t = find_token("ME NO S D", "ME");
    TEST_ASSERT_EQUAL_INT(TOKEN_SYMBOL, (int)get_token_type(t.id));

    t = find_token("ME NO S D", "NO");
    TEST_ASSERT_EQUAL_INT(TOKEN_SYMBOL, (int)get_token_type(t.id));

    t = find_token("ME NO S D", "S");
    TEST_ASSERT_EQUAL_INT(TOKEN_SYMBOL, (int)get_token_type(t.id));
    return 0;
}

// ...while exact matches must still lex as keywords.
static int test_exact_keywords_still_match(void) {
    LexerToken t = find_token("MEMORY", "MEMORY");
    TEST_ASSERT_EQUAL_INT(TOKEN_KEYWORD, (int)get_token_type(t.id));
    TEST_ASSERT_EQUAL_INT(1, (int)get_token_index(t.id));

    t = find_token("START", "START");
    TEST_ASSERT_EQUAL_INT(TOKEN_KEYWORD, (int)get_token_type(t.id));
    TEST_ASSERT_EQUAL_INT(0, (int)get_token_index(t.id));
    return 0;
}

// A word longer than a keyword must not be mistaken for it either. This case
// also used to read past the end of the 5-byte "NONE" literal.
static int test_longer_word_is_not_a_keyword(void) {
    LexerToken t = find_token("NOBODY", "NOBODY");
    TEST_ASSERT_EQUAL_INT(TOKEN_SYMBOL, (int)get_token_type(t.id));
    return 0;
}

// The apostrophe is a word character: DON'T is one token, not DON + error.
static int test_apostrophe_inside_words(void) {
    LexerToken t = find_token("DON'T WORRY", "DON'T");
    TEST_ASSERT_EQUAL_INT(TOKEN_SYMBOL, (int)get_token_type(t.id));

    // It is also a valid first character, so 'NO' scans as a single symbol.
    t = find_token("WHY 'NO'", "'NO'");
    TEST_ASSERT_EQUAL_INT(TOKEN_SYMBOL, (int)get_token_type(t.id));
    return 0;
}

/*
 * The gate: the entire real script must scan cleanly.
 */
static int test_whole_script_lexes(void) {
    char *source = read_file("scripts/doctor.txt");
    TEST_ASSERT_TRUE(source != NULL); // read_file returns NULL now, not exit()

    Config c = make_config();
    Lexer l = lexer_create(source, strlen(source), c);

    LexerToken t;
    int count = 0;
    int errors = 0;
    while (lexer_next(&l, &t)) {
        count++;
        if (get_token_type(t.id) == TOKEN_ERROR)
            errors++;
    }
    // The final token ends the loop; it must be END, not ERROR.
    if (get_token_type(t.id) == TOKEN_ERROR)
        errors++;

    if (errors || count < 2000)
        printf("\n  scanned %d tokens, %d errors\n", count, errors);
    TEST_ASSERT_EQUAL_INT(0, errors);
    // Sanity floor, not an exact count: the script is ~435 lines and scans to
    // roughly 2600 tokens. Before the lexer fixes this stopped at 22.
    TEST_ASSERT_TRUE(count > 2000);

    free(source);
    return 0;
}

int main(void) {
    TEST_VERIFY(test_keyword_prefix_is_not_a_keyword);
    TEST_VERIFY(test_exact_keywords_still_match);
    TEST_VERIFY(test_longer_word_is_not_a_keyword);
    TEST_VERIFY(test_apostrophe_inside_words);
    TEST_VERIFY(test_whole_script_lexes);

    printf("test_lexer: all %d tests passed\n", tests_run);
    return 0;
}
