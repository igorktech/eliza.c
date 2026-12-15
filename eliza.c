#include "eliza.h"
#include "lexer.h"
#include "slip.h"
#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h> /* strcasecmp */

const char *sl_comments[] = {";"};

const char *puncts[] = {"=", "-", "(", ")", ",", ".", "*", "/", "!", "?"};
// DLIST is a mechanism to create tags from the keywords
const char *keywords[] = {"START", "MEMORY", "DLIST", "NONE", "NEWKEY", "PRE"};

// The apostrophe is part of a word, not punctuation: the script contains 40 of
// them, including the keyword names (YOU'RE = I'M) and (I'M = YOU'RE). It is
// both a start and a continuation character so that 'NO' lexes as one symbol.
bool custom_is_keyword_start(char c) {
    return isalpha(c) || c == '_' || c == '\'';
}

bool custom_is_keyword_char(char c) {
    return isalnum(c) || c == '_' || c == '\'';
}

const Config config = {
    .sl_comments = sl_comments,
    .sl_comments_size = ARRAY_SIZE(sl_comments),
    .ml_comments = NULL,
    .ml_comments_size = 0,
    .puncts = puncts,
    .puncts_size = ARRAY_SIZE(puncts),
    .keywords = keywords,
    .keywords_size = ARRAY_SIZE(keywords),
    .is_keyword_start = custom_is_keyword_start,
    .is_keyword_char = custom_is_keyword_char,
};

typedef struct DecomposedText {
    char *original_text;
    char **parts;
    int num_parts;
} DecomposedText;

typedef struct Parser {
    Lexer *lexer;
    LexerToken prev;
    LexerToken cur;
    bool had_error;
    char *error_message;
} Parser;

typedef enum {
    PARSE_SUCCESS,
    PARSE_FILE_ERROR,
    PARSE_SYNTAX_ERROR
} ParseResult;

/******************* Small helpers *******************/

/*
 * Copy the half-open range [start, end) into a fresh NUL-terminated string.
 * Used instead of strdup/strndup so the file needs no feature-test macros.
 */
static char *dup_range(const char *start, const char *end) {
    if (!start || !end || end < start)
        return NULL;
    size_t len = (size_t)(end - start);
    char *s = (char *)malloc(len + 1);
    if (!s)
        return NULL;
    memcpy(s, start, len);
    s[len] = '\0';
    return s;
}

static char *dup_cstr(const char *s) {
    if (!s)
        return NULL;
    return dup_range(s, s + strlen(s));
}

/******************* Parser functions *******************/

static void append_ptoken(PatternToken **head, PatternToken *new_token) {
    if (!new_token)
        return;
    new_token->next = NULL;
    if (!*head) {
        *head = new_token;
        new_token->prev = NULL;
        return;
    }
    PatternToken *current = *head;
    while (current->next)
        current = current->next;
    current->next = new_token;
    new_token->prev = current;
}

static Decomposition *create_decomposition(void) {
    return (Decomposition *)calloc(1, sizeof(Decomposition));
}

static void append_decomposition(KeywordEntry *entry, Decomposition *decomp) {
    if (!entry || !decomp)
        return;
    decomp->next = NULL;
    if (!entry->decomposition_list) {
        entry->decomposition_list = decomp;
        return;
    }
    Decomposition *current = entry->decomposition_list;
    while (current->next)
        current = current->next;
    current->next = decomp;
}

static Reassembly *create_reassembly(void) {
    return (Reassembly *)calloc(1, sizeof(Reassembly));
}

static void append_reassembly(Decomposition *decomp, Reassembly *reasm) {
    if (!decomp || !reasm)
        return;
    reasm->next = NULL;
    if (!decomp->reassembly_list) {
        decomp->reassembly_list = reasm;
        return;
    }
    Reassembly *current = decomp->reassembly_list;
    while (current->next)
        current = current->next;
    current->next = reasm;
}

/******************* PatternToken free *******************/

void free_pattern_token(PatternToken *token); // forward

static void free_pattern_list(PatternToken *t) {
    while (t) {
        PatternToken *n = t->next;
        free_pattern_token(t);
        t = n;
    }
}

static void free_reassembly(Reassembly *reasm) {
    while (reasm) {
        Reassembly *next = reasm->next;
        free_pattern_list(reasm->pattern);
        free(reasm->goto_keyword);
        free(reasm);
        reasm = next;
    }
}

static void free_decomposition(Decomposition *decomp) {
    while (decomp) {
        Decomposition *next = decomp->next;
        free_pattern_list(decomp->pattern);
        free_reassembly(decomp->reassembly_list);
        free(decomp);
        decomp = next;
    }
}

/******************* Core parser primitives *******************/

// Check if the current token is the expected token
static bool parser_check(Parser *parser, uint64_t id) {
    return parser->cur.id == id;
}

static LexerToken parser_peek(Parser *parser) { // make it static
    return parser->cur;
}

static bool parser_is_tok(Parser *p, LexerTokenType ttype, uint32_t idx) {
    return p->cur.id == make_token_id(ttype, idx);
}

static bool parser_is_type(Parser *p, LexerTokenType ttype) {
    return (get_token_type(p->cur.id) == ttype);
}

static void parser_advance(Parser *parser) {
    parser->prev = parser->cur;
    lexer_next(parser->lexer, &parser->cur);
}

/*
 * Snapshot / rewind for the one-token lookaheads below.
 *
 * Restoring parser->prev and parser->cur is NOT enough: parser_advance also
 * pulled a token out of the lexer, and the lexer cursor does not move back on
 * its own. Rolling back with only the two token copies left the lexer one
 * token ahead, so the next parser_advance skipped a token entirely -- e.g.
 * "((0) ...)" lost its inner '(' and failed with "Expected ( at start of
 * decomposition pattern". The lexer's whole state has to travel with them.
 */
typedef struct ParserState {
    LexerState lexer_state;
    LexerToken prev;
    LexerToken cur;
} ParserState;

static ParserState parser_save(Parser *p) {
    ParserState st;
    st.lexer_state = p->lexer->state;
    st.prev = p->prev;
    st.cur = p->cur;
    return st;
}

static void parser_restore(Parser *p, ParserState st) {
    p->lexer->state = st.lexer_state;
    p->prev = st.prev;
    p->cur = st.cur;
}

// Correct match function
static bool parser_match(Parser *parser, uint64_t id) {
    if (parser_check(parser, id)) {
        parser_advance(parser); // Consume the token and advance.
        return true;
    }
    return false;
}

// Expected token, if matches consume and return true, else false
static bool parser_expect(Parser *p, uint64_t id, const char *msg) {
    if (!parser_match(p, id)) {
        p->had_error = true;
        p->error_message = (char *)msg;
        return false;
    }
    return true;
}

/******************* Slice integer parsing (no atoi on non-NUL slices)
 * *******************/

static bool parse_int_slice(const char *start, const char *end, int *out) {
    if (!start || !end || end <= start)
        return false;
    int v = 0;
    for (const char *p = start; p < end; ++p) {
        unsigned char c = (unsigned char)*p;
        if (!isdigit(c))
            return false;
        int d = c - '0';
        // Check *before* the arithmetic: doing it afterwards is already UB on
        // any platform where the accumulator can overflow.
        if (v > (INT_MAX - d) / 10)
            return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}

/******************* PatternToken constructors *******************/

// Rule token management (scalar tokens)
static PatternToken *create_pattern_token(PatternType type, const char *start,
                                          const char *end) {
    if (!start || !end || end < start)
        return NULL;

    PatternToken *token = (PatternToken *)calloc(1, sizeof(PatternToken));
    if (!token)
        return NULL;

    token->type = type;
    token->next = NULL;
    token->prev = NULL;

    if (type == PATTERN_NUMBER) {
        int n = 0;
        if (!parse_int_slice(start, end, &n)) {
            free(token);
            return NULL;
        }
        token->data.number = n;
        return token;
    }

    if (type == PATTERN_LITERAL) {
        token->data.text = dup_range(start, end);
        if (!token->data.text) {
            free(token);
            return NULL;
        }
        return token;
    }

    // WILDCARD has no payload; TAG/OR are created by the list ctor.
    free(token);
    return NULL;
}

static PatternToken *create_wildcard_token(void) {
    PatternToken *token = (PatternToken *)calloc(1, sizeof(PatternToken));
    if (!token)
        return NULL;
    token->type = PATTERN_WILDCARD;
    return token;
}

/*
 * Numeric term in a *decomposition* context.
 *
 * ELIZA semantics: "0" means "any number of words" (wildcard), while "n" means
 * "exactly n words". This rewrite is only valid here -- in a reassembly
 * template a number is a 1-based back-reference to a captured span, so it must
 * never be turned into a wildcard (that is why create_pattern_token itself
 * stays neutral).
 */
static PatternToken *create_decomp_number_token(const char *start,
                                                const char *end) {
    int n = 0;
    if (!parse_int_slice(start, end, &n))
        return NULL;
    if (n == 0)
        return create_wildcard_token();
    return create_pattern_token(PATTERN_NUMBER, start, end);
}

// Pattern token creation for TAG and OR types (list payload)
static PatternToken *create_pattern_token_list(PatternType type, char **items,
                                               int count) {
    if (type != PATTERN_TAG && type != PATTERN_OR)
        return NULL;
    if (!items || count <= 0)
        return NULL;

    PatternToken *token = (PatternToken *)calloc(1, sizeof(PatternToken));
    if (!token)
        return NULL;

    token->type = type;
    token->next = NULL;
    token->prev = NULL;
    token->data.words.items = items;
    token->data.words.count = count;
    return token;
}

void free_pattern_token(PatternToken *token) {
    if (!token)
        return;

    switch (token->type) {
    case PATTERN_WILDCARD:
    case PATTERN_NUMBER:
        // nothing to free
        break;

    case PATTERN_LITERAL:
        free(token->data.text);
        break;

    case PATTERN_TAG:
    case PATTERN_OR:
        if (token->data.words.items) {
            for (int i = 0; i < token->data.words.count; i++) {
                free(token->data.words.items[i]);
            }
            free(token->data.words.items);
        }
        // TAG only; NULL/0 for OR and for any TAG never expanded.
        if (token->data.words.members) {
            for (int i = 0; i < token->data.words.num_members; i++) {
                free(token->data.words.members[i]);
            }
            free(token->data.words.members);
        }
        break;

    default:
        break;
    }

    free(token);
}
/******************* Start message parsing *******************/

void parse_start_message(Parser *parser, ElizaScript *script) {
    // Called right after we've consumed the opening '('
    // Collect everything up to the matching ')'
    const char *start_message = parser->cur.start;
    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        // check EOF
        if (parser_check(parser, make_token_id(TOKEN_END, 0))) {
            parser->had_error = true;
            parser->error_message = "Unclosed opening reamks: expected ')'";
            return;
        }
        parser_advance(parser);
    }
    const char *end_message = parser->cur.start; // points to ')'
    size_t message_length = (size_t)(end_message - start_message);
    script->start_message = (char *)malloc(message_length + 1);
    if (!script->start_message) {
        parser->had_error = true;
        parser->error_message = "Failed to allocate memory for start message";
        return;
    }
    memcpy(script->start_message, start_message, message_length);
    script->start_message[message_length] = '\0';
    parser_advance(parser); // Consume ')'
}

