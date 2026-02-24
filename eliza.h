#ifndef ELIZA_H
#define ELIZA_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "utils.h"

// define keywords handler
// define memory handler
// define DLIST handler
// define decomposition rule
// define reassembly rule

#define MAX_DECOMP 10
#define STACK_SIZE

#define KEYTAB_SIZE 128
/* definition of essential data structures */

// For pattern tokens
typedef enum {
    PATTERN_WILDCARD,  // 0
    PATTERN_LITERAL,   // exact word match
    PATTERN_NUMBER,    // numbered capture
    PATTERN_TAG,       // (/word1 word2)
    PATTERN_OR        // (*word1 word2)
} PatternType;

typedef struct WordList {
    char **items;
    int count;
} WordList;

typedef struct PatternToken {
    PatternType type;
    union {
        int number;
        char *text;
        WordList words; // for TAG or OR
    } data;
    struct PatternToken* next;
    struct PatternToken* prev;
} PatternToken;

// For reassembly
typedef enum {
    REASSEMBLY_PATTERN, // Normal pattern with substitutions
    REASSEMBLY_GOTO,     // =KEYWORD
    REASSEMBLY_NEWKEY,   // NEWKEY
    REASSEMBLY_PRE       // PRE special command
} ReassemblyKind;

typedef struct Reassembly {
    PatternToken *pattern;
    ReassemblyKind kind;
    struct Reassembly *next;
} Reassembly;

typedef struct Decomposition {
    PatternToken *pattern;
    Reassembly *reassembly_list;
    struct Decomposition *next;
} Decomposition;

typedef struct KeywordMetadata {
    char *word;           // keyword text
    char *substitution;   // optional (=word)
    int   rank;           // precedence
    char **tags;          // DLIST tag names, e.g. {"FAMILY","NOUN"}
    int   num_tags;
} KeywordMetadata;

typedef struct KeywordEntry {
    KeywordMetadata metadata;
    Decomposition *decomposition_list;
} KeywordEntry;

// should eliza store buffer for input & output?
// when we parse config we probably have to memcpy tokens into script, not
// pointing? when we process input string, we probably have to store it for
// future response - we have to copy it?
typedef struct ElizaScript {
    char *start_message;
    HashTable *keyword_table; // Keyword rule table + NONE rule
    HashTable *memory_table;  // Memory rule table
    HashTable *tag_to_keywords;   // tag word (char*) -> Vector<KeywordEntry*>
    KeywordEntry *none_entry;   // points to keyword_table["NONE"]
} ElizaScript;

typedef struct ElizaSession {
    ElizaScript *script;

    Deque *keystack;              // per-turn, rebuilt from input
    Queue *memory_queue;          // persists across turns ELIZA's "memory"
    // transient per-turn fields:
    char  *input_raw;
    char **input_words;
    int    num_words;
} ElizaSession;

/*Keyword *keytab[10]; */

/*typedef struct { */
/*    Keyword **array; */
/*    unsigned int top; */
/*    unsigned int capacity; */
/*} Keystack; */

/*/1* Keystack *1/ */
/*/1* create_keystack: dynamically allocates stack *1/ */
/*Keystack *create_keystack(unsigned int capacity) { */
/*    Keystack *stack = (Keystack *)malloc(sizeof(Keystack)); */
/*    stack->array = (Keyword **)malloc(sizeof(Keyword *) * capacity); */
/*    stack->top = -1; */
/*    stack->capacity = capacity; */
/*    return stack; */
/*} */

/*/1* push_top: add element key to stack to top *1/ */
/*void push_top(Keystack *stack, Keyword *key) { */
/*    if (stack->top < stack->capacity - 1) */
/*        stack->array[++stack->top] = key; */
/*    else */
/*        printf("error: stack full, can't push value\n"); */
/*} */

/*/1* push_bottom: add element key to stack to bottom *1/ */
/*void push_bottom(Keystack *stack, Keyword *key) { */
/*    if (stack->top < stack->capacity - 1) { */
/*        for (int i = stack->top; i >= 0; i--) { */
/*            stack->array[i + 1] = stack->array[i]; */
/*        } */
/*        stack->array[0] = key; */
/*        stack->top++; */
/*    } else */
/*        printf("error: stack full, can't push value\n"); */
/*} */

/*/1*pop: erase element from stack *1/ */
/*Keyword *pop(Keystack *stack) { */
/*    if (stack->top >= 0) */
/*        return stack->array[stack->top--]; */
/*    else { */
/*        printf("error: stack empty\n"); */
/*        return NULL; */
/*    } */
/*} */

/*/1* is_empty: check if stack is empty *1/ */
/*bool is_empty(Keystack *stack) { */
/*    return stack->top == -1; */
/*} */

/*/1* free_keystack: release alloated memory *1/ */
/*void free_keystack(Keystack *stack) { */
/*    free(stack->array); */
/*    free(stack); */
/*} */




/******************* Script loading & cleanup *******************/

bool eliza_init(ElizaScript *script, char *file_path);

void eliza_cleanup(ElizaScript *script);
/******************* Session helpers *******************/

// Create a runtime session (keystack + memory queue live here, not in script)
bool eliza_session_init(ElizaSession *sess, ElizaScript *script);
void eliza_session_cleanup(ElizaSession *sess);

/******************* Matching & response generation *******************/
int get_user_input(char *line, int max) {
    if (fgets(line, max, stdin) == NULL)
        return 0;
    return strlen(line);
}

static bool match(PatternToken *pattern, char **input_words, int num_input_words) {
    (void)pattern; (void)input_words; (void)num_input_words;
    return false; // placeholder
}

static void reassemble(Reassembly *rule, char **input_words, int num_input_words, char *output) {
    (void)rule; (void)input_words; (void)num_input_words; (void)output;
    // placeholder
}

#endif // ELIZA_H
