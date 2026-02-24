#include "eliza.h"
#include "lexer.h"
#include <stdbool.h>
#include <ctype.h>
#include <limits.h>

const char *sl_comments[] = {";"};

const char *puncts[] = {"=", "-", "(", ")", ",", ".", "*", "/", "!", "?"};
// DLIST is a mechanism to create tags from the keywords
const char *keywords[] = {"START", "MEMORY", "DLIST", "NONE", "NEWKEY", "PRE"};

bool custom_is_keyword_start(char c) {
    return isalpha(c) || c == '_'; // || c == '\'';
}

bool custom_is_keyword_char(char c) {
    return isalnum(c) || c == '_'; // || c == '\'';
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

/******************* Parser functions *******************/

static void append_ptoken(PatternToken **head, PatternToken *new_token) {
    if (!new_token) return;
    new_token->next = NULL;
    if (!*head) {
        *head = new_token;
        new_token->prev = NULL;
        return;
    }
    PatternToken *current = *head;
    while (current->next) current = current->next;
    current->next = new_token;
    new_token->prev = current;
}

static Decomposition *create_decomposition(void) {
    return (Decomposition*)calloc(1, sizeof(Decomposition));
}

static void append_decomposition(KeywordEntry *entry, Decomposition *decomp) {
    if (!entry || !decomp) return;
    decomp->next = NULL;
    if (!entry->decomposition_list) {
        entry->decomposition_list = decomp;
        return;
    }
    Decomposition *current = entry->decomposition_list;
    while (current->next) current = current->next;
    current->next = decomp;
}

static Reassembly *create_reassembly(void) {
    return (Reassembly*)calloc(1, sizeof(Reassembly));
}

static void append_reassembly(Decomposition *decomp, Reassembly *reasm) {
    if (!decomp || !reasm) return;
    reasm->next = NULL;
    if (!decomp->reassembly_list) {
        decomp->reassembly_list = reasm;
        return;
    }
    Reassembly *current = decomp->reassembly_list;
    while (current->next) current = current->next;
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

static LexerToken parser_peek(Parser *parser) {  // make it static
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

/******************* Slice integer parsing (no atoi on non-NUL slices) *******************/

static bool parse_int_slice(const char *start, const char *end, int *out) {
    if (!start || !end || end <= start) return false;
    long v = 0;
    for (const char *p = start; p < end; ++p) {
        unsigned char c = (unsigned char)*p;
        if (!isdigit(c)) return false;
        v = v * 10 + (c - '0');
        if (v > INT_MAX) return false;
    }
    *out = (int)v;
    return true;
}

/******************* PatternToken constructors *******************/

// Rule token management (scalar tokens)
static PatternToken *create_pattern_token(PatternType type,
                                          const char *start,
                                          const char *end) {
    if (!start || !end || end < start) return NULL;

    PatternToken *token = (PatternToken *)calloc(1, sizeof(PatternToken));
    if (!token) return NULL;

    token->type = type;
    token->next = NULL;
    token->prev = NULL;

    if (type == PATTERN_NUMBER || type == PATTERN_WILDCARD) {
        int n = 0;
        if (!parse_int_slice(start, end, &n)) {
            free(token);
            return NULL;
        }
        // ELIZA semantics: "0" becomes wildcard in decomposition terms
        if (type == PATTERN_NUMBER && n == 0) {
            token->type = PATTERN_WILDCARD;
        } else {
            token->data.number = n;
        }
        return token;
    }

    if (type == PATTERN_LITERAL) {
        size_t len = (size_t)(end - start);
        token->data.text = (char*)malloc(len + 1);
        if (!token->data.text) {
            free(token);
            return NULL;
        }
        memcpy(token->data.text, start, len);
        token->data.text[len] = '\0';
        return token;
    }

    // TAG/OR created by list ctor
    free(token);
    return NULL;
}

// Pattern token creation for TAG and OR types (list payload)
static PatternToken *create_pattern_token_list(PatternType type,
                                               char **items,
                                               int count) {
    if (type != PATTERN_TAG && type != PATTERN_OR) return NULL;
    if (!items || count <= 0) return NULL;

    PatternToken *token = (PatternToken *)calloc(1, sizeof(PatternToken));
    if (!token) return NULL;

    token->type = type;
    token->next = NULL;
    token->prev = NULL;
    token->data.words.items = items;
    token->data.words.count = count;
    return token;
}

void free_pattern_token(PatternToken *token) {
    if (!token) return;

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
        break;

    default:
        break;
    }

    free(token);
}
/******************* Start message parsing *******************/

void parse_start_message(Parser *parser, ElizaScript *script) {
    // Called right after we've consumed the opening '('
    // Collect everything up to the mstching ')'
    char *start_message = parser->cur.start;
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
// TODO: rewrite TAG and OR parsign to return lists of words instead of single
// token
// '(' '/' word+ ')' -> TAG pattern
static PatternToken *parse_tag_group(Parser *parser) {
    // Consume '('

    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected ( at start of TAG pattern"))
        return NULL;
    // Check next token is '/' symbol
    if (!parser_is_tok(parser, TOKEN_PUNCTUATION, 7)) {
        parser->had_error = true;
        parser->error_message = "Expected / at start of TAG pattern";
        return NULL;
    }
    parser_advance(parser); // consume '/'
    // Collect words
    int count = 0;
    int capacity = 4;
    char **words = malloc(sizeof(char *) * capacity);
    if (!words) {
        parser->had_error = true;
        parser->error_message = "Failed to allocate memory for TAG words";
        return NULL;
    }
    // Collect words until ')'
    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        if (!parser_is_type(parser, TOKEN_SYMBOL))
            break;
        if (count >= capacity) {
            capacity *= 2;
            char **new_words = realloc(words, sizeof(char *) * capacity);
            if (!new_words) {
                parser->had_error = true;
                parser->error_message =
                    "Failed to allocate memory for TAG words";
                // Free already collected words
                for (int i = 0; i < count; i++)
                    free(words[i]);
                free(words);
                return NULL;
            }
            words = new_words;
        }
        size_t len = parser->cur.end - parser->cur.start;
        words[count] = malloc(len + 1);
        if (!words[count]) {
            parser->had_error = true;
            parser->error_message = "Failed to allocate memory for TAG word";
            // Free already collected words
            for (int i = 0; i < count; i++)
                free(words[i]);
            free(words);
            return NULL;
        }
        memcpy(words[count], parser->cur.start, len);
        words[count][len] = '\0';
        count++;
        parser_advance(parser);
    }
    // Expect ')'
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ) at end of TAG pattern")) {
        // Free already collected words
        for (int i = 0; i < count; i++)
            free(words[i]);
        free(words);
        return NULL;
    }

    PatternToken *ptoken = create_pattern_token_list(PATTERN_TAG, words, count);
    if (!ptoken) {
        // Free already collected words
        for (int i = 0; i < count; i++)
            free(words[i]);
        free(words);
        return NULL;
    }
    // Free words if count is 0
    if (count == 0) {
        free(words);
    }
    return ptoken;
}

// '(' '*' word+ ')' -> OR pattern
static PatternToken *parse_or_group(Parser *parser) {
    // Consume '('
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected ( at start of OR pattern"))
        return NULL;
    // Check next token is '*' symbol
    if (!parser_is_tok(parser, TOKEN_PUNCTUATION, 6)) {
        parser->had_error = true;
        parser->error_message = "Expected * at start of OR pattern";
        return NULL;
    }
    parser_advance(parser); // consume '*'
    // Collect words
    int count = 0;
    int capacity = 4;
    char **words = malloc(sizeof(char *) * capacity);
    if (!words) {
        parser->had_error = true;
        parser->error_message = "Failed to allocate memory for OR words";
        return NULL;
    }
    // Collect words until ')'
    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        if (!parser_is_type(parser, TOKEN_SYMBOL))
            break;
        if (count >= capacity) {
            capacity *= 2;
            char **new_words = realloc(words, sizeof(char *) * capacity);
            if (!new_words) {
                parser->had_error = true;
                parser->error_message =
                    "Failed to allocate memory for OR words";
                // Free already collected words
                for (int i = 0; i < count; i++)
                    free(words[i]);
                free(words);
                return NULL;
            }
            words = new_words;
        }
        size_t len = parser->cur.end - parser->cur.start;
        words[count] = malloc(len + 1);
        if (!words[count]) {
            parser->had_error = true;
            parser->error_message = "Failed to allocate memory for OR word";
            // Free already collected words
            for (int i = 0; i < count; i++)
                free(words[i]);
            free(words);
            return NULL;
        }
        memcpy(words[count], parser->cur.start, len);
        words[count][len] = '\0';
        count++;
        parser_advance(parser);
    }
    // Expect ')'
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                       "Expected ) at end of OR pattern")) {
        // Free already collected words
        for (int i = 0; i < count; i++)
            free(words[i]);
        free(words);
        return NULL;
    }

    PatternToken *ptoken = create_pattern_token_list(PATTERN_OR, words, count);
    if (!ptoken) {
        // Free already collected words
        for (int i = 0; i < count; i++)
            free(words[i]);
        free(words);
        return NULL;
    }
    // Free words if count is 0
    if (count == 0) {
        free(words);
    }
    return ptoken;
}