/******************* Decompose & Reassemble term parsing *******************/
/*
 * Shared implementation for the two bracketed word groups:
 *   '(' '/' word+ ')'  -> PATTERN_TAG
 *   '(' '*' word+ ')'  -> PATTERN_OR
 *
 * On failure this always sets parser->had_error before returning NULL, so the
 * caller can rely on had_error alone to detect a problem (an unflagged NULL
 * used to desync the whole parse).
 */
static PatternToken *parse_word_group(Parser *parser, PatternType type,
                                      uint32_t marker_idx) {
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       (type == PATTERN_TAG)
                           ? "Expected ( at start of TAG pattern"
                           : "Expected ( at start of OR pattern"))
        return NULL;

    // Check next token is the group marker ('/' for TAG, '*' for OR)
    if (!parser_is_tok(parser, TOKEN_PUNCTUATION, marker_idx)) {
        parser->had_error = true;
        parser->error_message = (type == PATTERN_TAG)
                                    ? "Expected / at start of TAG pattern"
                                    : "Expected * at start of OR pattern";
        return NULL;
    }
    parser_advance(parser); // consume '/' or '*'

    int count = 0;
    int capacity = 4;
    char **words = (char **)malloc(sizeof(char *) * (size_t)capacity);
    if (!words) {
        parser->had_error = true;
        parser->error_message = "Failed to allocate memory for group words";
        return NULL;
    }

    // Collect words until ')'
    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        if (!parser_is_type(parser, TOKEN_SYMBOL))
            break;
        if (count >= capacity) {
            int newcap = capacity * 2;
            char **new_words =
                (char **)realloc(words, sizeof(char *) * (size_t)newcap);
            if (!new_words) {
                parser->had_error = true;
                parser->error_message =
                    "Failed to allocate memory for group words";
                goto fail;
            }
            words = new_words;
            capacity = newcap;
        }
        words[count] = dup_range(parser->cur.start, parser->cur.end);
        if (!words[count]) {
            parser->had_error = true;
            parser->error_message = "Failed to allocate memory for group word";
            goto fail;
        }
        count++;
        parser_advance(parser);
    }

    // A group with no words is a script error, not an empty match set.
    if (count == 0) {
        parser->had_error = true;
        parser->error_message = (type == PATTERN_TAG)
                                    ? "TAG group must contain at least one word"
                                    : "OR group must contain at least one word";
        goto fail;
    }

    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                       (type == PATTERN_TAG)
                           ? "Expected ) at end of TAG pattern"
                           : "Expected ) at end of OR pattern"))
        goto fail;

    PatternToken *ptoken = create_pattern_token_list(type, words, count);
    if (!ptoken) {
        parser->had_error = true;
        parser->error_message = "Failed to allocate group pattern token";
        goto fail;
    }
    // Ownership of `words` (and every string in it) moved into `ptoken`.
    return ptoken;

fail:
    for (int i = 0; i < count; i++)
        free(words[i]);
    free(words);
    return NULL;
}

// '(' '/' word+ ')' -> TAG pattern
static PatternToken *parse_tag_group(Parser *parser) {
    return parse_word_group(parser, PATTERN_TAG, 7);
}

// '(' '*' word+ ')' -> OR pattern
static PatternToken *parse_or_group(Parser *parser) {
    return parse_word_group(parser, PATTERN_OR, 6);
}

// decompose_pattern := '(' decompose_terms ')'
// decompose_terms := (decompose_term)+
// decompose_term := NUMBER | WORD | TAG | OR
static PatternToken *parse_decomposition_pattern(Parser *parser) {
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected ( at start of decomposition pattern"))
        return NULL;

    PatternToken *head = NULL;
    PatternToken *ptoken = NULL;

    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        if (parser_is_type(parser, TOKEN_END)) {
            parser->had_error = true;
            parser->error_message =
                "Unclosed decomposition pattern: expected ')'";
            goto fail;
        }

        if (parser_is_type(parser, TOKEN_NUMBER)) {
            // "0" means wildcard here; "n" means exactly n words.
            ptoken =
                create_decomp_number_token(parser->cur.start, parser->cur.end);
            if (!ptoken) {
                parser->had_error = true;
                parser->error_message = "Bad numeric term in decomposition";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_type(parser, TOKEN_SYMBOL)) {
            ptoken = create_pattern_token(PATTERN_LITERAL, parser->cur.start,
                                          parser->cur.end);
            if (!ptoken) {
                parser->had_error = true;
                parser->error_message = "OOM in decomposition pattern";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_tok(parser, TOKEN_PUNCTUATION, 2)) {
            // nested pattern group: '(' '/' ... ')' or '(' '*' ... ')'
            ParserState save = parser_save(parser);
            parser_advance(parser); // consume '(' to peek
            bool is_tag = parser_is_tok(parser, TOKEN_PUNCTUATION, 7);
            bool is_or = parser_is_tok(parser, TOKEN_PUNCTUATION, 6);
            // rewind; the group parsers expect to see the '(' themselves
            parser_restore(parser, save);

            if (!is_tag && !is_or) {
                parser->had_error = true;
                parser->error_message =
                    "Expected / or * after ( in decomposition pattern";
                goto fail;
            }

            ptoken = is_tag ? parse_tag_group(parser) : parse_or_group(parser);
            // A failed group sets had_error; without this check the loop would
            // keep running and clobber the message with a bogus follow-on
            // error.
            if (parser->had_error || !ptoken)
                goto fail;
            append_ptoken(&head, ptoken);
        } else {
            parser->had_error = true;
            parser->error_message = "Unexpected token in decomposition pattern";
            goto fail;
        }
    }
    parser_advance(parser); // consume ')'

    // decompose_terms is (decompose_term)+ -- "()" is not a valid pattern.
    // Left unchecked it would compile into a rule that only fires on empty
    // input.
    if (!head) {
        parser->had_error = true;
        parser->error_message = "Empty decomposition pattern";
        return NULL;
    }
    return head;

fail:
    free_pattern_list(head);
    return NULL;
}

// reassemble_pattern := '(' reassemble_terms ')'
// reassemble_terms := (reassemble_term)+
// reassemble_term := NUMBER | WORD | PUNCTUATION
static PatternToken *parse_reassemble_pattern(Parser *parser) {
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected ( at start of reassembly pattern"))
        return NULL;

    PatternToken *head = NULL;
    PatternToken *ptoken = NULL;

    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        if (parser_is_type(parser, TOKEN_END)) {
            parser->had_error = true;
            parser->error_message = "Unclosed reassembly pattern: expected ')'";
            goto fail;
        }

        if (parser_is_type(parser, TOKEN_SYMBOL)) {
            ptoken = create_pattern_token(PATTERN_LITERAL, parser->cur.start,
                                          parser->cur.end);
            if (!ptoken) {
                parser->had_error = true;
                parser->error_message = "OOM in reassembly pattern";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_type(parser, TOKEN_NUMBER)) {
            // A number here is a 1-based back-reference to a captured span,
            // never a wildcard -- so it keeps PATTERN_NUMBER, and 0 is invalid.
            ptoken = create_pattern_token(PATTERN_NUMBER, parser->cur.start,
                                          parser->cur.end);
            if (!ptoken) {
                parser->had_error = true;
                parser->error_message = "Bad numeric term in reassembly";
                goto fail;
            }
            if (ptoken->data.number < 1) {
                free_pattern_token(ptoken);
                ptoken = NULL;
                parser->had_error = true;
                parser->error_message =
                    "Reassembly back-reference must be >= 1";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_type(parser, TOKEN_PUNCTUATION)) {
            uint32_t pidx = (uint32_t)get_token_index(parser->cur.id);
            // Only allow certain punctuations in reassembly pattern

            // const char *puncts[] = {"=", "-", "(", ")", ",", ".", "*", "/",
            // "!", "?"};
            //  allow: - , . ! ?   ('-' is used as a dash in five templates,
            //  e.g. "(WE WERE DISCUSSING YOU - NOT ME)")
            if (pidx != 1 && pidx != 4 && pidx != 5 && pidx != 8 && pidx != 9) {
                parser->had_error = true;
                parser->error_message =
                    "Unexpected punctuation in reassembly pattern";
                goto fail;
            }
            ptoken = create_pattern_token(PATTERN_LITERAL, parser->cur.start,
                                          parser->cur.end);
            if (!ptoken) {
                parser->had_error = true;
                parser->error_message = "OOM in reassembly pattern";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else {
            parser->had_error = true;
            parser->error_message = "Unexpected token in reassembly pattern";
            goto fail;
        }
    }
    parser_advance(parser); // consume ')'

    // reassemble_terms is (reassemble_term)+ -- "()" produces no response.
    if (!head) {
        parser->had_error = true;
        parser->error_message = "Empty reassembly pattern";
        return NULL;
    }
    return head;

fail:
    free_pattern_list(head);
    return NULL;
}

/*----------------------------------------------------------------------
 * parse_reassembly_rule
 *
 * Grammar:
 *   reassembly_rule := reassemble_pattern | reference | newkey |
 pre_transform_ref
 *   reference := '(' '=' KEYWORD ')'
 *   newkey := '(' 'NEWKEY' ')'
 *   pre_transform_ref := '(' 'PRE' reassemble_pattern reference ')'
 ----------------------------------------------------------------------*/
static void parse_reassembly_rule(Parser *parser, Decomposition *d) {
    if (!parser_is_tok(parser, TOKEN_PUNCTUATION, 2)) {
        parser->had_error = true;
        parser->error_message = "Expected ( at start of reassembly rule";
        return;
    }

    // Peek next token to determine type of reassembly rule
    ParserState save = parser_save(parser);
    parser_advance(parser); // consume '('

    if (parser_is_tok(parser, TOKEN_PUNCTUATION, 0)) { // '=' => reference
        parser_advance(parser);                        // consume '='
        if (!parser_is_type(parser, TOKEN_SYMBOL)) {
            parser->had_error = true;
            parser->error_message = "Expected keyword after '=' in reference";
            return;
        }
        char *key = dup_range(parser->cur.start, parser->cur.end);
        if (!key) {
            parser->had_error = true;
            parser->error_message = "OOM in reference";
            return;
        }
        parser_advance(parser); // consume keyword
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ) at end of reference")) {
            free(key);
            return;
        }
        // Create reassembly rule
        Reassembly *reasm = create_reassembly();
        if (!reasm) {
            parser->had_error = true;
            parser->error_message = "OOM creating reference reassembly";
            free(key);
            return;
        }
        reasm->kind = REASSEMBLY_GOTO;
        reasm->pattern = NULL;
        reasm->goto_keyword = key;
        append_reassembly(d, reasm);
        return;
    }

    if (parser_is_tok(parser, TOKEN_KEYWORD, 4)) { // 'NEWKEY'
        parser_advance(parser);                    // consume 'NEWKEY'
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ) at end of NEWKEY"))
            return;
        // Create reassembly rule
        Reassembly *reasm = create_reassembly();
        if (!reasm) {
            parser->had_error = true;
            parser->error_message = "OOM creating NEWKEY reassembly";
            return;
        }
        reasm->kind = REASSEMBLY_NEWKEY;
        reasm->pattern = NULL;
        append_reassembly(d, reasm);
        return;
    }

    // PRE reassemble_pattern reference
    if (parser_is_tok(parser, TOKEN_KEYWORD, 5)) { // PRE
        parser_advance(parser);                    // consume 'PRE'

        // Parse reassemble_pattern
        PatternToken *pattern = parse_reassemble_pattern(parser);
        if (parser->had_error || !pattern) {
            free_pattern_list(pattern);
            return;
        }

        // Parse reference - expect '(' '=' keyword ')'
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                           "Expected ( at start of reference in PRE"))
            goto pre_fail;
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 0),
                           "Expected = in reference in PRE"))
            goto pre_fail;
        // The keyword check is its own statement: nesting it under the '='
        // expect above meant a well-formed "(= KEY)" never validated KEY at
        // all, so "(= 123)" and even "(= )" sailed through.
        if (!parser_is_type(parser, TOKEN_SYMBOL)) {
            parser->had_error = true;
            parser->error_message =
                "Expected keyword after '=' in reference in PRE";
            goto pre_fail;
        }

        char *key = dup_range(parser->cur.start, parser->cur.end);
        if (!key) {
            parser->had_error = true;
            parser->error_message = "OOM in PRE reference";
            goto pre_fail;
        }
        parser_advance(parser); // consume keyword
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ) at end of reference in PRE")) {
            free(key);
            goto pre_fail;
        }
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ) at end of PRE reassembly rule")) {
            free(key);
            goto pre_fail;
        }

        // Create reassembly rule
        Reassembly *reasm = create_reassembly();
        if (!reasm) {
            parser->had_error = true;
            parser->error_message = "OOM creating PRE reassembly";
            free(key);
            goto pre_fail;
        }
        reasm->kind = REASSEMBLY_PRE;
        reasm->pattern = pattern; // the template only
        // The jump target lives in its own field. Appending it to `pattern`
        // made it indistinguishable from the template's last literal.
        reasm->goto_keyword = key;
        append_reassembly(d, reasm);
        return;

    pre_fail:
        free_pattern_list(pattern);
        return;
    }

    // Otherwise it's a normal reassembly pattern
    // Rewind so parse_reassemble_pattern sees the '('
    parser_restore(parser, save);
    PatternToken *pattern = parse_reassemble_pattern(parser);
    if (parser->had_error || !pattern) {
        free_pattern_list(pattern);
        return;
    }

    // Create reassembly rule
    Reassembly *reasm = create_reassembly();
    if (!reasm) {
        parser->had_error = true;
        parser->error_message = "OOM creating reassembly";
        free_pattern_list(pattern);
        return;
    }
    reasm->kind = REASSEMBLY_PATTERN;
    reasm->pattern = pattern;
    append_reassembly(d, reasm);
}

