/*
 * Tests for the ELIZA script loader and the runtime engine.
 *
 * Everything here is deterministic: reassembly rules cycle by a counter and the
 * MEMORY rule is chosen by the SLIP hash of the last input word, so exact
 * output can be asserted. Several cases reproduce traces printed in
 * Weizenbaum's 1966 CACM paper.
 *
 * Run from the repo root -- script paths are relative.
 */
#include "eliza.h"
#include "test.h"
#include <stdio.h>
#include <string.h>

#define SCRIPT "scripts/doctor.txt"
#define TINY "tests/fixtures/tiny.txt"

/* ---------------- helpers ---------------- */

static KeywordEntry *kw(ElizaScript *s, const char *name) {
    Pair *p = hash_table_get(s->keyword_table, (char *)name);
    return p ? (KeywordEntry *)p->value : NULL;
}

static int span_is(Span s, int start, int end) {
    return s.start == start && s.end == end;
}

/* ================= script loading ================= */

static int test_script_loads(void) {
    ElizaScript s;
    TEST_ASSERT_TRUE(eliza_init(&s, SCRIPT));
    TEST_ASSERT_TRUE(s.none_entry != NULL);
    TEST_ASSERT_TRUE(s.keyword_table->size > 0);
    TEST_ASSERT_EQUAL_INT(1, (int)s.memory_table->size);
    eliza_cleanup(&s);
    return 0;
}

// The opening remark is copied verbatim from the script, two spaces and all.
static int test_start_message(void) {
    ElizaScript s;
    TEST_ASSERT_TRUE(eliza_init(&s, SCRIPT));
    TEST_ASSERT_EQUAL_STRING("HOW DO YOU DO.  PLEASE TELL ME YOUR PROBLEM",
                             s.start_message);
    eliza_cleanup(&s);
    return 0;
}

static int test_keyword_metadata(void) {
    ElizaScript s;
    TEST_ASSERT_TRUE(eliza_init(&s, SCRIPT));

    KeywordEntry *my = kw(&s, "MY"); // (MY = YOUR 2 ...)
    TEST_ASSERT_TRUE(my != NULL);
    TEST_ASSERT_EQUAL_INT(2, my->metadata.rank);
    TEST_ASSERT_EQUAL_STRING("YOUR", my->metadata.substitution);

    KeywordEntry *mom = kw(&s, "MOM"); // (MOM = MOTHER DLIST(/ FAMILY))
    TEST_ASSERT_TRUE(mom != NULL);
    TEST_ASSERT_EQUAL_STRING("MOTHER", mom->metadata.substitution);
    TEST_ASSERT_EQUAL_INT(1, mom->metadata.num_tags);
    TEST_ASSERT_EQUAL_STRING("FAMILY", mom->metadata.tags[0]);

    KeywordEntry *comp = kw(&s, "COMPUTER"); // (COMPUTER 50 ...)
    TEST_ASSERT_TRUE(comp != NULL);
    TEST_ASSERT_EQUAL_INT(50, comp->metadata.rank);

    eliza_cleanup(&s);
    return 0;
}

/*
 * "(MACHINE 50 (=COMPUTER))" is a keyword-level reference: no decomposition
 * rules of its own, just a link. It used to be stored as a Decomposition with a
 * NULL pattern, which matched only empty input and so never fired.
 */
static int test_keyword_level_link(void) {
    ElizaScript s;
    TEST_ASSERT_TRUE(eliza_init(&s, SCRIPT));

    KeywordEntry *m = kw(&s, "MACHINE");
    TEST_ASSERT_TRUE(m != NULL);
    TEST_ASSERT_TRUE(m->decomposition_list == NULL);
    TEST_ASSERT_EQUAL_STRING("COMPUTER", m->link_keyword);

    eliza_cleanup(&s);
    return 0;
}

// "(=WHAT)" as a reassembly keeps its target out of the template.
static int test_goto_reassembly_shape(void) {
    ElizaScript s;
    TEST_ASSERT_TRUE(eliza_init(&s, SCRIPT));

    bool found = false;
    KeywordEntry *e = kw(&s, "REMEMBER");
    TEST_ASSERT_TRUE(e != NULL);
    for (Decomposition *d = e->decomposition_list; d && !found; d = d->next) {
        for (Reassembly *r = d->reassembly_list; r; r = r->next) {
            if (r->kind == REASSEMBLY_GOTO) {
                TEST_ASSERT_TRUE(r->pattern == NULL);
                TEST_ASSERT_TRUE(r->goto_keyword != NULL);
                found = true;
                break;
            }
        }
    }
    TEST_ASSERT_TRUE(found);

    eliza_cleanup(&s);
    return 0;
}