// decompose_pattern := '(' decompose_terms ')'
// decompose_terms := (decompose_term)+
// decompose_term := NUMBER | WORD | TAG | OR
static PatternToken *parse_decomposition_pattern(Parser *parser) {
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected ( at start of decomposition pattern"))
        return NULL;

    PatternToken *head = NULL;

    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        if (parser_is_type(parser, TOKEN_END)) {
            parser->had_error = true;
            parser->error_message = "Unclosed decomposition pattern: expected ')'";
            // Free already parsed tokens
            PatternToken *current = head;
            while (current) {
                PatternToken *next = current->next;
                free_pattern_token(current);
                current = next;
            }
            return NULL;
        }

        if (parser_is_type(parser, TOKEN_NUMBER)) {
            PatternToken *ptoken = create_pattern_token(
                PATTERN_NUMBER, parser->cur.start, parser->cur.end);
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_type(parser, TOKEN_SYMBOL)) {
            PatternToken *ptoken = create_pattern_token(
                PATTERN_LITERAL, parser->cur.start, parser->cur.end);
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_type(parser, TOKEN_PUNCTUATION) &&
                   !parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
            // nested pattern group
            if (parser_is_tok(parser, TOKEN_PUNCTUATION, 2)) {
                // check if next token is a '/' or '*' symbol
                // if '/' then it's a TAG pattern
                // if '*' then it's an OR pattern
                LexerToken save_prev = parser->prev, save_cur = parser->cur;
                parser_advance(parser); // consume '('
                if (parser_is_tok(parser, TOKEN_PUNCTUATION, 7)) {
                    // TAG pattern
                    // restore parser state
                    parser->prev = save_prev;
                    parser->cur = save_cur;
                    PatternToken *ptoken = parse_tag_group(parser);
                    append_ptoken(&head, ptoken);
                } else if (parser_is_tok(parser, TOKEN_PUNCTUATION, 6)) {
                    // OR pattern
                    // restore parser state
                    parser->prev = save_prev;
                    parser->cur = save_cur;
                    PatternToken *ptoken = parse_or_group(parser);
                    append_ptoken(&head, ptoken);
                } else {
                    parser->had_error = true;
                    parser->error_message =
                        "Unexpected token in decomposition pattern";
                    // Free already parsed tokens
                    PatternToken *current = head;
                    while (current) {
                        PatternToken *next = current->next;
                        free_pattern_token(current);
                        current = next;
                    }
                    return NULL;
                }
            } else {
                parser->had_error = true;
                parser->error_message =
                    "Unexpected punctuation in decomposition pattern";
                // Free already parsed tokens
                PatternToken *current = head;
                while (current) {
                    PatternToken *next = current->next;
                    free_pattern_token(current);
                    current = next;
                }
                return NULL;
            }
        } else {
            parser->had_error = true;
            parser->error_message = "Unexpected token in decomposition pattern";
            // Free already parsed tokens
            PatternToken *current = head;
            while (current) {
                PatternToken *next = current->next;
                free_pattern_token(current);
                current = next;
            }
            return NULL;
        }
    }
    parser_advance(parser); // consume ')'
    // Return head of pattern token list
    return head;
}