/******************* Transformation & Decomposition *******************/

// transformation := '(' decompose_pattern reassemble_rule {reassemble_rule} ')'
static void parse_transformation(Parser *parser, KeywordEntry *entry) {
    // Consume '('
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected ( at start of transformation rule"))
        return;

    // Parse decomposition rule
    Decomposition *decomp = create_decomposition();
    if (!decomp) {
        parser->had_error = true;
        parser->error_message = "OOM creating decomposition";
        return;
    }
    decomp->pattern = parse_decomposition_pattern(parser);
    if (parser->had_error || !decomp->pattern) {
        if (!parser->had_error) {
            parser->had_error = true;
            parser->error_message = "Invalid decomposition pattern";
        }
        free_decomposition(decomp);
        return;
    }

    // Parse at least one reassembly rule
    if (!parser_is_tok(parser, TOKEN_PUNCTUATION, 2)) {
        parser->had_error = true;
        parser->error_message =
            "Expected at least one reassembly rule in transformation";
        free_decomposition(decomp);
        return;
    }

    // Parse reassembly rules
    while (parser_is_tok(parser, TOKEN_PUNCTUATION, 2)) {
        parse_reassembly_rule(parser, decomp);
        if (parser->had_error) {
            free_decomposition(decomp);
            return;
        }
    }
    // Consume ')'
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ) at end of transformation rule")) {
        free_decomposition(decomp);
        return;
    }

    append_decomposition(entry, decomp);
}

/******************* Helper *******************/

/*
 * Move the word list out of a TAG token and into the keyword's metadata.
 * Takes ownership of `tag_tok` unconditionally: it is freed on the reject path
 * too, so the caller never has to think about who owns it.
 */
static bool adopt_tags_from_token(KeywordEntry *entry, PatternToken *tag_tok) {
    if (!tag_tok)
        return false;
    if (!entry || tag_tok->type != PATTERN_TAG ||
        tag_tok->data.words.count <= 0 || !tag_tok->data.words.items) {
        free_pattern_token(tag_tok);
        return false;
    }

    // Move ownership (no allocation, no strdup)
    entry->metadata.tags = tag_tok->data.words.items;
    entry->metadata.num_tags = tag_tok->data.words.count;

    // Detach so token destructor won't free moved memory
    tag_tok->data.words.items = NULL;
    tag_tok->data.words.count = 0;

    free_pattern_token(tag_tok);
    return true;
}

static void free_vector_only(void *ptr) {
    Vector *v = (Vector *)ptr;
    if (v)
        vector_destroy(v, NULL);
}

static void register_tags_for_keyword(ElizaScript *script,
                                      KeywordEntry *entry) {
    if (!script || !entry)
        return;
    if (!script->tag_to_keywords)
        return;
    if (!entry->metadata.tags || entry->metadata.num_tags <= 0)
        return;

    for (int i = 0; i < entry->metadata.num_tags; i++) {
        const char *tag_word = entry->metadata.tags[i];
        if (!tag_word || tag_word[0] == '\0')
            continue;

        // Get (or create) the vector for this tag word.
        // hash_table_get returns the Pair, not the value -- casting the pair
        // straight to Vector* made vector_push write through pair->key.
        Pair *slot = hash_table_get(script->tag_to_keywords, (char *)tag_word);
        Vector *v = slot ? (Vector *)slot->value : NULL;
        if (!v) {
            v = vector_create(4);
            if (!v) {
                // OOM; skip registration (or set parser error if you prefer)
                continue;
            }
            // hash_table_add copies the key, so we can pass tag_word directly
            if (hash_table_add(script->tag_to_keywords, (char *)tag_word, v,
                               free_vector_only) != 0) {
                vector_destroy(v, NULL);
                continue;
            }
        }

        // Avoid duplicate pointers (if tag list repeats the same word)
        bool exists = false;
        for (size_t k = 0; k < v->count; k++) {
            if (v->items[k] == entry) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            (void)vector_push(v, entry);
        }
    }
}

static void free_keyword_entry(void *ptr) {
    KeywordEntry *e = (KeywordEntry *)ptr;
    if (!e)
        return;

    // metadata
    free(e->metadata.word);
    free(e->metadata.substitution);
    free(e->link_keyword);

    if (e->metadata.tags) {
        for (int i = 0; i < e->metadata.num_tags; i++) {
            free(e->metadata.tags[i]);
        }
        free(e->metadata.tags);
    }

    // rules
    free_decomposition(e->decomposition_list);

    free(e);
}

/*----------------------------------------------------------------------
 * parse_keyword_rule
 *
 * Grammar:
 *   keyword_rule := '(' keyword rule ')'
 *   keyword := word
 *   rule := '=' substitute_word
 *     | 'DLIST' tags
 *     | ['=' substitute_word]
 *          ['DLIST' tags]
 *          [precedence] (number)
 *          reference
 *     | ['=' substitute_word]
 *          ['DLIST' tags]
 *          [precedence] (number)
 *          transformation {transformation}
 *          [reference]
 *   We assume we've already matched '(' and are on the keyword
 ----------------------------------------------------------------------*/
