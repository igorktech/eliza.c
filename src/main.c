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
#include <sys/ioctl.h>
#include <unistd.h>

#define MAX_INPUT 1024

typedef struct {
    const char *orange, *amber, *reset;
} Palette;

static Palette terminal_palette(void) {
    const char *term = getenv("TERM");
    const char *no_color = getenv("NO_COLOR");
    if ((term && !strcmp(term, "dumb")) || (no_color && *no_color))
        return (Palette){"", "", ""};
    return (Palette){"\033[1;38;5;208m", "\033[0;38;5;215m", "\033[0m"};
}

static void welcome(Palette p) {
    static const char logo[] =
        "    EEEEEE  LL      IIII  ZZZZZZ   AAAA       CCCCC\n"
        "    EE      LL       II      ZZ   AA  AA     CC\n"
        "    EEEEE   LL       II     ZZ    AAAAAA     CC\n"
        "    EE      LL       II    ZZ     AA  AA     CC\n"
        "    EEEEEE  LLLLLL  IIII  ZZZZZZ  AA  AA  ..  CCCCC\n";
    struct winsize size = {0};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col &&
        size.ws_col < 54) {
        printf("\n  %sELIZA.C%s\n  %sCtrl-D to exit%s\n\n", p.orange, p.reset,
               p.amber, p.reset);
        return;
    }

    printf("\n%s%s\n", p.orange, logo);
    printf("%s  A C recreation of Joseph Weizenbaum's ELIZA (1966).\n"
           "  Type QUIT or press Ctrl-D to leave.%s\n\n",
           p.amber, p.reset);
}

static void say(const Palette *p, const char *message) {
    if (p)
        printf("  %sELIZA.C:%s %s%s\n", p->orange, p->amber, message, p->reset);
    else
        printf("%s\n\n", message);
}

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

    // Keep redirected transcripts identical to the viewer and simulator.
    bool interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    Palette palette = terminal_palette();
    const Palette *ui = interactive ? &palette : NULL;
    if (ui)
        welcome(*ui);
    say(ui, engine.script.start_message);

    char line[MAX_INPUT];
    for (;;) {
        if (ui) {
            printf("      %sYOU:%s ", ui->amber, ui->reset);
            fflush(stdout);
        }
        if (!fgets(line, sizeof(line), stdin)) {
            if (ui)
                putchar('\n');
            break;
        }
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
        say(ui, reply);
        free(reply);
    }

    engine.cleanup(&engine);
    return EXIT_SUCCESS;
}
