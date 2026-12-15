/*
 * ELIZA - interactive driver.
 *
 *   ./build/eliza [script]      (default: scripts/doctor.txt)
 *
 * Type "quit" or send EOF (Ctrl-D) to leave.
 */
#include "eliza.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h> /* strcasecmp */

#define MAX_INPUT 1024

static void chomp(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = '\0';
}

static bool is_quit(const char *s) {
    return strcasecmp(s, "quit") == 0 || strcasecmp(s, "exit") == 0 ||
           strcasecmp(s, "bye") == 0;
}

int main(int argc, char *argv[]) {
    const char *script_file = (argc > 1) ? argv[1] : "scripts/doctor.txt";

    ElizaEngine engine;
    if (!eliza_engine_init(&engine, (char *)script_file)) {
        fprintf(stderr, "eliza: could not load script \"%s\"\n", script_file);
        return EXIT_FAILURE;
    }

    printf("%s\n\n", engine.script.start_message);

    char line[MAX_INPUT];
    while (fgets(line, (int)sizeof(line), stdin)) {
        chomp(line);
        if (is_quit(line))
            break;
        if (line[0] == '\0')
            continue;

        char *reply = engine.respond(&engine, line);
        if (!reply) {
            fprintf(stderr, "eliza: failed to generate a response\n");
            break;
        }
        printf("%s\n\n", reply);
        free(reply);
    }

    engine.cleanup(&engine);
    return EXIT_SUCCESS;
}