static void parse_keyword_rule(Parser *p, ElizaScript *script) {
    // '(' already consumed, now on keyword
    LexerToken tok = parser_peek(p);
    // Type check, not an exact-id check: the lexer is free to encode a nonzero
    // index into SYMBOL ids, and every other site here uses parser_is_type.
    if (!parser_is_type(p, TOKEN_SYMBOL)) {
        p->had_error = true;
        p->error_message = "Expected keyword name";
        return;
    }

    // Copy keyword text now (we need it for duplicate check)
    char *key = dup_range(tok.start, tok.end);
    if (!key) {
        p->had_error = true;
        p->error_message = "OOM keyword";
        return;
    }

    // Semantic rule (1): no duplicates
    // If you don't have hash_table_get, see note below.
    if (hash_table_get(script->keyword_table, key) != NULL) {
        p->had_error = true;
        p->error_message = "Duplicate keyword_rule";
        free(key);
        return;
    }

    KeywordEntry *entry = (KeywordEntry *)calloc(1, sizeof(*entry));
    if (!entry) {
        p->had_error = true;
        p->error_message = "OOM keyword entry";
        free(key);
        return;
    }
    entry->metadata.word = key;

    parser_advance(p); // consume keyword

    // Optional '=' substitute_word
    if (parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '='
        parser_advance(p);
        if (!parser_is_type(p, TOKEN_SYMBOL)) {
            p->had_error = true;
            p->error_message = "Expected substitute word after '='";
            free_keyword_entry(entry);
            return;
        }
        entry->metadata.substitution = dup_range(p->cur.start, p->cur.end);
        if (!entry->metadata.substitution) {
            p->had_error = true;
            p->error_message = "OOM substitution";
            free_keyword_entry(entry);
            return;
        }
        parser_advance(p);
    }

    // Optional DLIST tags
    if (parser_is_tok(p, TOKEN_KEYWORD, 2)) { // DLIST
        parser_advance(p);

        PatternToken *tag_tok = parse_tag_group(p); // expects '(' '/' ... ')'
        if (p->had_error || !tag_tok) {
            free_keyword_entry(entry);
            return;
        }

        if (!adopt_tags_from_token(entry, tag_tok)) {
            p->had_error = true;
            p->error_message = "Failed to adopt tags from DLIST";
            free_keyword_entry(entry);
            return;
        }
        // NOTE: tag registration is deliberately deferred until the entry is
        // successfully installed in keyword_table (see the end of this
        // function). Registering here left dangling KeywordEntry* in the tag
        // vectors whenever a later error path freed the entry.
    }

    // Optional precedence integer
    if (parser_is_type(p, TOKEN_NUMBER)) {
        int rank = 0;
        if (!parse_int_slice(p->cur.start, p->cur.end, &rank)) {
            p->had_error = true;
            p->error_message = "Bad precedence integer";
            free_keyword_entry(entry);
            return;
        }
        entry->metadata.rank = rank;
        parser_advance(p);
    }

    // Now either:
    //   A) reference: ( = keyword )   (wrapped in parentheses)
    //   B) transformations: '(' ... ')' { '(' ... ')' } and optional trailing
    //   reference ( = keyword )
    //
    // We detect reference by looking for '(' followed by '='.

    // Parse zero or more transformations until we see a trailing reference or
    // ')'
    while (parser_is_tok(p, TOKEN_PUNCTUATION, 2)) { // '('
        // Lookahead: is this a trailing reference "(= KEY)"?
        ParserState save = parser_save(p);
        parser_advance(p); // consume '(' to peek

        if (parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '=' -> it's a reference
            // rollback so we can parse it properly
            parser_restore(p, save);
            break;
        }

        // rollback and parse transformation
        parser_restore(p, save);

        parse_transformation(p, entry);
        if (p->had_error) {
            free_keyword_entry(entry);
            return;
        }
    }

    // Optional trailing reference: "(= KEYWORD)"
    if (parser_is_tok(p, TOKEN_PUNCTUATION, 2)) { // '('
        ParserState save = parser_save(p);
        parser_advance(p); // '('

        if (parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '='
            parser_advance(p);                        // '='
            if (!parser_is_type(p, TOKEN_SYMBOL)) {
                p->had_error = true;
                p->error_message = "Expected keyword in reference";
                free_keyword_entry(entry);
                return;
            }
            /*
             * Keyword-level reference, e.g. "(HOW (=WHAT))" or
             * "(MACHINE 50 (=COMPUTER))". This is NOT a decomposition: it is
             * the fallback used when none of this keyword's decomposition
             * rules match (and such a keyword usually has none at all).
             * Storing it as a Decomposition with a NULL pattern made it match
             * only empty input, so it never fired.
             */
            char *rkey = dup_range(p->cur.start, p->cur.end);
            if (!rkey) {
                p->had_error = true;
                p->error_message = "OOM in trailing reference";
                free_keyword_entry(entry);
                return;
            }
            if (entry->link_keyword) {
                p->had_error = true;
                p->error_message = "Duplicate reference in keyword rule";
                free(rkey);
                free_keyword_entry(entry);
                return;
            }
            entry->link_keyword = rkey;

            parser_advance(p); // consume keyword
            if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 3),
                               "Expected ')' closing reference")) {
                free_keyword_entry(entry);
                return;
            }
        } else {
            // Not a reference, rollback; it belongs to caller or is a syntax
            // error later
            parser_restore(p, save);
        }
    }

    // Close keyword_rule ')' BEFORE committing the entry, so a malformed rule
    // never ends up installed in the table.
    if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ')' to close keyword rule")) {
        free_keyword_entry(entry);
        return;
    }

    // Insert into table (table owns entry)
    if (hash_table_add(script->keyword_table, entry->metadata.word, entry,
                       free_keyword_entry) != 0) {
        p->had_error = true;
        p->error_message = "Failed to add keyword to table";
        free_keyword_entry(entry);
        return;
    }

    // Only now is `entry` guaranteed to outlive the parse, so it is safe for
    // the tag vectors to hold borrowed pointers to it.
    register_tags_for_keyword(script, entry);
}

/**********************************************************************
 * MEMORY rule structs + parsing
 * BNF:
 *   (MEMORY keyword
 *      ( decompose_terms = reassemble_terms )
 *      ( decompose_terms = reassemble_terms )
 *      ( decompose_terms = reassemble_terms )
 *      ( decompose_terms = reassemble_terms ) )
 *********************************************************************/

typedef struct TransformRule {
    PatternToken *lhs; // decompose_terms
    PatternToken *rhs; // reassemble_terms
} TransformRule;

typedef struct MemoryRule {
    char *keyword;               // keyword after MEMORY
    TransformRule transforms[4]; // exactly 4
} MemoryRule;

static void free_memory_rule(void *ptr) {
    MemoryRule *mr = (MemoryRule *)ptr;
    if (!mr)
        return;

    for (int i = 0; i < 4; i++) {
        free_pattern_list(mr->transforms[i].lhs);
        free_pattern_list(mr->transforms[i].rhs);
    }
    free(mr->keyword);
    free(mr);
}

/* Parse decompose_terms until '=' (numbers, symbols, TAG group, OR group) */
static PatternToken *parse_memory_decompose_terms(Parser *p) {
    PatternToken *head = NULL;
    PatternToken *ptoken = NULL;

    while (!parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '='
        if (parser_is_type(p, TOKEN_END)) {
            p->had_error = true;
            p->error_message = "EOF in MEMORY decompose_terms";
            goto fail;
        }

        if (parser_is_type(p, TOKEN_NUMBER)) {
            // Decomposition context: "0" is a wildcard.
            ptoken = create_decomp_number_token(p->cur.start, p->cur.end);
            if (!ptoken) {
                p->had_error = true;
                p->error_message = "Bad numeric term in MEMORY decompose_terms";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(p);
        } else if (parser_is_type(p, TOKEN_SYMBOL)) {
            ptoken =
                create_pattern_token(PATTERN_LITERAL, p->cur.start, p->cur.end);
            if (!ptoken) {
                p->had_error = true;
                p->error_message = "OOM in MEMORY decompose_terms";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(p);
        } else if (parser_is_tok(p, TOKEN_PUNCTUATION,
                                 2)) { // '(' group (/ or *)
            // Look ahead to decide TAG vs OR
            ParserState save = parser_save(p);
            parser_advance(p); // consume '(' to peek
            bool is_tag = parser_is_tok(p, TOKEN_PUNCTUATION, 7); // '/'
            bool is_or = parser_is_tok(p, TOKEN_PUNCTUATION, 6);  // '*'
            parser_restore(p, save);

            if (!is_tag && !is_or) {
                p->had_error = true;
                p->error_message = "Unexpected '(' in MEMORY decompose_terms";
                goto fail;
            }
            ptoken = is_tag ? parse_tag_group(p) : parse_or_group(p);
            if (p->had_error || !ptoken)
                goto fail;
            append_ptoken(&head, ptoken);
        } else {
            p->had_error = true;
            p->error_message = "Unexpected token in MEMORY decompose_terms";
            goto fail;
        }
    }

    if (!head) {
        p->had_error = true;
        p->error_message = "Empty MEMORY decompose_terms";
        return NULL;
    }
    return head;

fail:
    free_pattern_list(head);
    return NULL;
}

/* Parse reassemble_terms until ')' (symbols, numbers, ',' '.') */
static PatternToken *parse_memory_reassemble_terms(Parser *p) {
    PatternToken *head = NULL;
    PatternToken *ptoken = NULL;

    while (!parser_is_tok(p, TOKEN_PUNCTUATION, 3)) { // ')'
        if (parser_is_type(p, TOKEN_END)) {
            p->had_error = true;
            p->error_message = "EOF in MEMORY reassemble_terms";
            goto fail;
        }

        if (parser_is_type(p, TOKEN_SYMBOL)) {
            ptoken =
                create_pattern_token(PATTERN_LITERAL, p->cur.start, p->cur.end);
            if (!ptoken) {
                p->had_error = true;
                p->error_message = "OOM in MEMORY reassemble_terms";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(p);
        } else if (parser_is_type(p, TOKEN_NUMBER)) {
            // Back-reference, never a wildcard.
            ptoken =
                create_pattern_token(PATTERN_NUMBER, p->cur.start, p->cur.end);
            if (!ptoken) {
                p->had_error = true;
                p->error_message =
                    "Bad numeric term in MEMORY reassemble_terms";
                goto fail;
            }
            if (ptoken->data.number < 1) {
                free_pattern_token(ptoken);
                p->had_error = true;
                p->error_message = "MEMORY back-reference must be >= 1";
                goto fail;
            }
            append_ptoken(&head, ptoken);
            parser_advance(p);
        } else if (parser_is_type(p, TOKEN_PUNCTUATION)) {
            uint32_t idx = (uint32_t)get_token_index(p->cur.id);
            // Same set as parse_reassemble_pattern: - , . ! ?
            // (this used to accept only , and . , which rejected perfectly
            // ordinary memory templates ending in '?')
            if (idx == 1 || idx == 4 || idx == 5 || idx == 8 || idx == 9) {
                ptoken = create_pattern_token(PATTERN_LITERAL, p->cur.start,
                                              p->cur.end);
                if (!ptoken) {
                    p->had_error = true;
                    p->error_message = "OOM in MEMORY reassemble_terms";
                    goto fail;
                }
                append_ptoken(&head, ptoken);
                parser_advance(p);
            } else {
                p->had_error = true;
                p->error_message =
                    "Unexpected punctuation in MEMORY reassemble_terms";
                goto fail;
            }
        } else {
            p->had_error = true;
            p->error_message = "Unexpected token in MEMORY reassemble_terms";
            goto fail;
        }
    }

    if (!head) {
        p->had_error = true;
        p->error_message = "Empty MEMORY reassemble_terms";
        return NULL;
    }
    return head;

fail:
    free_pattern_list(head);
    return NULL;
}

/*
 * parse_memory_rule
 * Called after consuming the outer '(' of the rule, with current token ==
 * KEYWORD MEMORY. It must consume: MEMORY keyword ( ... ) ( ... ) ( ... ) ( ...
 * ) )
 */
static void parse_memory_rule(Parser *p, ElizaScript *script) {
    // consume 'MEMORY'
    parser_advance(p);

    if (!parser_is_type(p, TOKEN_SYMBOL)) {
        p->had_error = true;
        p->error_message = "Expected keyword after MEMORY";
        return;
    }

    char *mem_key = dup_range(p->cur.start, p->cur.end);
    if (!mem_key) {
        p->had_error = true;
        p->error_message = "OOM MEMORY keyword";
        return;
    }
    // A second (MEMORY X) with the same keyword would silently replace the
    // first one inside hash_table_add; reject it instead.
    if (hash_table_get(script->memory_table, mem_key) != NULL) {
        p->had_error = true;
        p->error_message = "Duplicate MEMORY rule for keyword";
        free(mem_key);
        return;
    }
    parser_advance(p);

    MemoryRule *mr = (MemoryRule *)calloc(1, sizeof(*mr));
    if (!mr) {
        p->had_error = true;
        p->error_message = "OOM MemoryRule";
        free(mem_key);
        return;
    }
    mr->keyword = mem_key;

    for (int i = 0; i < 4; i++) {
        if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 2),
                           "Expected '(' starting MEMORY transform")) {
            free_memory_rule(mr);
            return;
        }

        mr->transforms[i].lhs = parse_memory_decompose_terms(p);
        if (p->had_error) {
            free_memory_rule(mr);
            return;
        }

        if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 0),
                           "Expected '=' in MEMORY transform")) {
            free_memory_rule(mr);
            return;
        }

        mr->transforms[i].rhs = parse_memory_reassemble_terms(p);
        if (p->had_error) {
            free_memory_rule(mr);
            return;
        }

        if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ')' closing MEMORY transform")) {
            free_memory_rule(mr);
            return;
        }
    }

    if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ')' closing MEMORY rule")) {
        free_memory_rule(mr);
        return;
    }

    // store under the memory keyword; destructor frees MemoryRule
    if (hash_table_add(script->memory_table, mr->keyword, mr,
                       free_memory_rule) != 0) {
        p->had_error = true;
        p->error_message = "Failed to add MEMORY rule to memory_table";
        // because insertion failed, we still own mr
        free_memory_rule(mr);
        return;
    }
}