static int test_rejects_bad_scripts(void) {
    ElizaScript s;
    // eliza_init cleans up after itself on failure; do not call eliza_cleanup.
    TEST_ASSERT_TRUE(!eliza_init(&s, "tests/fixtures/no_none.txt"));
    TEST_ASSERT_TRUE(!eliza_init(&s, "tests/fixtures/bad_tag.txt"));
    return 0;
}

/* ================= matching & reassembly ================= */

/*
 * ELIZA numbers every constituent. For "(0 YOUR 0)" the reassembly
 * "(IS IT IMPORTANT TO YOU THAT 2 3)" refers to the literal YOUR as 2.
 */
static int test_all_constituents_numbered(void) {
    ElizaScript s;
    TEST_ASSERT_TRUE(eliza_init(&s, SCRIPT));

    KeywordEntry *my = kw(&s, "MY");
    // Second decomposition of MY is the plain "(0 YOUR 0)".
    Decomposition *d = my->decomposition_list->next;
    TEST_ASSERT_TRUE(d != NULL);

    char *words[] = {"I", "HATE", "YOUR", "STUPID", "HAT"};
    Span spans[ELIZA_MAX_SPANS];
    int n = 0;
    TEST_ASSERT_TRUE(match_decomposition_pattern(d->pattern, words, 5, spans,
                                                 &n, ELIZA_MAX_SPANS));
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_TRUE(span_is(spans[0], 0, 2)); // I HATE
    TEST_ASSERT_TRUE(span_is(spans[1], 2, 3)); // YOUR  <- the literal
    TEST_ASSERT_TRUE(span_is(spans[2], 3, 5)); // STUPID HAT

    eliza_cleanup(&s);
    return 0;
}

/*
 * Weizenbaum's worked DLIST example [CACM p.41]: "(0 YOUR 0 (/FAMILY) 0)" over
 * "CONSIDER YOUR AGED MOTHER AS WELL AS ME" isolates MOTHER as constituent 4.
 * The literal word FAMILY must NOT match -- that was the old behaviour.
 */
static int test_dlist_matches_class_not_tag_name(void) {
    ElizaScript s;
    TEST_ASSERT_TRUE(eliza_init(&s, SCRIPT));

    Decomposition *d = kw(&s, "MY")->decomposition_list; // has the (/FAMILY)
    Span spans[ELIZA_MAX_SPANS];
    int n = 0;

    char *good[] = {"CONSIDER", "YOUR", "AGED", "MOTHER", "AS", "WELL"};
    TEST_ASSERT_TRUE(match_decomposition_pattern(d->pattern, good, 6, spans, &n,
                                                 ELIZA_MAX_SPANS));
    TEST_ASSERT_EQUAL_INT(5, n);
    TEST_ASSERT_TRUE(span_is(spans[3], 3, 4)); // constituent 4 == MOTHER

    char *bad[] = {"CONSIDER", "YOUR", "AGED", "FAMILY", "AS", "WELL"};
    TEST_ASSERT_TRUE(!match_decomposition_pattern(d->pattern, bad, 6, spans, &n,
                                                  ELIZA_MAX_SPANS));

    eliza_cleanup(&s);
    return 0;
}

/* ================= the engine ================= */

// Reply to a single input from a freshly loaded engine, so reassembly counters
// always start from zero.
static char *ask_once(const char *script, const char *input) {
    ElizaEngine e;
    if (!eliza_engine_init(&e, (char *)script))
        return NULL;
    char *r = e.respond(&e, input);
    e.cleanup(&e);
    return r;
}

static int check_reply(const char *script, const char *input,
                       const char *expected) {
    char *got = ask_once(script, input);
    if (!got) {
        printf("\n  (no reply for \"%s\")\n", input);
        return 1;
    }
    int bad = strcmp(expected, got) != 0;
    if (bad)
        printf("\n  input:    \"%s\"\n  expected: \"%s\"\n  got:      \"%s\"\n",
               input, expected, got);
    free(got);
    return bad;
}