// reassemble_pattern := '(' reassemble_terms ')'
// reassemble_terms := (reassemble_term)+
// reassemble_term := NUMBER | WORD | PUNCTUATION
static PatternToken *parse_reassemble_pattern(Parser *parser) {
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                       "Expected ( at start of reassembly pattern"))
        return NULL;
    PatternToken *head = NULL;
    while (!parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        if (parser_is_type(parser, TOKEN_END)) {
            parser->had_error = true;
            parser->error_message = "Unclosed reassembly pattern: expected ')'";
            // Free already parsed tokens
            PatternToken *current = head;
            while (current) {
                PatternToken *next = current->next;
                free_pattern_token(current);
                current = next;
            }
            return NULL;
        }

        if (parser_is_type(parser, TOKEN_SYMBOL)) {
            PatternToken *ptoken = create_pattern_token(
                PATTERN_LITERAL, parser->cur.start, parser->cur.end);
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_type(parser, TOKEN_NUMBER)) {
            PatternToken *ptoken = create_pattern_token(
                PATTERN_NUMBER, parser->cur.start, parser->cur.end);
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else if (parser_is_type(parser, TOKEN_PUNCTUATION)) {
            uint32_t pidx = get_token_index(parser->cur.id);
            // Only allow certain punctuations in reassembly pattern

            // const char *puncts[] = {"=", "-", "(", ")", ",", ".", "*", "/",
            // "!", "?"};
            //  allow: , . ! ?
            if (pidx != 4 && pidx != 5 && pidx != 8 && pidx != 9) {
                parser->had_error = true;
                parser->error_message =
                    "Unexpected punctuation in reassembly pattern";
                // Free already parsed tokens
                PatternToken *current = head;
                while (current) {
                    PatternToken *next = current->next;
                    free_pattern_token(current);
                    current = next;
                }
                return NULL;
            }
            PatternToken *ptoken = create_pattern_token(
                PATTERN_LITERAL, parser->cur.start, parser->cur.end);
            append_ptoken(&head, ptoken);
            parser_advance(parser);
        } else {
            parser->had_error = true;
            parser->error_message = "Unexpected token in reassembly pattern";
            // Free already parsed tokens
            PatternToken *current = head;
            while (current) {
                PatternToken *next = current->next;
                free_pattern_token(current);
                current = next;
            }
            return NULL;
        }
    }
    parser_advance(parser); // consume ')'
    // Return head of pattern token list
    return head;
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
    LexerToken save_prev = parser->prev, save_cur = parser->cur;
    parser_advance(parser); // consume '('

    if (parser_is_tok(parser, TOKEN_PUNCTUATION, 0)) { // '=' => reference
        parser_advance(parser);                        // consume '='
        if (!parser_is_type(parser, TOKEN_SYMBOL)) {
            parser->had_error = true;
            parser->error_message = "Expected keyword after '=' in reference";
            return;
        }
        const char *key_start = parser->cur.start;
        const char *key_end = parser->cur.end;
        parser_advance(parser); // consume keyword
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ) at end of reference"))
            return;
        // Create reassembly rule
        Reassembly *reasm = create_reassembly();
        reasm->kind = REASSEMBLY_GOTO;
        reasm->pattern = create_pattern_token(PATTERN_LITERAL, key_start, key_end);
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
        reasm->kind = REASSEMBLY_NEWKEY;
        reasm->pattern = NULL;
        append_reassembly(d, reasm);
        return;
    }

    // PRE reassemble_pattern reference
    if (parser_is_tok(parser, TOKEN_KEYWORD, 5)) { // PRE
        parser_advance(parser);               // consume 'PRE'

        // Parse reassemble_pattern
        PatternToken *pattern = parse_reassemble_pattern(parser);
        if (parser->had_error)
            return;

        // Parse reference - expect '(' '=' keyword ')'
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2),
                           "Expected ( at start of reference in PRE"))
            return;
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 0),
                           "Expected = in reference in PRE"))
        if (!parser_is_type(parser, TOKEN_SYMBOL)) {
            parser->had_error = true;
            parser->error_message = "Expected keyword after '=' in reference in PRE";
            return;
        }
        const char *key_start = parser->cur.start;
        const char *key_end = parser->cur.end;
        parser_advance(parser); // consume keyword
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ) at end of reference in PRE"))
            return;
        if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3),
                           "Expected ) at end of PRE reassembly rule"))
            return;

        // Create reassembly rule
        Reassembly *reasm = create_reassembly();
        reasm->kind = REASSEMBLY_PRE;
        reasm->pattern = pattern;

        // Add reference as a pattern token
        PatternToken *ref_token = create_pattern_token(PATTERN_LITERAL, key_start, key_end);
        append_ptoken(&reasm->pattern, ref_token); // append to pattern list
        append_reassembly(d, reasm);
        return;
    }

    // Otherwise it's a normal reassembly pattern
    // Restore parser state
    parser->prev = save_prev;
    parser->cur = save_cur;
    PatternToken *pattern = parse_reassemble_pattern(parser);
    if (parser->had_error)
        return;

    // Create reassembly rule
    Reassembly *reasm = create_reassembly();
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
    decomp->pattern = parse_decomposition_pattern(parser);
    if (parser->had_error) {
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

static bool adopt_tags_from_token(KeywordEntry *entry, PatternToken *tag_tok) {
    if (!entry || !tag_tok || tag_tok->type != PATTERN_TAG ||
        tag_tok->data.words.count <= 0 || !tag_tok->data.words.items)
        return false;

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
    Vector *v = (Vector*)ptr;
    if (v) vector_destroy(v, NULL);
}

static void register_tags_for_keyword(ElizaScript *script, KeywordEntry *entry) {
    if (!script || !entry) return;
    if (!script->tag_to_keywords) return;
    if (!entry->metadata.tags || entry->metadata.num_tags <= 0) return;

    for (int i = 0; i < entry->metadata.num_tags; i++) {
        const char *tag_word = entry->metadata.tags[i];
        if (!tag_word || tag_word[0] == '\0') continue;

        // Get (or create) the vector for this tag word
        Vector *v = (Vector*)hash_table_get(script->tag_to_keywords, tag_word);
        if (!v) {
            v = vector_create(4);
            if (!v) {
                // OOM; skip registration (or set parser error if you prefer)
                continue;
            }
            // hash_table_add copies the key, so we can pass tag_word directly
            if (hash_table_add(script->tag_to_keywords, (char*)tag_word, v, free_vector_only) != 0) {
                vector_destroy(v, NULL);
                continue;
            }
        }

        // Avoid duplicate pointers (if tag list repeats the same word)
        bool exists = false;
        for (int k = 0; k < v->count; k++) {
            if (v->items[k] == entry) { exists = true; break; }
        }
        if (!exists) {
            (void)vector_push(v, entry);
        }
    }
}

static void free_keyword_entry(void *ptr) {
    KeywordEntry *e = (KeywordEntry*)ptr;
    if (!e) return;

    // metadata
    free(e->metadata.word);
    free(e->metadata.substitution);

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
    if (tok.id != make_token_id(TOKEN_SYMBOL, 0)) {
        p->had_error = true;
        p->error_message = "Expected keyword name";
        return;
    }

    // Copy keyword text now (we need it for duplicate check)
    size_t klen = (size_t)(tok.end - tok.start);
    char *key = (char*)malloc(klen + 1);
    if (!key) { p->had_error = true; p->error_message = "OOM keyword"; return; }
    memcpy(key, tok.start, klen);
    key[klen] = '\0';

    // Semantic rule (1): no duplicates
    // If you don't have hash_table_get, see note below.
    if (hash_table_get(script->keyword_table, key) != NULL) {
        p->had_error = true;
        p->error_message = "Duplicate keyword_rule";
        free(key);
        return;
    }

    KeywordEntry *entry = (KeywordEntry*)calloc(1, sizeof(*entry));
    if (!entry) { p->had_error = true; p->error_message = "OOM keyword entry"; free(key); return; }
    entry->metadata.word = key;

    parser_advance(p); // consume keyword

    // Optional '=' substitute_word
    if (parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '='
        parser_advance(p);
        if (!parser_is_type(p, TOKEN_SYMBOL)) {
            p->had_error = true; p->error_message = "Expected substitute word after '='";
            free_keyword_entry(entry);
            return;
        }
        size_t slen = (size_t)(p->cur.end - p->cur.start);
        entry->metadata.substitution = (char*)malloc(slen + 1);
        if (!entry->metadata.substitution) {
            p->had_error = true; p->error_message = "OOM substitution";
            free_keyword_entry(entry);
            return;
        }
        memcpy(entry->metadata.substitution, p->cur.start, slen);
        entry->metadata.substitution[slen] = '\0';
        parser_advance(p);
    }

    // Optional DLIST tags
    if (parser_is_tok(p, TOKEN_KEYWORD, 2)) { // DLIST
        parser_advance(p);

        PatternToken *tag_tok = parse_tag_group(p); // expects '(' '/' ... ')'
        if (p->had_error || !tag_tok) { free_keyword_entry(entry); return; }

        if (!adopt_tags_from_token(entry, tag_tok)) {
            p->had_error = true; p->error_message = "Failed to adopt tags from DLIST";
            free_keyword_entry(entry);
            return;
        }

        // Register tags here
        register_tags_for_keyword(script, entry);
    }

    // Optional precedence integer
    if (parser_is_type(p, TOKEN_NUMBER)) {
        int rank = 0;
        if (!parse_int_slice(p->cur.start, p->cur.end, &rank)) {
            p->had_error = true; p->error_message = "Bad precedence integer";
            free_keyword_entry(entry);
            return;
        }
        entry->metadata.rank = rank;
        parser_advance(p);
    }

    // Now either:
    //   A) reference: ( = keyword )   (wrapped in parentheses)
    //   B) transformations: '(' ... ')' { '(' ... ')' } and optional trailing reference ( = keyword )
    //
    // We detect reference by looking for '(' followed by '='.

    // Parse zero or more transformations until we see a trailing reference or ')'
    while (parser_is_tok(p, TOKEN_PUNCTUATION, 2)) { // '('
        // Lookahead: is this a trailing reference "(= KEY)"?
        LexerToken save_prev = p->prev, save_cur = p->cur;
        parser_advance(p); // consume '(' to peek

        if (parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '=' -> it's a reference
            // rollback so we can parse it properly
            p->prev = save_prev; p->cur = save_cur;
            break;
        }

        // rollback and parse transformation
        p->prev = save_prev; p->cur = save_cur;

        parse_transformation(p, entry);
        if (p->had_error) { free_keyword_entry(entry); return; }
    }

    // Optional trailing reference: "(= KEYWORD)"
    if (parser_is_tok(p, TOKEN_PUNCTUATION, 2)) { // '('
        LexerToken save_prev = p->prev, save_cur = p->cur;
        parser_advance(p); // '('

        if (parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '='
            parser_advance(p); // '='
            if (!parser_is_type(p, TOKEN_SYMBOL)) {
                p->had_error = true; p->error_message = "Expected keyword in reference";
                free_keyword_entry(entry);
                return;
            }
            const char *rs = p->cur.start, *re = p->cur.end;
            // Store reference as a special decomposition with a single GOTO reassembly (simple representation)
            Decomposition *dref = create_decomposition();
            Reassembly *rref = create_reassembly();
            rref->kind = REASSEMBLY_GOTO;
            rref->pattern = create_pattern_token(PATTERN_LITERAL, rs, re);
            append_reassembly(dref, rref);
            append_decomposition(entry, dref);

            parser_advance(p); // consume keyword
            if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 3), "Expected ')' closing reference")) {
                free_keyword_entry(entry);
                return;
            }
        } else {
            // Not a reference, rollback; it belongs to caller or is a syntax error later
            p->prev = save_prev; p->cur = save_cur;
        }
    }

    // Insert into table (table owns entry)
    if (hash_table_add(script->keyword_table, entry->metadata.word, entry, free_keyword_entry) != 0) {
        p->had_error = true;
        p->error_message = "Failed to add keyword to table";
        free_keyword_entry(entry);
        return;
    }

    // Close keyword_rule ')'
    if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 3), "Expected ')' to close keyword rule")) {
        // entry already inserted; leave it owned by table
        return;
    }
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
    PatternToken *lhs;  // decompose_terms
    PatternToken *rhs;  // reassemble_terms
} TransformRule;