/*----------------------------------------------------------------------
 * parse_none_rule
 *
 * Grammar:
 *   '(' 'NONE' '(' '(' '0' ')' reassemble_pattern {reassemble_pattern} ')' ')'
 *
 * Precondition:
 *   - caller consumed outer '('
 *   - parser->cur is the keyword token "NONE"
 ----------------------------------------------------------------------*/
static void parse_none_rule(Parser *parser, ElizaScript *script) {
    // consume 'NONE'
    parser_advance(parser);

    // Expect '('
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected '(' after NONE"))
        return;

    // Expect '('
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected '(' starting (0) in NONE"))
        return;

    // Expect number token "0" exactly (slice-safe)
    if (!parser_is_type(parser, TOKEN_NUMBER) ||
        (parser->cur.end - parser->cur.start) != 1 ||
        parser->cur.start[0] != '0') {
        parser->had_error = true;
        parser->error_message =
            "NONE rule must contain (0) decomposition pattern";
        return;
    }
    parser_advance(parser); // consume 0

    // Expect ')'
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ')' after (0) in NONE"))
        return;

    // Only one NONE rule is meaningful; a second would silently replace the
    // first (and leave script->none_entry pointing at freed memory).
    if (script->none_entry) {
        parser->had_error = true;
        parser->error_message = "Duplicate NONE rule";
        return;
    }

    // Create NONE entry
    KeywordEntry *entry = (KeywordEntry *)calloc(1, sizeof(KeywordEntry));
    if (!entry) {
        parser->had_error = true;
        parser->error_message = "OOM creating NONE entry";
        return;
    }
    entry->metadata.word = dup_cstr("NONE");
    entry->metadata.rank = 0;
    if (!entry->metadata.word) {
        free(entry);
        parser->had_error = true;
        parser->error_message = "OOM creating NONE entry";
        return;
    }

    // Create one decomposition with wildcard pattern
    Decomposition *decomp = create_decomposition();
    if (!decomp) {
        free(entry->metadata.word);
        free(entry);
        parser->had_error = true;
        parser->error_message = "Failed to create NONE decomposition";
        return;
    }

    // Pattern is a bare wildcard: matches anything. Built directly rather than
    // via create_pattern_token(PATTERN_NUMBER, "0", "0" + 1) -- those are two
    // distinct string literal objects, so comparing/subtracting them is UB.
    decomp->pattern = create_wildcard_token();
    if (!decomp->pattern) {
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        parser->had_error = true;
        parser->error_message = "OOM creating NONE wildcard";
        return;
    }

    // Parse one or more reassemble_pattern until we hit ')'
    // reassemble_pattern := '(' reassemble_terms ')'
    int reasm_count = 0;
    while (!parser->had_error && !parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        // Each reassemble_pattern must start with '('
        if (!parser_is_tok(parser, TOKEN_PUNCTUATION, 2)) {
            parser->had_error = true;
            parser->error_message =
                "Expected reassemble_pattern '( ... )' in NONE rule";
            break;
        }

        PatternToken *pat = parse_reassemble_pattern(parser);
        if (parser->had_error || !pat) {
            free_pattern_list(pat);
            if (!parser->had_error) {
                parser->had_error = true;
                parser->error_message = "Invalid reassemble_pattern in NONE";
            }
            break;
        }

        Reassembly *r = create_reassembly();
        if (!r) {
            parser->had_error = true;
            parser->error_message = "OOM creating NONE reassembly";
            // `pat` is not attached to anything yet -- free it here or it
            // leaks.
            free_pattern_list(pat);
            break;
        }
        r->kind = REASSEMBLY_PATTERN; // NONE only has patterns
        r->pattern = pat;
        append_reassembly(decomp, r);
        reasm_count++;
    }

    if (parser->had_error) {
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        return;
    }

    if (reasm_count == 0) {
        // NONE must have at least one reassemble_pattern
        parser->had_error = true;
        parser->error_message =
            "NONE rule must have at least one reassemble_pattern";
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        return;
    }

    // Expect ')' to close the inner list: '(' (0) reassemble_patterns ')'
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ')' to close NONE inner list")) {
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        return;
    }

    // Expect ')' to close the whole NONE rule
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ')' to close NONE rule")) {
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        return;
    }

    // Attach decomposition to entry
    entry->decomposition_list = decomp;

    // Insert into keyword_table. IMPORTANT: the table owns KeywordEntry*.
    if (hash_table_add(script->keyword_table, entry->metadata.word, entry,
                       free_keyword_entry) != 0) {
        parser->had_error = true;
        parser->error_message = "Failed to add NONE to keyword_table";
        // because insertion failed, we still own entry
        free_keyword_entry(entry);
        return;
    }

    // Optional convenience pointer (borrowed, do not free separately):
    script->none_entry = entry;
}

/*----------------------------------------------------------------------
 * validate_script
 *
 * The parse loop deliberately accepts rules in any order, so the ordering
 * constraints from the paper have to be checked once the whole file is in.
 *---------------------------------------------------------------------*/
static bool validate_script(ElizaScript *script, const char **err) {
    if (!script->start_message) {
        *err = "Script has no opening remarks";
        return false;
    }
    if (!script->none_entry) {
        *err = "Script has no NONE rule";
        return false;
    }
    if (!script->memory_table || script->memory_table->size == 0) {
        *err = "Script has no MEMORY rule";
        return false;
    }
    // Every MEMORY rule must name a keyword that actually exists, otherwise
    // the memory it builds can never be triggered.
    for (size_t i = 0; i < script->memory_table->capacity; i++) {
        for (Pair *pr = script->memory_table->tab[i]; pr; pr = pr->next) {
            MemoryRule *mr = (MemoryRule *)pr->value;
            if (!mr || !mr->keyword)
                continue;
            if (hash_table_get(script->keyword_table, mr->keyword) == NULL) {
                *err = "MEMORY rule refers to an undefined keyword";
                return false;
            }
        }
    }
    return true;
}

/*----------------------------------------------------------------------
 * DLIST tag expansion
 *
 * "(MOTHER DLIST(/NOUN FAMILY))" declares that the keyword MOTHER belongs to
 * the NOUN and FAMILY classes. A decomposition term "(/FAMILY)" must then match
 * any member of that class.
 *
 * Membership is resolved once, after the whole script is parsed, so that a
 * decomposition can reference a tag declared by a keyword defined later in the
 * file. Doing it here also keeps the matcher free of any dependency on the
 * script, which makes it testable on hand-built patterns.
 *
 * Members are COPIED, not borrowed: they come from KeywordEntry.metadata.word,
 * and free_keyword_entry frees that before it frees the decompositions of other
 * entries, which the hash table tears down in arbitrary bucket order.
 *---------------------------------------------------------------------*/

static bool tag_members_contains(char **members, int count, const char *w) {
    for (int i = 0; i < count; i++) {
        if (strcasecmp(members[i], w) == 0)
            return true;
    }
    return false;
}

static bool expand_tag_token(ElizaScript *script, PatternToken *tok,
                             const char **err) {
    // Idempotent: re-running the pass must not leak or duplicate.
    if (tok->data.words.members)
        return true;

    // Upper bound: the sum of the class sizes, before dedup.
    int cap = 0;
    for (int i = 0; i < tok->data.words.count; i++) {
        Pair *slot =
            hash_table_get(script->tag_to_keywords, tok->data.words.items[i]);
        if (!slot) {
            // Certainly a typo in the script: nothing declares this tag, so the
            // term could never match and the rule would be silently dead.
            fprintf(stderr, "  unknown DLIST tag: /%s\n",
                    tok->data.words.items[i]);
            *err = "Decomposition refers to an undeclared DLIST tag";
            return false;
        }
        cap += (int)((Vector *)slot->value)->count;
    }
    if (cap <= 0)
        return true; // declared but empty; matches nothing

    char **members = (char **)calloc((size_t)cap, sizeof(char *));
    if (!members) {
        *err = "OOM expanding DLIST tag";
        return false;
    }

    int n = 0;
    for (int i = 0; i < tok->data.words.count; i++) {
        Pair *slot =
            hash_table_get(script->tag_to_keywords, tok->data.words.items[i]);
        Vector *v = (Vector *)slot->value;
        for (size_t k = 0; k < v->count; k++) {
            KeywordEntry *e = (KeywordEntry *)v->items[k];
            if (!e || !e->metadata.word)
                continue;
            // "(/NOUN FAMILY)" would otherwise list MOTHER and FATHER twice.
            if (tag_members_contains(members, n, e->metadata.word))
                continue;
            members[n] = dup_cstr(e->metadata.word);
            if (!members[n]) {
                for (int j = 0; j < n; j++)
                    free(members[j]);
                free(members);
                *err = "OOM expanding DLIST tag";
                return false;
            }
            n++;
        }
    }

    tok->data.words.members = members;
    tok->data.words.num_members = n;
    return true;
}

static bool expand_tags_in_pattern(ElizaScript *script, PatternToken *pat,
                                   const char **err) {
    for (PatternToken *t = pat; t; t = t->next) {
        if (t->type == PATTERN_TAG && !expand_tag_token(script, t, err))
            return false;
    }
    return true;
}