// CACM p.40: "You are very helpful" decomposes under "(0 I ARE 0)" (after the
// YOU->I and ARE substitutions) and reassembles to this exactly.
static int test_paper_trace_very_helpful(void) {
    TEST_ASSERT_TRUE(check_reply(SCRIPT, "You are very helpful",
                                 "WHAT MAKES YOU THINK I AM VERY HELPFUL") ==
                     0);
    return 0;
}

// CACM p.39: EVERYBODY outranks I, so the reply is about "everybody", not "I".
static int test_keystack_rank(void) {
    TEST_ASSERT_TRUE(check_reply(SCRIPT, "I know everybody laughed at me",
                                 "REALLY, EVERYBODY") == 0);
    return 0;
}

// "(HOW (=WHAT))" -- HOW has no rules, so control transfers to WHAT.
static int test_keyword_link_transfers(void) {
    TEST_ASSERT_TRUE(check_reply(SCRIPT, "How are you", "WHY DO YOU ASK") == 0);
    return 0;
}

// "Well, my boyfriend made me come here." : no keyword before the comma, so
// "Well," is discarded and MY becomes regnant (and is substituted to YOUR).
static int test_delimiter_drops_leading_clause(void) {
    TEST_ASSERT_TRUE(check_reply(SCRIPT,
                                 "Well, my boyfriend made me come here.",
                                 "YOUR BOYFRIEND MADE YOU COME HERE") == 0);
    return 0;
}

// Reassembly rules cycle so the same input does not always give the same reply.
static int test_reassembly_round_robin(void) {
    ElizaEngine e;
    TEST_ASSERT_TRUE(eliza_engine_init(&e, TINY));

    char *a = e.respond(&e, "hello");
    char *b = e.respond(&e, "hello");
    char *c = e.respond(&e, "hello");
    TEST_ASSERT_EQUAL_STRING("HI THERE", a);
    TEST_ASSERT_EQUAL_STRING("HOW DO YOU DO", b);
    TEST_ASSERT_EQUAL_STRING("HI THERE", c); // wrapped around
    free(a);
    free(b);
    free(c);

    e.cleanup(&e);
    return 0;
}

// No keyword at all falls through to NONE.
static int test_none_fallback(void) {
    TEST_ASSERT_TRUE(check_reply(TINY, "xyzzy plugh", "PLEASE GO ON") == 0);
    return 0;
}

// Substitution happens during the scan, so the reply text carries YOUR.
static int test_substitution_and_dlist_in_engine(void) {
    TEST_ASSERT_TRUE(check_reply(TINY, "my mother is here",
                                 "TELL ME ABOUT YOUR MOTHER.") == 0);
    return 0;
}

/*
 * MEMORY, end to end [CACM p.41]. A memory is laid down when MY is regnant,
 * and recalled on a later keyword-less input -- but only when LIMIT reads 4.
 * LIMIT advances once per response, so the fourth turn is the one.
 * The reply reproduces the exchange printed in the paper.
 */
static int test_memory_end_to_end(void) {
    ElizaEngine e;
    TEST_ASSERT_TRUE(eliza_engine_init(&e, SCRIPT));

    char *r;
    r = e.respond(&e, "Well, my boyfriend made me come here."); // limit 2
    free(r);
    r = e.respond(&e, "xyzzy"); // limit 3, no keyword, no recall yet
    TEST_ASSERT_TRUE(r != NULL);
    TEST_ASSERT_TRUE(strstr(r, "BOYFRIEND") == NULL);
    free(r);
    r = e.respond(&e, "plugh"); // limit 4, no keyword -> recall
    TEST_ASSERT_EQUAL_STRING(
        "DOES THAT HAVE ANYTHING TO DO WITH THE FACT THAT YOUR BOYFRIEND MADE "
        "YOU COME HERE",
        r);
    free(r);

    // The queue held exactly one memory, so the next keyword-less turn at
    // LIMIT 4 falls back to NONE instead.
    for (int i = 0; i < 3; i++) {
        r = e.respond(&e, "xyzzy");
        free(r);
    }
    r = e.respond(&e, "xyzzy");
    TEST_ASSERT_TRUE(r != NULL);
    TEST_ASSERT_TRUE(strstr(r, "BOYFRIEND") == NULL);
    free(r);

    e.cleanup(&e);
    return 0;
}

/*
 * The whole opening conversation printed in the CACM paper (p.36-37),
 * reproduced turn for turn. This is the strongest single check in the suite:
 * it exercises delimiters, substitution, keystack ranking, DLIST classes,
 * reassembly cycling, keyword links and the MEMORY recall all at once, and any
 * one of them regressing shows up as a diverging line.
 */
