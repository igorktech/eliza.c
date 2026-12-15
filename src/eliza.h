#ifndef ELIZA_H
#define ELIZA_H

#include "utils.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DECOMP 10

#define KEYTAB_SIZE 128

/*
 * Recommended capacity for the `spans` array handed to
 * match_decomposition_pattern(). Every decomposition term produces exactly one
 * span (ELIZA numbers all constituents, literals included), so this bounds the
 * number of terms in a single decomposition -- generous for real scripts, where
 * the widest is under 10.
 */
#define ELIZA_MAX_SPANS 32
/* definition of essential data structures */

// For pattern tokens
typedef enum {
    PATTERN_WILDCARD, // 0
    PATTERN_LITERAL,  // exact word match
    PATTERN_NUMBER,   // numbered capture
    PATTERN_TAG,      // (/word1 word2)
    PATTERN_OR        // (*word1 word2)
} PatternType;

typedef struct WordList {
    /*
     * As written in the script: the alternatives for PATTERN_OR, the tag names
     * for PATTERN_TAG. Owned.
     */
    char **items;
    int count;
    /*
     * PATTERN_TAG only: the keyword words belonging to those tag classes,
     * filled in by the post-parse expansion pass from
     * ElizaScript.tag_to_keywords. Owned copies -- the KeywordEntry they came
     * from may be freed first. NULL until expansion runs; an unexpanded TAG
     * matches nothing.
     */
    char **members;
    int num_members;
} WordList;

// Structure to store word spans during pattern matching
typedef struct {
    int start; // start index (inclusive)
    int end;   // end index (exclusive)
} Span;

typedef struct PatternToken {
    PatternType type;
    union {
        int number;
        char *text;
        WordList words; // for TAG or OR
    } data;
    struct PatternToken *next;
    struct PatternToken *prev;
} PatternToken;

// For reassembly
typedef enum {
    REASSEMBLY_PATTERN, // Normal pattern with substitutions
    REASSEMBLY_GOTO,    // =KEYWORD
    REASSEMBLY_NEWKEY,  // NEWKEY
    REASSEMBLY_PRE      // PRE special command
} ReassemblyKind;

typedef struct Reassembly {
    /*
     * REASSEMBLY_PATTERN: the response template.
     * REASSEMBLY_PRE:     the template applied to the input before jumping.
     * REASSEMBLY_GOTO / REASSEMBLY_NEWKEY: NULL.
     */
    PatternToken *pattern;
    /*
     * Target keyword of "(= KEY)". Owned by this struct.
     * Set for REASSEMBLY_GOTO and REASSEMBLY_PRE, NULL otherwise.
     * Kept out of `pattern` so the template and the jump target stay
     * distinguishable at runtime.
     */
    char *goto_keyword;
    ReassemblyKind kind;
    struct Reassembly *next;
} Reassembly;

typedef struct Decomposition {
    PatternToken *pattern;
    Reassembly *reassembly_list;
    /*
     * Index of the reassembly rule to use next. ELIZA cycles through a
     * decomposition's reassemblies so the same input does not always get the
     * same answer; the counter lives on the rule and persists for the session.
     */
    int next_reassembly;
    struct Decomposition *next;
} Decomposition;

typedef struct KeywordMetadata {
    char *word;         // keyword text
    char *substitution; // optional (=word)
    int rank;           // precedence
    char **tags;        // DLIST tag names, e.g. {"FAMILY","NOUN"}
    int num_tags;
} KeywordMetadata;

typedef struct KeywordEntry {
    KeywordMetadata metadata;
    Decomposition *decomposition_list;
    /*
     * Keyword-level reference: "(HOW (=WHAT))" means HOW has no rules of its
     * own and defers to WHAT. Consulted only when no decomposition matched.
     * Owned. NULL when absent.
     */
    char *link_keyword;
} KeywordEntry;

/*
 * ElizaScript contains all the rules and data loaded from the script file.
 * It is shared across sessions.
 */
