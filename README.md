# ELIZA in C

A rule-based ELIZA engine in C with a command-line interface and a historical
DOCTOR conversation script. The core loads scripts, ranks keywords, matches
decomposition patterns, reassembles replies, and handles conversation memory.

![ELIZA.C in amber on a black terminal, greeting the user and waiting at the YOU prompt](assets/eliza-c.png)

## Build and run

Requirements: a C11 compiler, POSIX string functions, and Make (macOS or Linux).
Run these commands from the repository root:

```sh
make
./build/eliza
```

The default script is `scripts/doctor.txt`. To use another script:

```sh
./build/eliza path/to/script.txt
```

Type `quit`, `exit`, or `bye`, or send EOF to leave.

## Tests

```sh
make test
make ASAN=1 all test
make clean
```

The five test programs cover script loading and conversation behavior,
decomposition matching, lexing, SLIP primitives, and shared utilities.
Sanitizers require compiler support and use a separate `build/asan/` directory.

## Structure

```text
src/               Engine, headers, lexer, SLIP, utilities, and CLI
tests/             Core tests, test helpers, and script fixtures
scripts/doctor.txt  Conversation rules and their original attribution
Makefile           Core build and test targets
```

To embed the engine, include `src/eliza.h` and compile `src/eliza.c`,
`src/utils.c`, and `src/slip.c` with `-Isrc` and
`-D_POSIX_C_SOURCE=200809L`. Initialize an `ElizaEngine` with
`eliza_engine_init`, call `eliza_engine_respond` for each input, free each
returned reply, and finish with `eliza_engine_cleanup`.

## Attribution

The bundled conversation script retains Anthony Hay's December 2020
transcription notes for Joseph Weizenbaum's January 1966 CACM appendix.
The SLIP implementation and its tests retain their source references.