static int test_paper_conversation(void) {
    static const char *turns[][2] = {
        {"Men are all alike.", "IN WHAT WAY"},
        {"They're always bugging us about something or other.",
         "CAN YOU THINK OF A SPECIFIC EXAMPLE"},
        {"Well, my boyfriend made me come here.",
         "YOUR BOYFRIEND MADE YOU COME HERE"},
        {"He says I'm depressed much of the time.",
         "I AM SORRY TO HEAR YOU ARE DEPRESSED"},
        {"It's true. I am unhappy.",
         "DO YOU THINK COMING HERE WILL HELP YOU NOT TO BE UNHAPPY"},
        {"I need some help, that much seems certain.",
         "WHAT WOULD IT MEAN TO YOU IF YOU GOT SOME HELP"},
        {"Perhaps I could learn to get along with my mother.",
         "TELL ME MORE ABOUT YOUR FAMILY"},
        {"My mother takes care of me.",
         "WHO ELSE IN YOUR FAMILY TAKES CARE OF YOU"},
        {"My father.", "YOUR FATHER"},
        {"You are like my father in some ways.", "WHAT RESEMBLANCE DO YOU SEE"},
        {"You are not very aggressive but I think you don't want me to notice "
         "that.",
         "WHAT MAKES YOU THINK I AM NOT VERY AGGRESSIVE"},
        {"You don't argue with me.", "WHY DO YOU THINK I DON'T ARGUE WITH YOU"},
        {"You are afraid of me.",
         "DOES IT PLEASE YOU TO BELIEVE I AM AFRAID OF YOU"},
        {"My father is afraid of everybody.",
         "WHAT ELSE COMES TO MIND WHEN YOU THINK OF YOUR FATHER"},
        // The memory laid down on turn 3, recalled here because this input has
        // no keyword and LIMIT has come round to 4.
        {"Bullies.", "DOES THAT HAVE ANYTHING TO DO WITH THE FACT THAT YOUR "
                     "BOYFRIEND MADE YOU COME HERE"},
    };

    ElizaEngine e;
    TEST_ASSERT_TRUE(eliza_engine_init(&e, SCRIPT));

    int bad = 0;
    for (unsigned i = 0; i < sizeof(turns) / sizeof(turns[0]); i++) {
        char *got = e.respond(&e, turns[i][0]);
        if (!got || strcmp(turns[i][1], got) != 0) {
            printf("\n  turn %u: \"%s\"\n    expected: %s\n    got:      %s\n",
                   i + 1, turns[i][0], turns[i][1], got ? got : "(null)");
            bad = 1;
        }
        free(got);
    }
    e.cleanup(&e);

    TEST_ASSERT_EQUAL_INT(0, bad);
    return 0;
}

// Punctuation in a template hugs the preceding word; a dash stands alone.
static int test_reassembly_spacing(void) {
    TEST_ASSERT_TRUE(check_reply(TINY, "my hat", "WHY YOUR HAT?") == 0);
    TEST_ASSERT_TRUE(check_reply(SCRIPT, "I know everybody laughed at me",
                                 "REALLY, EVERYBODY") == 0);
    return 0;
}

int main(void) {
    // script loading
    TEST_VERIFY(test_script_loads);
    TEST_VERIFY(test_start_message);
    TEST_VERIFY(test_keyword_metadata);
    TEST_VERIFY(test_keyword_level_link);
    TEST_VERIFY(test_goto_reassembly_shape);
    TEST_VERIFY(test_rejects_bad_scripts);
    // matching & reassembly
    TEST_VERIFY(test_all_constituents_numbered);
    TEST_VERIFY(test_dlist_matches_class_not_tag_name);
    // engine
    TEST_VERIFY(test_paper_trace_very_helpful);
    TEST_VERIFY(test_keystack_rank);
    TEST_VERIFY(test_keyword_link_transfers);
    TEST_VERIFY(test_delimiter_drops_leading_clause);
    TEST_VERIFY(test_reassembly_round_robin);
    TEST_VERIFY(test_none_fallback);
    TEST_VERIFY(test_substitution_and_dlist_in_engine);
    TEST_VERIFY(test_memory_end_to_end);
    TEST_VERIFY(test_reassembly_spacing);
    TEST_VERIFY(test_paper_conversation);

    printf("test_eliza: all %d tests passed\n", tests_run);
    return 0;
}