typedef struct MemoryRule {
    char *keyword;              // keyword after MEMORY
    TransformRule transforms[4];// exactly 4
} MemoryRule;

static void free_memory_rule(void *ptr) {
    MemoryRule *mr = (MemoryRule*)ptr;
    if (!mr) return;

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

    while (!parser_is_tok(p, TOKEN_PUNCTUATION, 0)) { // '='
        if (parser_is_type(p, TOKEN_END)) {
            p->had_error = true; p->error_message = "EOF in MEMORY decompose_terms";
            return NULL;
        }

        if (parser_is_type(p, TOKEN_NUMBER)) {
            append_ptoken(&head, create_pattern_token(PATTERN_NUMBER, p->cur.start, p->cur.end));
            parser_advance(p);
        } else if (parser_is_type(p, TOKEN_SYMBOL)) {
            append_ptoken(&head, create_pattern_token(PATTERN_LITERAL, p->cur.start, p->cur.end));
            parser_advance(p);
        } else if (parser_is_tok(p, TOKEN_PUNCTUATION, 2)) { // '(' group (/ or *)
            // Look ahead to decide TAG vs OR
            LexerToken save_prev = p->prev, save_cur = p->cur;
            parser_advance(p); // consume '(' to peek
            if (parser_is_tok(p, TOKEN_PUNCTUATION, 7)) { // '/'
                p->prev = save_prev; p->cur = save_cur;
                // you must have parse_tag_group implemented -> returns PATTERN_TAG token
                append_ptoken(&head, parse_tag_group(p));
            } else if (parser_is_tok(p, TOKEN_PUNCTUATION, 6)) { // '*'
                p->prev = save_prev; p->cur = save_cur;
                // you must have parse_anyof_group implemented -> returns PATTERN_OR token
                append_ptoken(&head, parse_or_group(p));
            } else {
                p->had_error = true; p->error_message = "Unexpected '(' in MEMORY decompose_terms";
                return NULL;
            }
            if (p->had_error) return NULL;
        } else {
            p->had_error = true; p->error_message = "Unexpected token in MEMORY decompose_terms";
            return NULL;
        }
    }

    if (!head) {
        p->had_error = true; p->error_message = "Empty MEMORY decompose_terms";
        return NULL;
    }
    return head;
}