static bool expand_all_dlist_tags(ElizaScript *script, const char **err) {
    // Keyword rules. The NONE entry lives in keyword_table too, so it is
    // covered here.
    for (size_t i = 0; i < script->keyword_table->capacity; i++) {
        for (Pair *pr = script->keyword_table->tab[i]; pr; pr = pr->next) {
            KeywordEntry *e = (KeywordEntry *)pr->value;
            if (!e)
                continue;
            for (Decomposition *d = e->decomposition_list; d; d = d->next) {
                if (!expand_tags_in_pattern(script, d->pattern, err))
                    return false;
            }
        }
    }

    // MEMORY rules: parse_memory_decompose_terms accepts TAG groups too, so
    // skipping these would leave them permanently unmatchable.
    for (size_t i = 0; i < script->memory_table->capacity; i++) {
        for (Pair *pr = script->memory_table->tab[i]; pr; pr = pr->next) {
            MemoryRule *mr = (MemoryRule *)pr->value;
            if (!mr)
                continue;
            for (int k = 0; k < 4; k++) {
                if (!expand_tags_in_pattern(script, mr->transforms[k].lhs, err))
                    return false;
            }
        }
    }

    // Reassembly templates cannot contain TAG terms -- the parsers reject them
    // -- so there is nothing to do there.
    return true;
}

/*----------------------------------------------------------------------
 * parse_script - top-level function
 *
 * The script grammar (simplifyed) is basically:
 *
 *   eliza_script
 *       : opening_remarks    // '(' words ')'
 *         ['START']          // optional
 *         (keyword_rule)+    // one or more
 *         memory_rule        // exactly one
 *         none_rule          // exactly one
 *         ['(' ')']          // optional empty list at end
 *---------------------------------------------------------------------*/
static ParseResult parse_script(ElizaScript *script, char *source) {
    if (!source)
        return PARSE_FILE_ERROR;

    Lexer l = lexer_create(source, strlen(source), config);
    Parser parser;
    memset(&parser, 0, sizeof(Parser));
    parser.lexer = &l;
    parser.had_error = false;

    // Prime the lookahead. Every parser_check/parser_match below assumes
    // parser.cur already holds the next unconsumed token; without this first
    // advance it is still all-zero and the very first match fails.
    parser_advance(&parser);

    // Parse start message
    if (!parser_match(&parser, make_token_id(TOKEN_PUNCTUATION, 2))) {
        parser.had_error = true;
        parser.error_message = "Expected ( for the opening remarks.";
        goto done;
    }

    parse_start_message(&parser, script);
    if (parser.had_error)
        goto done;

    // Parse START keyword
    if (!parser_match(&parser, make_token_id(TOKEN_KEYWORD, 0))) {
        parser.had_error = true;
        parser.error_message = "Expected START keyword";
        goto done;
    }

    // Parse rules (don't follow strict order from paper)
    while (!parser.had_error &&
           !parser_check(&parser, make_token_id(TOKEN_END, 0))) {
        // Check for '('
        // have to consume '(', ensure that inner functions handle this
        if (!parser_match(&parser, make_token_id(TOKEN_PUNCTUATION, 2))) {
            parser.had_error = true;
            parser.error_message = "Expected ( at the beginning of rule";
            break;
        }
        if (parser_check(&parser, make_token_id(TOKEN_PUNCTUATION, 3))) {
            // The grammar allows one optional empty list "()" at the very end.
            parser_advance(&parser); // consume ')'
            if (!parser_check(&parser, make_token_id(TOKEN_END, 0))) {
                parser.had_error = true;
                parser.error_message =
                    "Empty list '()' is only allowed at end of script";
            }
            break;
        }
        if (parser_check(&parser, make_token_id(TOKEN_KEYWORD, 1))) {
            // MEMORY keyword
            parse_memory_rule(&parser, script);
        } else if (parser_check(&parser, make_token_id(TOKEN_KEYWORD, 3))) {
            // NONE keyword
            parse_none_rule(&parser, script);
        } else {
            // Keyword rule
            parse_keyword_rule(&parser, script);
        }
    }

    if (!parser.had_error) {
        const char *verr = NULL;
        // Structural checks first, so their errors win over tag errors.
        if (!validate_script(script, &verr) ||
            !expand_all_dlist_tags(script, &verr)) {
            parser.had_error = true;
            parser.error_message = (char *)verr;
        }
    }

done:
    if (parser.had_error) {
        fprintf(stderr, "Parse error: %s\n",
                parser.error_message ? parser.error_message : "(unknown)");
        return PARSE_SYNTAX_ERROR;
    }

    return PARSE_SUCCESS;
}

/******************* Script loading & cleanup *******************/

bool eliza_init(ElizaScript *script, char *file_path) {
    if (!script || !file_path) {
        fprintf(stderr, "Error: Invalid arguments\n");
        return false;
    }

    memset(script, 0, sizeof(*script));

    script->keyword_table = hash_table_create(KEYTAB_SIZE);
    script->memory_table = hash_table_create(16);
    script->tag_to_keywords = hash_table_create(KEYTAB_SIZE);

    if (!script->keyword_table || !script->memory_table ||
        !script->tag_to_keywords) {
        fprintf(stderr, "Error: Failed to allocate hash tables\n");
        eliza_cleanup(script);
        return false;
    }

    char *source = read_file(file_path);
    if (!source) {
        fprintf(stderr, "Error: Failed to read file\n");
        eliza_cleanup(script);
        return false;
    }

    ParseResult result = parse_script(script, source);
    free(source);

    if (result != PARSE_SUCCESS) {
        eliza_cleanup(script);
        return false;
    }

    return true;
}

void eliza_cleanup(ElizaScript *script) {
    if (!script)
        return;

    // start message
    free(script->start_message);
    script->start_message = NULL;

    // keyword_table owns KeywordEntry*
    if (script->keyword_table) {
        hash_table_destroy(script->keyword_table, free_keyword_entry);
        script->keyword_table = NULL;
    }

    // memory_table owns MemoryRule*
    if (script->memory_table) {
        hash_table_destroy(script->memory_table, free_memory_rule);
        script->memory_table = NULL;
    }

    // tag_to_keywords owns only the vectors/containers (elements are borrowed
    // KeywordEntry*)
    if (script->tag_to_keywords) {
        hash_table_destroy(script->tag_to_keywords, free_vector_only);
        script->tag_to_keywords = NULL;
    }
}

/******************* Session helpers *******************/

// Create a runtime session (keystack + memory queue live here, not in script)
bool eliza_session_init(ElizaSession *sess, ElizaScript *script) {
    if (!sess || !script)
        return false;
    memset(sess, 0, sizeof(*sess));
    sess->script = script;

    sess->keystack = deque_create();
    sess->memory_queue = queue_create();
    if (!sess->keystack || !sess->memory_queue) {
        eliza_session_cleanup(sess);
        return false;
    }
    // LIMIT starts at 1 and is advanced before it is read, so the first
    // response sees 2 -- matching the reference implementation.
    sess->limit = 1;
    return true;
}

void eliza_session_cleanup(ElizaSession *sess) {
    if (!sess)
        return;

    // input buffers (if you allocated them)
    free(sess->input_raw);
    sess->input_raw = NULL;

    if (sess->input_words) {
        for (int i = 0; i < sess->num_words; i++)
            free(sess->input_words[i]);
        free(sess->input_words);
    }
    sess->input_words = NULL;
    sess->num_words = 0;

    if (sess->keystack) {
        deque_destroy(sess->keystack,
                      NULL); // elements are borrowed KeywordEntry*
        sess->keystack = NULL;
    }

    if (sess->memory_queue) {
        queue_destroy(sess->memory_queue, free); // stored strings are owned
        sess->memory_queue = NULL;
    }

    sess->script = NULL;
}

/******************* Matching functions ******************/
/*
 * Helper function to match a single pattern token against a single input word.
 * Returns true if matched, updates pos
 */

static bool match_one_word(PatternToken *tok, const char *w) {
    if (!tok || !w)
        return false;
    if (tok->type == PATTERN_LITERAL) {
        return strcasecmp(w, tok->data.text) == 0;
    }
    if (tok->type == PATTERN_TAG) {
        /*
         * A DLIST term "(/FAMILY)" matches any word belonging to the FAMILY
         * class -- MOTHER, MOM, SISTER... -- NOT the literal word "FAMILY".
         * `members` is filled in by the post-parse expansion pass; an
         * unexpanded tag matches nothing rather than silently falling back to
         * comparing against the tag name.
         */
        for (int i = 0; i < tok->data.words.num_members; i++) {
            const char *s = tok->data.words.members[i];
            if (s && strcasecmp(w, s) == 0)
                return true;
        }
        return false;
    }
    if (tok->type == PATTERN_OR) {
        // "(*WANT NEED)" matches any of the listed words literally.
        for (int i = 0; i < tok->data.words.count; i++) {
            const char *s = tok->data.words.items[i];
            if (s && strcasecmp(w, s) == 0)
                return true;
        }
        return false;
    }
    return false;
}

static bool match_rec(PatternToken *pat, char **words, int n, int pos,
                      Span *spans, int *num_spans, int max_spans) {
    // End of pattern => success only if all input consumed
    if (!pat)
        return pos == n;

    switch (pat->type) {
    case PATTERN_LITERAL:
    case PATTERN_TAG:
    case PATTERN_OR: {
        if (pos >= n)
            return false;
        if (*num_spans >= max_spans)
            return false;
        if (!match_one_word(pat, words[pos]))
            return false;

        // ELIZA numbers EVERY constituent, not just the 0/N captures: for
        // "(0 YOUR 0)" the reassembly "(IS IT IMPORTANT TO YOU THAT 2 3)"
        // refers to the literal YOUR as constituent 2. So a one-word span is
        // recorded here too, with the same record/recurse/un-record discipline
        // the NUMBER arm uses.
        spans[*num_spans] = (Span){.start = pos, .end = pos + 1};
        (*num_spans)++;
        if (match_rec(pat->next, words, n, pos + 1, spans, num_spans,
                      max_spans))
            return true;
        (*num_spans)--; // backtrack capture
        return false;
    }

    case PATTERN_NUMBER: {
        int k = pat->data.number;
        if (k <= 0)
            return false;
        if (*num_spans >= max_spans)
            return false;
        if (pos + k > n)
            return false;

        spans[*num_spans] = (Span){.start = pos, .end = pos + k};
        (*num_spans)++;
        if (match_rec(pat->next, words, n, pos + k, spans, num_spans,
                      max_spans))
            return true;
        (*num_spans)--; // backtrack capture
        return false;
    }

    case PATTERN_WILDCARD: {
        if (*num_spans >= max_spans)
            return false;

        // Try different lengths for wildcard capture.
        // Non-greedy: shortest first. Greedy: longest first.
        // Here: non-greedy.
        for (int k = pos; k <= n; k++) {
            spans[*num_spans] = (Span){.start = pos, .end = k};
            (*num_spans)++;
            if (match_rec(pat->next, words, n, k, spans, num_spans, max_spans))
                return true;
            (*num_spans)--; // backtrack
        }
        return false;
    }

    default:
        return false;
    }
}

