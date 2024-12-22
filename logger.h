#ifndef LOGGER_H
#define LOGGER_H

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdarg.h>
#include <time.h>

typedef enum {
    TRACE,
    DEBUG,
    INFO,
    SUCCESS,
    WARNING,
    ERROR,
    FATAL,
    OFF
} LoggerLevel;

typedef struct {
    FILE *fp;
    LoggerLevel level;
} Logger;

int init_logger(Logger *const logger, const LoggerLevel level,
                const char *filename, const bool write_to_file);
void log_log(const Logger *const logger, LoggerLevel const level,
                 const char *file, size_t line, const char *fmt, ...);

#define log_trace(logger, ...)                                                 \
    log_log(logger, TRACE, __FILE__, __LINE__, __VA_ARGS__)
#define log_debug(logger, ...)                                                 \
    log_log(logger, DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define log_info(logger, ...)                                                  \
    log_log(logger, INFO, __FILE__, __LINE__, __VA_ARGS__)
#define log_success(logger, ...)                                               \
    log_log(logger, SUCCESS, __FILE__, __LINE__, __VA_ARGS__)
#define log_warning(logger, ...)                                                  \
    log_log(logger, WARNING, __FILE__, __LINE__, __VA_ARGS__)
#define log_error(logger, ...)                                                 \
    log_log(logger, ERROR, __FILE__, __LINE__, __VA_ARGS__)
#define log_fatal(logger, ...)                                                 \
    log_log(logger, FATAL, __FILE__, __LINE__, __VA_ARGS__)

void close_logger(Logger *logger);

#endif //LOGGER_H