/* Parse reassemble_terms until ')' (symbols, numbers, ',' '.') */
static PatternToken *parse_memory_reassemble_terms(Parser *p) {
    PatternToken *head = NULL;

    while (!parser_is_tok(p, TOKEN_PUNCTUATION, 3)) { // ')'
        if (parser_is_type(p, TOKEN_END)) {
            p->had_error = true; p->error_message = "EOF in MEMORY reassemble_terms";
            return NULL;
        }

        if (parser_is_type(p, TOKEN_SYMBOL)) {
            append_ptoken(&head, create_pattern_token(PATTERN_LITERAL, p->cur.start, p->cur.end));
            parser_advance(p);
        } else if (parser_is_type(p, TOKEN_NUMBER)) {
            append_ptoken(&head, create_pattern_token(PATTERN_NUMBER, p->cur.start, p->cur.end));
            parser_advance(p);
        } else if (parser_is_type(p, TOKEN_PUNCTUATION)) {
            uint32_t idx = (uint32_t)get_token_index(p->cur.id);
            if (idx == 4 || idx == 5) { // ',' or '.'
                append_ptoken(&head, create_pattern_token(PATTERN_LITERAL, p->cur.start, p->cur.end));
                parser_advance(p);
            } else {
                p->had_error = true; p->error_message = "Unexpected punctuation in MEMORY reassemble_terms";
                return NULL;
            }
        } else {
            p->had_error = true; p->error_message = "Unexpected token in MEMORY reassemble_terms";
            return NULL;
        }
    }

    if (!head) {
        p->had_error = true; p->error_message = "Empty MEMORY reassemble_terms";
        return NULL;
    }
    return head;
}