// Span slots this pattern needs: one per term, since every decomposition
// constituent is numbered and addressable from a reassembly template.
static int count_pattern_terms(PatternToken *pattern) {
    int count = 0;
    for (PatternToken *t = pattern; t; t = t->next)
        count++;
    return count;
}

bool match_decomposition_pattern(PatternToken *pattern, char **input_words,
                                 int num_input_words, Span *spans,
                                 int *num_spans, int max_spans) {
    if (!input_words || num_input_words < 0 || !spans || !num_spans ||
        max_spans <= 0)
        return false;
    *num_spans = 0;
    if (!pattern)
        return (num_input_words == 0);

    // The capacity is the caller's, not a number we get to invent -- the old
    // hard-coded 64 would happily overrun a "Span spans[8]".
    if (count_pattern_terms(pattern) > max_spans)
        return false;

    return match_rec(pattern, input_words, num_input_words, 0, spans, num_spans,
                     max_spans);
}

/*
 * Helper function to get span words as a string
 */
static char *span_to_string(char **input_words, int num_words,
                            const Span *span) {
    if (!input_words || !span)
        return NULL;
    if (span->start < 0 || span->end < 0)
        return NULL;
    if (span->start > span->end)
        return NULL;
    if (span->end > num_words)
        return NULL;

    // Allow empty span -> empty string
    if (span->start == span->end) {
        char *s = (char *)malloc(1);
        if (s)
            s[0] = '\0';
        return s;
    }

    size_t total = 0;
    for (int i = span->start; i < span->end; i++) {
        total += strlen(input_words[i]);
    }
    total += (size_t)(span->end - span->start - 1); // spaces between words

    char *out = (char *)malloc(total + 1);
    if (!out)
        return NULL;

    char *w = out;
    for (int i = span->start; i < span->end; i++) {
        size_t len = strlen(input_words[i]);
        memcpy(w, input_words[i], len);
        w += len;
        if (i + 1 < span->end)
            *w++ = ' ';
    }
    *w = '\0';
    return out;
}

/******************* Reassembly functions ******************/

// Punctuation that hugs the preceding word: no separator space before it.
static bool joins_to_previous(const char *text) {
    if (!text || !text[0])
        return true;
    switch (text[0]) {
    case ',':
    case '.':
    case '!':
    case '?':
    case ';':
    case ':':
    case ')':
        return true;
    default:
        return false;
    }
}

// Rendered length of a span: words joined by single spaces. 0 for an empty
// span. Returns false if the span is out of range for the input.
static bool span_render_length(char **input_words, int num_words,
                               const Span *span, size_t *out_len) {
    if (span->start < 0 || span->end < span->start || span->end > num_words)
        return false;
    if (span->start == span->end) {
        *out_len = 0;
        return true;
    }
    size_t total = 0;
    for (int i = span->start; i < span->end; i++)
        total += strlen(input_words[i]);
    total += (size_t)(span->end - span->start - 1); // separators
    *out_len = total;
    return true;
}

/*
 * Resolve a PATTERN_NUMBER back-reference to its span, or NULL if the index is
 * out of range for the captures we actually have (a template referring to a
 * capture the decomposition never produced contributes nothing).
 */
static const Span *resolve_backref(const PatternToken *token, Span *spans,
                                   int num_spans) {
    int idx = token->data.number;
    if (idx < 1 || idx > num_spans)
        return NULL;
    return &spans[idx - 1];
}

/* Build the response text by applying the reassembly rule.
 * Returns the assembled response string (caller must free).
 *
 * Only REASSEMBLY_PATTERN produces text; the other kinds are control flow the
 * caller must dispatch on itself (see eliza.h).
 */
char *reassemble_response(Reassembly *rule, char **input_words,
                          int num_input_words, Span *spans, int num_spans) {
    if (!rule || !input_words || num_input_words < 0 || !spans ||
        num_spans < 0) {
        return NULL;
    }

    switch (rule->kind) {
    case REASSEMBLY_PATTERN: {
        if (!rule->pattern)
            return NULL;

        /* Pass 1: measure, budgeting one byte for each separator space we are
         * going to insert. The old code neither inserted separators nor
         * budgeted for them, producing "PLEASETELL". */
        size_t total_len = 0;
        bool first = true; // nothing emitted yet -> no leading separator
        for (PatternToken *token = rule->pattern; token; token = token->next) {
            switch (token->type) {
            case PATTERN_LITERAL: {
                const char *text = token->data.text;
                if (!text || !text[0])
                    break;
                if (!first && !joins_to_previous(text))
                    total_len += 1;
                total_len += strlen(text);
                first = false;
                break;
            }
            case PATTERN_NUMBER: {
                const Span *sp = resolve_backref(token, spans, num_spans);
                size_t len = 0;
                if (!sp ||
                    !span_render_length(input_words, num_input_words, sp,
                                        &len) ||
                    len == 0)
                    break;
                if (!first)
                    total_len += 1;
                total_len += len;
                first = false;
                break;
            }
            case PATTERN_WILDCARD:
            case PATTERN_TAG:
            case PATTERN_OR:
                // Not meaningful in a template; the parser rejects them, this
                // is only belt-and-braces. Listed explicitly so -Wswitch keeps
                // working for us.
                break;
            }
        }

        char *response = (char *)malloc(total_len + 1);
        if (!response)
            return NULL;

        /* Pass 2: write through a cursor instead of repeated strcat (which is
         * quadratic and, with the old length budget, would overflow). */
        char *w = response;
        first = true;
        for (PatternToken *token = rule->pattern; token; token = token->next) {
            switch (token->type) {
            case PATTERN_LITERAL: {
                const char *text = token->data.text;
                if (!text || !text[0])
                    break;
                if (!first && !joins_to_previous(text))
                    *w++ = ' ';
                size_t len = strlen(text);
                memcpy(w, text, len);
                w += len;
                first = false;
                break;
            }
            case PATTERN_NUMBER: {
                const Span *sp = resolve_backref(token, spans, num_spans);
                size_t len = 0;
                if (!sp ||
                    !span_render_length(input_words, num_input_words, sp,
                                        &len) ||
                    len == 0)
                    break;
                if (!first)
                    *w++ = ' ';
                char *span_str =
                    span_to_string(input_words, num_input_words, sp);
                if (!span_str) {
                    free(response);
                    return NULL;
                }
                memcpy(w, span_str, len);
                w += len;
                free(span_str);
                first = false;
                break;
            }
            case PATTERN_WILDCARD:
            case PATTERN_TAG:
            case PATTERN_OR:
                break;
            }
        }
        *w = '\0';
        return response;
    }

    case REASSEMBLY_GOTO:
        // "(= KEY)": jump to rule->goto_keyword. Caller's job.
        return NULL;

    case REASSEMBLY_NEWKEY:
        // Pop the keystack and restart matching. Caller's job.
        return NULL;

    case REASSEMBLY_PRE:
        // Apply rule->pattern to the input, then jump to rule->goto_keyword.
        // Caller's job.
        return NULL;
    }

    return NULL;
}

/*======================================================================
 * The ELIZA engine
 *
 * The runtime pipeline, following Weizenbaum's 1966 CACM description and the
 * behaviour recovered from the original MAD-SLIP source (see anthay/ELIZA).
 * Paper references below are to CACM 9(1).
 *====================================================================*/

/* ---------------- mutable word vector ---------------- */

typedef struct {
    char **w;
    int n;
    int cap;
} WordVec;

static void wv_init(WordVec *v) {
    v->w = NULL;
    v->n = 0;
    v->cap = 0;
}

static void wv_free(WordVec *v) {
    for (int i = 0; i < v->n; i++)
        free(v->w[i]);
    free(v->w);
    wv_init(v);
}

// Takes ownership of `s`.
static bool wv_push(WordVec *v, char *s) {
    if (!s)
        return false;
    if (v->n >= v->cap) {
        int newcap = v->cap ? v->cap * 2 : 8;
        char **tmp = (char **)realloc(v->w, (size_t)newcap * sizeof(char *));
        if (!tmp) {
            free(s);
            return false;
        }
        v->w = tmp;
        v->cap = newcap;
    }
    v->w[v->n++] = s;
    return true;
}

// Drop words [from, to); frees them and closes the gap.
static void wv_erase(WordVec *v, int from, int to) {
    if (from < 0)
        from = 0;
    if (to > v->n)
        to = v->n;
    if (to <= from)
        return;
    for (int i = from; i < to; i++)
        free(v->w[i]);
    for (int i = to; i < v->n; i++)
        v->w[i - (to - from)] = v->w[i];
    v->n -= (to - from);
}

/*
 * Split a line of user input into uppercase words, with ',' and '.' as
 * separate tokens: "Hello, world." -> HELLO , WORLD .
 * Apostrophes stay inside words so DON'T survives as one token.
 */
static bool split_user_input(const char *in, WordVec *out) {
    wv_init(out);
    if (!in)
        return true;

    const char *p = in;
    while (*p) {
        unsigned char c = (unsigned char)*p;
        if (isspace(c)) {
            p++;
            continue;
        }
        if (c == ',' || c == '.') {
            char *tok = (char *)malloc(2);
            if (!tok)
                return false;
            tok[0] = (char)c;
            tok[1] = '\0';
            if (!wv_push(out, tok))
                return false;
            p++;
            continue;
        }
        const char *start = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',' && *p != '.')
            p++;
        char *tok = dup_range(start, p);
        if (!tok)
            return false;
        for (char *q = tok; *q; q++)
            *q = (char)toupper((unsigned char)*q);
        if (!wv_push(out, tok))
            return false;
    }
    return true;
}

/*
 * Delimiters [page 37 (c)]. The recovered source shows BUT is one too, not
 * just ',' and '.'.
 */
static bool is_delimiter_word(const char *w) {
    return strcmp(w, ",") == 0 || strcmp(w, ".") == 0 ||
           strcasecmp(w, "BUT") == 0;
}

static KeywordEntry *lookup_keyword(ElizaScript *script, const char *word) {
    Pair *p = hash_table_get(script->keyword_table, (char *)word);
    return p ? (KeywordEntry *)p->value : NULL;
}

