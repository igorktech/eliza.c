/*
 * Unit tests for the decomposition matcher.
 *
 * The key invariant under test: ELIZA numbers EVERY decomposition constituent,
 * so a pattern of N terms always yields N spans on a successful match, and
 * reassembly back-reference k resolves to spans[k-1].
 */
#include "eliza.h"
#include "test.h"
#include <stdio.h>
#include <string.h>

// From eliza.c
void free_pattern_token(PatternToken *token);

/* ---------------- pattern-building helpers ---------------- */

// calloc, not malloc: free_pattern_token switches on ->type and frees the
// union payload, so every field has to start zeroed.
static PatternToken *tok_new(PatternType type) {
    PatternToken *t = (PatternToken *)calloc(1, sizeof(PatternToken));
    t->type = type;
    return t;
}

static PatternToken *tok_literal(const char *text) {
    PatternToken *t = tok_new(PATTERN_LITERAL);
    t->data.text = strdup(text);
    return t;
}

static PatternToken *tok_wildcard(void) {
    return tok_new(PATTERN_WILDCARD);
}

static PatternToken *tok_number(int n) {
    PatternToken *t = tok_new(PATTERN_NUMBER);
    t->data.number = n;
    return t;
}

// Chain tokens into a pattern; NULL-terminated varargs would need stdarg, so
// take an explicit array.
static PatternToken *chain(PatternToken **toks, int n) {
    for (int i = 0; i < n; i++) {
        toks[i]->next = (i + 1 < n) ? toks[i + 1] : NULL;
        toks[i]->prev = (i > 0) ? toks[i - 1] : NULL;
    }
    return n ? toks[0] : NULL;
}

static void free_chain(PatternToken *head) {
    while (head) {
        PatternToken *next = head->next;
        free_pattern_token(head);
        head = next;
    }
}

static int span_is(Span s, int start, int end) {
    return s.start == start && s.end == end;
}

/* ---------------- tests ---------------- */

// (0 I 0) over "Hello I am here".
// Three terms => three spans. Non-greedy, so the leading wildcard takes the
// shortest prefix that lets the rest match.
static int test_wildcard_literal_wildcard(void) {
    PatternToken *t[3] = {tok_wildcard(), tok_literal("I"), tok_wildcard()};
    PatternToken *pat = chain(t, 3);
    char *words[] = {"Hello", "I", "am", "here"};

    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(
        match_decomposition_pattern(pat, words, 4, spans, &n, ELIZA_MAX_SPANS));
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_TRUE(span_is(spans[0], 0, 1)); // "Hello"
    TEST_ASSERT_TRUE(
        span_is(spans[1], 1, 2)); // "I"      <- literal is numbered
    TEST_ASSERT_TRUE(span_is(spans[2], 2, 4)); // "am here"

    free_chain(pat);
    return 0;
}

// (3 I 2) over 4 words needs 6 words; must not match.
static int test_numbered_capture_too_long(void) {
    PatternToken *t[3] = {tok_number(3), tok_literal("I"), tok_number(2)};
    PatternToken *pat = chain(t, 3);
    char *words[] = {"Hello", "I", "am", "here"};

    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(!match_decomposition_pattern(pat, words, 4, spans, &n,
                                                  ELIZA_MAX_SPANS));
    free_chain(pat);
    return 0;
}

// (1 I 2) over "Hello I am here" fits exactly.
static int test_numbered_capture_exact(void) {
    PatternToken *t[3] = {tok_number(1), tok_literal("I"), tok_number(2)};
    PatternToken *pat = chain(t, 3);
    char *words[] = {"Hello", "I", "am", "here"};

    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(
        match_decomposition_pattern(pat, words, 4, spans, &n, ELIZA_MAX_SPANS));
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_TRUE(span_is(spans[0], 0, 1));
    TEST_ASSERT_TRUE(span_is(spans[1], 1, 2));
    TEST_ASSERT_TRUE(span_is(spans[2], 2, 4));

    free_chain(pat);
    return 0;
}

// A trailing wildcard may capture nothing; the empty span still occupies a
// numbered slot.
static int test_empty_wildcard_span(void) {
    PatternToken *t[2] = {tok_literal("HI"), tok_wildcard()};
    PatternToken *pat = chain(t, 2);
    char *words[] = {"HI"};

    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(
        match_decomposition_pattern(pat, words, 1, spans, &n, ELIZA_MAX_SPANS));
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_TRUE(span_is(spans[0], 0, 1));
    TEST_ASSERT_TRUE(span_is(spans[1], 1, 1)); // empty

    free_chain(pat);
    return 0;
}

// Matching is case-insensitive.
static int test_case_insensitive(void) {
    PatternToken *t[1] = {tok_literal("you")};
    PatternToken *pat = chain(t, 1);
    char *words[] = {"YOU"};

    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(
        match_decomposition_pattern(pat, words, 1, spans, &n, ELIZA_MAX_SPANS));
    TEST_ASSERT_EQUAL_INT(1, n);

    free_chain(pat);
    return 0;
}

// The matcher must respect the caller's capacity, not a number of its own.
static int test_respects_span_capacity(void) {
    PatternToken *t[3] = {tok_wildcard(), tok_literal("I"), tok_wildcard()};
    PatternToken *pat = chain(t, 3);
    char *words[] = {"Hello", "I", "am", "here"};

    Span spans[2]; // deliberately too small for a 3-term pattern
    int n = 0;
    TEST_ASSERT_TRUE(!match_decomposition_pattern(pat, words, 4, spans, &n, 2));

    free_chain(pat);
    return 0;
}

// Backtracking: (0 YOU 0 YOU 0) against A YOU B YOU C. The first wildcard
// cannot be decided locally.
static int test_backtracking(void) {
    PatternToken *t[5] = {tok_wildcard(), tok_literal("YOU"), tok_wildcard(),
                          tok_literal("YOU"), tok_wildcard()};
    PatternToken *pat = chain(t, 5);
    char *words[] = {"A", "YOU", "B", "YOU", "C"};

    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(
        match_decomposition_pattern(pat, words, 5, spans, &n, ELIZA_MAX_SPANS));
    TEST_ASSERT_EQUAL_INT(5, n);
    TEST_ASSERT_TRUE(span_is(spans[0], 0, 1)); // A
    TEST_ASSERT_TRUE(span_is(spans[1], 1, 2)); // YOU
    TEST_ASSERT_TRUE(span_is(spans[2], 2, 3)); // B
    TEST_ASSERT_TRUE(span_is(spans[3], 3, 4)); // YOU
    TEST_ASSERT_TRUE(span_is(spans[4], 4, 5)); // C

    free_chain(pat);
    return 0;
}

// A pattern must consume the whole input.
static int test_must_consume_all_input(void) {
    PatternToken *t[1] = {tok_literal("HI")};
    PatternToken *pat = chain(t, 1);
    char *words[] = {"HI", "THERE"};

    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(!match_decomposition_pattern(pat, words, 2, spans, &n,
                                                  ELIZA_MAX_SPANS));
    free_chain(pat);
    return 0;
}

int main(void) {
    TEST_VERIFY(test_wildcard_literal_wildcard);
    TEST_VERIFY(test_numbered_capture_too_long);
    TEST_VERIFY(test_numbered_capture_exact);
    TEST_VERIFY(test_empty_wildcard_span);
    TEST_VERIFY(test_case_insensitive);
    TEST_VERIFY(test_respects_span_capacity);
    TEST_VERIFY(test_backtracking);
    TEST_VERIFY(test_must_consume_all_input);

    printf("test_matching: all %d tests passed\n", tests_run);
    return 0;
}