typedef struct ElizaScript {
    char *start_message;
    HashTable *keyword_table;   // Keyword rule table + NONE rule
    HashTable *memory_table;    // Memory rule table
    HashTable *tag_to_keywords; // tag word (char*) -> Vector<KeywordEntry*>
    KeywordEntry *none_entry;   // points to keyword_table["NONE"]
} ElizaScript;

typedef struct ElizaSession {
    ElizaScript *script;

    Deque *keystack;     // per-turn, rebuilt from input; borrowed KeywordEntry*
    Queue *memory_queue; // persists across turns: ELIZA's "memory" (FIFO)
    /*
     * Weizenbaum's "a certain counting mechanism". LIMIT cycles 1..4, advancing
     * once per response; a stored memory is recalled only when it reads 4.
     */
    int limit;
    // transient per-turn fields:
    char *input_raw;
    char **input_words;
    int num_words;
} ElizaSession;

/******************* Script loading & cleanup *******************/

bool eliza_init(ElizaScript *script, char *file_path);

void eliza_cleanup(ElizaScript *script);
/******************* Session helpers *******************/

// Create a runtime session (keystack + memory queue live here, not in script)
bool eliza_session_init(ElizaSession *sess, ElizaScript *script);
void eliza_session_cleanup(ElizaSession *sess);

/******************* Matching & response generation *******************/

/*
 * match_decomposition_pattern
 * Try to match a decomposition pattern against the input words.
 * Returns true if matched, false otherwise.
 *
 * On success `spans` holds one entry per decomposition term, in order, and
 * `*num_spans` is that count. This is the ELIZA constituent numbering: a
 * reassembly back-reference N resolves to spans[N-1], and literal, TAG and OR
 * terms are numbered just like 0/N captures.
 *
 * `max_spans` is the number of Span slots the caller actually allocated;
 * the matcher never writes past it. Pass ELIZA_MAX_SPANS if unsure.
 */
bool match_decomposition_pattern(PatternToken *pattern, char **input_words,
                                 int num_input_words, Span *spans,
                                 int *num_spans, int max_spans);

/*
 * reassemble_response
 * Build the response text by applying the reassembly rule.
 * Returns the assembled response string (caller must free).
 *
 * Only REASSEMBLY_PATTERN produces text. GOTO / NEWKEY / PRE are control-flow
 * rules that the caller must dispatch on itself (switch on rule->kind before
 * calling); for those this returns NULL, as it does on allocation failure.
 */
char *reassemble_response(Reassembly *rule, char **input_words,
                          int num_input_words, Span *spans, int num_spans);

/******************* Eliza Engine *******************/
typedef struct ElizaEngine ElizaEngine;

// initialize the engine with the given script file. Returns true on success.
bool eliza_engine_init(ElizaEngine *engine, char *script_file);

/*
 * Produce ELIZA's reply to one line of user input.
 * Returns a newly allocated string the caller must free, or NULL on failure.
 * This is the whole pipeline: normalize, scan for keywords, decompose,
 * reassemble. It never reads stdin, which is what makes it testable.
 */
char *eliza_engine_respond(ElizaEngine *engine, const char *input);

/*
 * Run one interactive turn: read a line from stdin and return the reply
 * (caller frees). Returns NULL at EOF.
 */
char *eliza_engine_run(ElizaEngine *engine);

// cleanup the engine and free resources
void eliza_engine_cleanup(ElizaEngine *engine);

/* Definition for the ElizaEngine typedef'd above (no second typedef: C99
 * forbids redefining a typedef name, even to the same type). */
struct ElizaEngine {
    ElizaScript script; // owned by the engine
    ElizaSession session;
    // Method table, wired up by eliza_engine_init.
    bool (*init)(struct ElizaEngine *engine, char *script_file);
    char *(*respond)(struct ElizaEngine *engine, const char *input);
    char *(*run)(struct ElizaEngine *engine);
    void (*cleanup)(struct ElizaEngine *engine);
};

#endif // ELIZA_H
