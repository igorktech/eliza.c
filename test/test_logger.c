#define LOGGER_IMPLEMENTATION
#include "logger.h"
#include <stdbool.h>
#include <stdio.h>

void moduleA_doSomething();

int main() {
    /* Logger logger; */

    // Initialize the logger to write to a file
    if (init_logger(&g_logger, TRACE, "application.log", true) != 0) {
        fprintf(stderr, "Failed to initialize logger\n");
        return 1;
    }

    // Log messages with various levels and formatting
    log_log(&g_logger, TRACE, __FILE__, __LINE__, "This is a trace message: %d",
            123);
    log_log(&g_logger, DEBUG, __FILE__, __LINE__, "This is a debug message: %s",
            "debug");
    log_log(&g_logger, INFO, __FILE__, __LINE__, "This is an info message.");
    log_log(&g_logger, SUCCESS, __FILE__, __LINE__,
            "This is a success message with value: %.2f", 3.14);
    log_log(&g_logger, WARNING, __FILE__, __LINE__, "This is a warn message.");
    log_log(&g_logger, ERROR, __FILE__, __LINE__,
            "This is an error message with code: %d", 404);
    log_log(&g_logger, FATAL, __FILE__, __LINE__, "This is a fatal message.");

    // Close the logger
    close_logger(&g_logger);

    // Initialize the logger to write to stderr
    if (init_logger(&g_logger, TRACE, NULL, false) != 0) {
        fprintf(stderr, "Failed to initialize logger\n");
        return 1;
    }

    // Log messages with various levels and formatting
    log_log(&g_logger, TRACE, __FILE__, __LINE__,
            "This is a trace message to stderr: %d", 123);
    log_log(&g_logger, DEBUG, __FILE__, __LINE__,
            "This is a debug message to stderr: %s", "debug");
    log_log(&g_logger, INFO, __FILE__, __LINE__,
            "This is an info message to stderr.");
    log_log(&g_logger, SUCCESS, __FILE__, __LINE__,
            "This is a success message to stderr with value: %.2f", 3.14);
    log_log(&g_logger, WARNING, __FILE__, __LINE__,
            "This is a warn message to stderr.");
    log_log(&g_logger, ERROR, __FILE__, __LINE__,
            "This is an error message to stderr with code: %d", 404);
    log_log(&g_logger, FATAL, __FILE__, __LINE__,
            "This is a fatal message to stderr.");

    // Log messages with various levels and formatting
    log_trace(&g_logger, "This is a trace message to stderr: %d", 123);
    log_debug(&g_logger, "This is a debug message to stderr: %s", "debug");
    log_info(&g_logger, "This is an info message to stderr.");
    log_success(&g_logger,
                "This is a success message to stderr with value: %.2f", 3.14);
    log_warning(&g_logger, "This is a warn message to stderr.");
    log_error(&g_logger, "This is an error message to stderr with code: %d",
              404);
    log_fatal(&g_logger, "This is a fatal message to stderr.");

    // Now call a function from moduleA
    moduleA_doSomething();

    // Close the logger
    close_logger(&g_logger);

    return 0;
}