/*
 * parse_memory_rule
 * Called after consuming the outer '(' of the rule, with current token == KEYWORD MEMORY.
 * It must consume: MEMORY keyword ( ... ) ( ... ) ( ... ) ( ... ) )
 */
static void parse_memory_rule(Parser *p, ElizaScript *script) {
    // consume 'MEMORY'
    parser_advance(p);

    if (!parser_is_type(p, TOKEN_SYMBOL)) {
        p->had_error = true;
        p->error_message = "Expected keyword after MEMORY";
        return;
    }

    char *mem_key = strndup(p->cur.start, (size_t)(p->cur.end - p->cur.start));
    parser_advance(p);

    MemoryRule *mr = (MemoryRule*)calloc(1, sizeof(*mr));
    if (!mr) { p->had_error = true; p->error_message = "OOM MemoryRule"; free(mem_key); return; }
    mr->keyword = mem_key;

    for (int i=0; i<4; i++) {
        if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 2),
                           "Expected '(' starting MEMORY transform")) {
            free_memory_rule(mr);
            return;
        }

        mr->transforms[i].lhs = parse_memory_decompose_terms(p);
        if (p->had_error) { free_memory_rule(mr); return; }

        if (!parser_expect(p, make_token_id(TOKEN_PUNCTUATION, 0),
                           "Expected '=' in MEMORY transform")) {
            free_memory_rule(mr);
            return;
        }

        mr->transforms[i].rhs = parse_memory_reassemble_terms(p);
        if (p->had_error) { free_memory_rule(mr); return; }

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
    if (hash_table_add(script->memory_table, mr->keyword, mr, free_memory_rule) != 0) {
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
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2), "Expected '(' after NONE"))
        return;

    // Expect '('
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 2), "Expected '(' starting (0) in NONE"))
        return;

    // Expect number token "0" exactly (slice-safe)
    if (!parser_is_type(parser, TOKEN_NUMBER) ||
        (parser->cur.end - parser->cur.start) != 1 ||
        parser->cur.start[0] != '0')
    {
        parser->had_error = true;
        parser->error_message = "NONE rule must contain (0) decomposition pattern";
        return;
    }
    parser_advance(parser); // consume 0

    // Expect ')'
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3), "Expected ')' after (0) in NONE"))
        return;

    // Create NONE entry
    KeywordEntry *entry = (KeywordEntry*)calloc(1, sizeof(KeywordEntry));
    if (!entry) {
        parser->had_error = true;
        parser->error_message = "OOM creating NONE entry";
        return;
    }
    entry->metadata.word = strdup("NONE");
    entry->metadata.rank = 0;

    // Create one decomposition with wildcard pattern
    Decomposition *decomp = create_decomposition();
    if (!decomp) {
        free(entry->metadata.word);
        free(entry);
        parser->had_error = true;
        parser->error_message = "Failed to create NONE decomposition";
        return;
    }

    // Pattern is wildcard (0). Use PATTERN_NUMBER "0" and let create_pattern_token convert it,
    // OR create PATTERN_WILDCARD directly. This uses your existing creator.
    decomp->pattern = create_pattern_token(PATTERN_NUMBER, "0", "0" + 1);

    // Parse one or more reassemble_pattern until we hit ')'
    // reassemble_pattern := '(' reassemble_terms ')'
    int reasm_count = 0;
    while (!parser->had_error && !parser_is_tok(parser, TOKEN_PUNCTUATION, 3)) {
        // Each reassemble_pattern must start with '('
        if (!parser_is_tok(parser, TOKEN_PUNCTUATION, 2)) {
            parser->had_error = true;
            parser->error_message = "Expected reassemble_pattern '( ... )' in NONE rule";
            break;
        }

        PatternToken *pat = parse_reassemble_pattern(parser);
        if (parser->had_error) break;

        Reassembly *r = create_reassembly();
        if (!r) {
            parser->had_error = true;
            parser->error_message = "OOM creating NONE reassembly";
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
        parser->error_message = "NONE rule must have at least one reassemble_pattern";
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        return;
    }

    // Expect ')' to close the inner list: '(' (0) reassemble_patterns ')'
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3), "Expected ')' to close NONE inner list")) {
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        return;
    }

    // Expect ')' to close the whole NONE rule
    if (!parser_expect(parser, make_token_id(TOKEN_PUNCTUATION, 3), "Expected ')' to close NONE rule")) {
        free_decomposition(decomp);
        free(entry->metadata.word);
        free(entry);
        return;
    }

    // Attach decomposition to entry
    entry->decomposition_list = decomp;

    // Insert into keyword_table. IMPORTANT: the table owns KeywordEntry*.
    if (hash_table_add(script->keyword_table, entry->metadata.word, entry, free_keyword_entry) != 0) {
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
static ParseResult parse_script(ElizaScript * script, char *source) {
    if (!source)
        return PARSE_FILE_ERROR;

    Lexer l = lexer_create(source, strlen(source), config);
    Parser parser;
    memset(&parser, 0, sizeof(Parser));
    parser.lexer = &l;
    parser.had_error = false;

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

done:
    if (parser.had_error) {
        fprintf(stderr, "Parse error: %s\n", parser.error_message);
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

    script->keyword_table    = hash_table_create(KEYTAB_SIZE);
    script->memory_table     = hash_table_create(16);
    script->tag_to_keywords  = hash_table_create(KEYTAB_SIZE);

    if (!script->keyword_table || !script->memory_table || !script->tag_to_keywords) {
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
    if (!script) return;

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

    // tag_to_keywords owns only the vectors/containers (elements are borrowed KeywordEntry*)
    if (script->tag_to_keywords) {
        hash_table_destroy(script->tag_to_keywords, free_vector_only);
        script->tag_to_keywords = NULL;
    }
}

/******************* Session helpers *******************/

// Create a runtime session (keystack + memory queue live here, not in script)
bool eliza_session_init(ElizaSession *sess, ElizaScript *script) {
    if (!sess || !script) return false;
    memset(sess, 0, sizeof(*sess));
    sess->script = script;

    sess->keystack = deque_create();
    sess->memory_queue = queue_create();
    if (!sess->keystack || !sess->memory_queue) {
        eliza_session_cleanup(sess);
        return false;
    }
    return true;
}

void eliza_session_cleanup(ElizaSession *sess) {
    if (!sess) return;

    // input buffers (if you allocated them)
    free(sess->input_raw);
    sess->input_raw = NULL;

    if (sess->input_words) {
        for (int i=0;i<sess->num_words;i++) free(sess->input_words[i]);
        free(sess->input_words);
    }
    sess->input_words = NULL;
    sess->num_words = 0;

    if (sess->keystack) {
        deque_destroy(sess->keystack, NULL);  // elements are borrowed KeywordEntry*
        sess->keystack = NULL;
    }

    if (sess->memory_queue) {
        queue_destroy(sess->memory_queue, free); // stored strings are owned
        sess->memory_queue = NULL;
    }

    sess->script = NULL;
}
