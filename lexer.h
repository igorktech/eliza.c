#ifndef LEXER_H
#define LEXER_H

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

// General token types
typedef enum {
    TOKEN_END,
    TOKEN_NUMBER,
    TOKEN_SYMBOL,
    TOKEN_KEYWORD,
    TOKEN_PUNCTUATION,
    TOKEN_ERROR,
    TOKEN_TYPE_SIZE,
} LexerTokenType;

const char *token_type_str[TOKEN_TYPE_SIZE] = {
    [TOKEN_END] = "END",
    [TOKEN_NUMBER] = "NUMBER",
    [TOKEN_SYMBOL] = "SYMBOL",
    [TOKEN_KEYWORD] = "KEYWORD",
    [TOKEN_PUNCTUATION] = "PUNCTUATION",
    [TOKEN_ERROR] = "ERROR",
};

// Combine token type and token index 32 bit each
#define TOKEN_MASK_LOW32 0xFFFFFFFFU

#define get_token_type(token) ((token) & TOKEN_MASK_LOW32)

#define get_token_index(token) ((token) >> 32)

static inline uint64_t make_token_id(LexerTokenType type, uint32_t index) {
    return ((uint64_t)index << 32) | (uint64_t)type;
}

typedef struct {
    uint64_t id;
    const char *start;
    const char *end;
} LexerToken;

typedef struct {
    size_t bol;
    size_t cur;
    size_t row;
} LexerState;

typedef struct {
    const char *start;
    const char *end;
} ML_Span;

typedef struct {
    // sl & ml comments
    const char **sl_comments;
    size_t sl_comments_size;
    ML_Span *ml_comments;
    size_t ml_comments_size;
    // punctuation
    const char **puncts;
    size_t puncts_size;
    // keywords
    const char **keywords;
    size_t keywords_size;
    // custom functions
    bool (*is_keyword_start)(char c);
    bool (*is_keyword_char)(char c);

} Config;

typedef struct {
    const char *buffer;
    size_t buffer_size;

    LexerState state;
    Config config;
} Lexer;

bool lexer_default_is_keyword_start(char c) {
    return isalpha(c) || c == '_';
}

bool lexer_default_is_keyword_char(char c) {
    return isalnum(c) || c == '_';
}

Lexer lexer_create(const char *buffer, size_t buffer_size, Config config) {
    return (Lexer){.buffer = buffer,
                   .buffer_size = buffer_size,
                   .state = (LexerState){.bol = 0, .cur = 0, .row = 0},
                   .config = config};
}

static bool is_at_end(Lexer *l) {
    return l->state.cur >= l->buffer_size;
}
static char peek(Lexer *l) {
    return l->buffer[l->state.cur];
}

static char advance(Lexer *l) {
    char c = l->buffer[l->state.cur];
    if (c == '\n') {
        l->state.row++;
        l->state.bol = l->state.cur;
    }
    l->state.cur++;
    return c;
}
static void advance_n(Lexer *l, size_t n) {
    for (size_t i = 0; i < n; i++) {
        advance(l);
    }
}

static bool check_str(Lexer *l, const char *str) {
    size_t len = strlen(str);
    if (memcmp(l->buffer + l->state.cur, str, len) == 0)
        return true;
    return false;
}

static LexerToken error_token(const char *message) {
    fprintf(stderr, "Error: %s\n", message);
    return (LexerToken){.id = make_token_id(TOKEN_ERROR, 0),
                        .start = message,
                        .end = message + strlen(message)};
}

static void skip_whitespace(Lexer *l) {
    while (!is_at_end(l) && isspace(peek(l))) {
        advance(l);
    }
}

static bool skip_comment(Lexer *l) {
    // Skip sl comment
    for (size_t i = 0; l->config.sl_comments && i < l->config.sl_comments_size;
         i++) {
        if (check_str(l, l->config.sl_comments[i])) {
            while (!is_at_end(l) && peek(l) != '\n') {
                advance(l);
            }
            return true;
        }
    }
    // Skip ml comment
    for (size_t i = 0; l->config.ml_comments && i < l->config.ml_comments_size;
         i++) {
        const char *start = l->config.ml_comments[i].start;
        const char *end = l->config.ml_comments[i].end;
        if (check_str(l, start)) {
            advance_n(l, strlen(start));
            while (!is_at_end(l) && !check_str(l, end))
                advance(l);

            if (check_str(l, end))
                advance_n(l, strlen(end));
            return true;
        }
    }
    return false;
}

// TODO: add logic for identifier
// customizable function should check if condition for identifier is met
bool lexer_next(Lexer *l, LexerToken *t) {

    // Skip whitespace
    skip_whitespace(l);

    // Skip comments
    while (skip_comment(l))
        skip_whitespace(l);

    // Check if at end
    if (is_at_end(l)) {
        t->id = make_token_id(TOKEN_END, 0);
        t->start = t->end = l->buffer + l->state.cur;
        return false;
    }
    // Start of token
    memset(t, 0, sizeof(*t));
    t->start = l->buffer + l->state.cur;
    t->end = t->start;

    // Punctuation
    for (size_t i = 0; i < l->config.puncts_size; i++) {
        if (check_str(l, l->config.puncts[i])) {
            advance_n(l, strlen(l->config.puncts[i]));
            t->end = l->buffer + l->state.cur;
            t->id = make_token_id(TOKEN_PUNCTUATION, (uint32_t)i);
            return true;
        }
    }
    // Number
    if (isdigit(peek(l))) {
        while (!is_at_end(l) && isdigit((unsigned char)peek(l)))
            advance(l);
        t->end = l->buffer + l->state.cur;
        t->id = make_token_id(TOKEN_NUMBER, 0);
        return true;
    }

    // Keywords
    if (l->config.is_keyword_start(peek(l))) {
        while (!is_at_end(l) && l->config.is_keyword_char(peek(l)))
            advance(l);
        t->end = l->buffer + l->state.cur;

        // Check if keyword.
        // Compare lengths FIRST. Using the scanned token's length as the
        // memcmp count is wrong in both directions: a shorter token
        // prefix-matches ("ME" would become MEMORY, "NO" would become NONE),
        // and a longer one reads past the end of the keyword literal
        // ("NOBODY" vs the 5-byte "NONE").
        size_t tlen = (size_t)(t->end - t->start);
        for (size_t i = 0; i < l->config.keywords_size; i++) {
            if (strlen(l->config.keywords[i]) == tlen &&
                memcmp(t->start, l->config.keywords[i], tlen) == 0) {
                t->id = make_token_id(TOKEN_KEYWORD, (uint32_t)i);
                return true;
            }
        }
        t->id = make_token_id(TOKEN_SYMBOL, 0);
        return true;
    }
    // Check for unrecognized character
    {
        advance(l);
        *t = error_token("Unrecognized character");
        // Returning false => caller sees an ERROR token
        return false;
    }
}

#ifdef __cplusplus
}
#endif

#endif // LEXER_H