/*
 * A keyword only reaches the keystack if it actually has rules. A bare
 * substitution like "(YOURSELF = MYSELF)" rewrites the word during the scan but
 * "the word in question is not identified as a keyword for subsequent
 * purposes" [page 39 (a)].
 */
static bool entry_has_transformation(const KeywordEntry *e) {
    return e && (e->decomposition_list != NULL || e->link_keyword != NULL);
}

/*----------------------------------------------------------------------
 * The keyword scan [page 38 (c), Fig. 2]
 *
 * Left to right, in one pass: honour delimiters, build the keystack ordered by
 * rank, and apply word substitutions in place.
 *---------------------------------------------------------------------*/
static bool scan_keywords(ElizaSession *sess, WordVec *words) {
    ElizaScript *script = sess->script;
    int top_rank = 0;

    deque_clear(sess->keystack, NULL); // borrowed entries

    for (int i = 0; i < words->n;) {
        // The delimiter test comes BEFORE the keyword test, so ',' and '.'
        // can never themselves be keywords.
        if (is_delimiter_word(words->w[i])) {
            if (deque_is_empty(sess->keystack)) {
                // No keyword yet: drop this clause and keep scanning.
                wv_erase(words, 0, i + 1);
                i = 0;
            } else {
                // Keyword already found: the sentence ends here.
                wv_erase(words, i, words->n);
                break;
            }
            continue;
        }

        KeywordEntry *e = lookup_keyword(script, words->w[i]);
        if (e) {
            if (entry_has_transformation(e)) {
                // Strictly greater, per Fig. 2: equal ranks go to the bottom,
                // preserving left-to-right order among them.
                if (e->metadata.rank > top_rank) {
                    if (deque_push_front(sess->keystack, e) != 0)
                        return false;
                    top_rank = e->metadata.rank;
                } else {
                    if (deque_push_back(sess->keystack, e) != 0)
                        return false;
                }
            }
            // Substitution happens during the scan whether or not the word
            // became a keyword, so everything downstream sees the new text.
            if (e->metadata.substitution) {
                char *sub = dup_cstr(e->metadata.substitution);
                if (!sub)
                    return false;
                free(words->w[i]);
                words->w[i] = sub;
            }
        }
        i++;
    }
    return true;
}

/*----------------------------------------------------------------------
 * MEMORY [page 41 (f)]
 *
 * When the MEMORY rule's keyword is the regnant one, transform a copy of the
 * text and queue it. The paper says the transformation is "randomly selected";
 * the original source selects it by SLIP hash of the last input word.
 *---------------------------------------------------------------------*/
static void try_create_memory(ElizaSession *sess, const char *keyword,
                              WordVec *words) {
    if (words->n == 0)
        return;
    Pair *p = hash_table_get(sess->script->memory_table, (char *)keyword);
    if (!p)
        return;
    MemoryRule *mr = (MemoryRule *)p->value;
    if (!mr)
        return;

    int idx = (int)slip_hash(slip_last_chunk_as_bcd(words->w[words->n - 1]), 2);
    if (idx < 0 || idx > 3)
        return;

    Span spans[ELIZA_MAX_SPANS];
    int nspans = 0;
    if (!match_decomposition_pattern(mr->transforms[idx].lhs, words->w,
                                     words->n, spans, &nspans, ELIZA_MAX_SPANS))
        return; // decomposition did not match: no memory formed

    Reassembly tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.kind = REASSEMBLY_PATTERN;
    tmp.pattern = mr->transforms[idx].rhs;

    char *text = reassemble_response(&tmp, words->w, words->n, spans, nspans);
    if (!text)
        return;
    if (queue_push(sess->memory_queue, text) != 0)
        free(text);
}

/*----------------------------------------------------------------------
 * Applying one keyword's transformation rules
 *---------------------------------------------------------------------*/
typedef enum {
    ACT_INAPPLICABLE, // nothing matched and there is no fallback
    ACT_COMPLETE,     // *out_text holds the reply
    ACT_NEWKEY,       // try the next keyword on the keystack
    ACT_LINKKEY       // continue with *out_link instead
} EngineAction;

static EngineAction apply_transformation(KeywordEntry *entry, WordVec *words,
                                         char **out_text,
                                         const char **out_link) {
    *out_text = NULL;
    *out_link = NULL;

    Span spans[ELIZA_MAX_SPANS];
    int nspans = 0;

    // Decomposition rules are tried in script order [page 39 (e)].
    Decomposition *d = entry->decomposition_list;
    while (d && !match_decomposition_pattern(d->pattern, words->w, words->n,
                                             spans, &nspans, ELIZA_MAX_SPANS))
        d = d->next;

    if (!d) {
        // Nothing matched. A keyword-level "(=KEY)" is the fallback.
        if (entry->link_keyword) {
            *out_link = entry->link_keyword;
            return ACT_LINKKEY;
        }
        return ACT_INAPPLICABLE;
    }

    // Pick the next reassembly in the cycle, then advance the counter so the
    // whole set is used before any repeats [page 40].
    Reassembly *r = d->reassembly_list;
    int count = 0;
    for (Reassembly *it = d->reassembly_list; it; it = it->next)
        count++;
    if (count == 0)
        return ACT_INAPPLICABLE;
    if (d->next_reassembly >= count)
        d->next_reassembly = 0;
    for (int i = 0; i < d->next_reassembly && r; i++)
        r = r->next;
    d->next_reassembly = (d->next_reassembly + 1) % count;
    if (!r)
        return ACT_INAPPLICABLE;

    switch (r->kind) {
    case REASSEMBLY_NEWKEY:
        return ACT_NEWKEY;

    case REASSEMBLY_GOTO:
        *out_link = r->goto_keyword;
        return ACT_LINKKEY;

    case REASSEMBLY_PRE: {
        /*
         * "(PRE (I ARE 3) (=YOU))": rebuild the text through the template,
         * then hand control to the referenced keyword. The reassembled text
         * becomes the new subject text [page 41 (e)].
         */
        Reassembly tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.kind = REASSEMBLY_PATTERN;
        tmp.pattern = r->pattern;
        char *text =
            reassemble_response(&tmp, words->w, words->n, spans, nspans);
        if (!text)
            return ACT_INAPPLICABLE;

        WordVec rebuilt;
        bool ok = split_user_input(text, &rebuilt);
        free(text);
        if (!ok) {
            wv_free(&rebuilt);
            return ACT_INAPPLICABLE;
        }
        wv_free(words);
        *words = rebuilt;

        *out_link = r->goto_keyword;
        return ACT_LINKKEY;
    }

    case REASSEMBLY_PATTERN:
    default: {
        char *text = reassemble_response(r, words->w, words->n, spans, nspans);
        if (!text)
            return ACT_INAPPLICABLE;
        *out_text = text;
        return ACT_COMPLETE;
    }
    }
}

// Apply the NONE rule, which by construction always produces something.
static char *apply_none(ElizaSession *sess, WordVec *words) {
    KeywordEntry *none = sess->script->none_entry;
    if (!none)
        return dup_cstr("");
    char *text = NULL;
    const char *link = NULL;
    EngineAction act = apply_transformation(none, words, &text, &link);
    if (act == ACT_COMPLETE && text)
        return text;
    free(text);
    return dup_cstr("");
}

/*----------------------------------------------------------------------
 * eliza_engine_respond - one turn of the conversation
 *---------------------------------------------------------------------*/
char *eliza_engine_respond(ElizaEngine *engine, const char *input) {
    if (!engine)
        return NULL;
    ElizaSession *sess = &engine->session;
    if (!sess->script)
        return NULL;

    WordVec words;
    if (!split_user_input(input, &words)) {
        wv_free(&words);
        return NULL;
    }

    // "a certain counting mechanism", advanced once per response.
    sess->limit = sess->limit % 4 + 1;

    if (!scan_keywords(sess, &words)) {
        wv_free(&words);
        return NULL;
    }

    // A text with no keywords may instead recall a memory -- but only when
    // LIMIT reads 4, which is the state the paper declines to name.
    if (deque_is_empty(sess->keystack) && sess->limit == 4 &&
        !queue_is_empty(sess->memory_queue)) {
        char *mem = (char *)queue_pop(sess->memory_queue);
        if (mem) {
            wv_free(&words);
            return mem;
        }
    }

    /*
     * Work down the keystack. A "(=KEY)" pushes its target back on top, so
     * links and NEWKEY share one loop. The hop cap is belt-and-braces: the
     * reassembly counter advances on every selection, so mutually-referencing
     * keywords such as I and YOU already break out on their own.
     */
    int hops = 0;
    const int max_hops = 32;
    while (!deque_is_empty(sess->keystack) && hops++ < max_hops) {
        KeywordEntry *entry = (KeywordEntry *)deque_pop_front(sess->keystack);
        if (!entry)
            break;

        try_create_memory(sess, entry->metadata.word, &words);

        char *text = NULL;
        const char *link = NULL;
        EngineAction act = apply_transformation(entry, &words, &text, &link);

        if (act == ACT_COMPLETE) {
            wv_free(&words);
            return text;
        }
        if (act == ACT_INAPPLICABLE)
            break; // fall through to NONE
        if (act == ACT_LINKKEY) {
            KeywordEntry *target =
                link ? lookup_keyword(sess->script, link) : NULL;
            if (!target)
                break; // dangling reference; fall through to NONE
            if (deque_push_front(sess->keystack, target) != 0)
                break;
        }
        // ACT_NEWKEY: just loop; the next keyword is now on top.
    }

    char *none = apply_none(sess, &words);
    wv_free(&words);
    return none;
}

/*----------------------------------------------------------------------
 * Engine lifecycle
 *---------------------------------------------------------------------*/
bool eliza_engine_init(ElizaEngine *engine, char *script_file) {
    if (!engine || !script_file)
        return false;
    memset(engine, 0, sizeof(*engine));

    engine->init = eliza_engine_init;
    engine->respond = eliza_engine_respond;
    engine->run = eliza_engine_run;
    engine->cleanup = eliza_engine_cleanup;

    if (!eliza_init(&engine->script, script_file))
        return false;
    if (!eliza_session_init(&engine->session, &engine->script)) {
        eliza_cleanup(&engine->script);
        return false;
    }
    return true;
}

char *eliza_engine_run(ElizaEngine *engine) {
    if (!engine)
        return NULL;
    char line[1024];
    if (!fgets(line, (int)sizeof(line), stdin))
        return NULL;
    return eliza_engine_respond(engine, line);
}

void eliza_engine_cleanup(ElizaEngine *engine) {
    if (!engine)
        return;
    eliza_session_cleanup(&engine->session);
    eliza_cleanup(&engine->script);
    engine->init = NULL;
    engine->respond = NULL;
    engine->run = NULL;
    engine->cleanup = NULL;
}
