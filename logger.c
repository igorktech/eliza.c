#include "logger.h"
#include <stdlib.h>

#ifdef LOG_COLOR
const char *color_codes[] = {
    "\x1b[34m",   // TRACE: Blue
    "\x1b[36m",   // DEBUG: Cyan
    "\x1b[32m",   // INFO: Green
    "\x1b[92m",   // SUCCESS: Bright Green
    "\x1b[33m",   // WARN: Yellow
    "\x1b[31m",   // ERROR: Red
    "\x1b[1;31m", // FATAL: Bold Red
    ""            // OFF: No color
};
const char *color_reset = "\x1b[0m";
#else
const char *color_codes[] = {"", "", "", "", "", "", "", ""};
const char *color_reset = "";
#endif

const char *level_name[] = {"TRACE", "DEBUG", "INFO",  "SUCCESS",
                            "WARN",  "ERROR", "FATAL", "OFF"};

static const char *current_time() {
    static char buffer[20];
    time_t t = time(NULL);
    struct tm *time_info = localtime(&t);
    strftime(buffer, 20, "%Y-%m-%d %H:%M:%S", time_info);
    return buffer;
}

int init_logger(Logger *const logger, const LoggerLevel level,
                const char *filename, const bool write_to_file) {
    logger->level = level;
    if (write_to_file) {
        if ((logger->fp = fopen(filename, "a")) == NULL)
            return -1;
    } else {
        logger->fp = stderr;
    }
    return 0;
}
void log_log(const Logger *const logger, LoggerLevel const level,
                 const char *file, size_t line, const char *fmt, ...) {
    if (logger->fp == NULL || level < logger->level || logger->level == OFF)
        return;

#ifdef LOG_COLOR
    const char *color_code = color_codes[level];
#else
    const char *color_code = "";
#endif

    fprintf(logger->fp, "%s[%s] [%s] [%s:%zu] ", color_code, current_time(),
            level_name[level], file, line);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(logger->fp, fmt, ap);
    va_end(ap);

    fprintf(logger->fp, "%s\n", color_reset);
    fflush(logger->fp);
}

void close_logger(Logger *logger) {
    if (logger->fp != NULL && logger->fp != stderr) {
        fclose(logger->fp);
        logger->fp = NULL;
    }
}

