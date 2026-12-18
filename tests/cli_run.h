// SPDX-License-Identifier: MPL-2.0
#ifndef SIGIL_TEST_CLI_RUN_H
#define SIGIL_TEST_CLI_RUN_H

/* Running sigil(1) from a test and reading what it printed. */

#include "test_fs.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#else
#include <sys/wait.h>
#endif

/* Runs the CLI with `args`, its stdout in `out`; its exit status, or -1 when
 * it couldn't be started or didn't exit. */
static int cli_run(const char *cli, const char *args, char *out, size_t cap) {
    char command[8192];
#ifdef _WIN32
    snprintf(command, sizeof(command), "\"\"%s\" %s\"", cli, args);
#else
    snprintf(command, sizeof(command), "\"%s\" %s", cli, args);
#endif
    FILE *p = popen(command, "r");
    if (!p) return -1;
    size_t n = fread(out, 1, cap - 1, p);
    out[n] = '\0';
    int status = pclose(p);
#ifdef _WIN32
    return status;
#else
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

/* The string value of the first `"key":"..."` in `json`, or "". */
static const char *cli_field(const char *json, const char *key) {
    static char value[256];
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    const char *at = strstr(json, pattern);
    value[0] = '\0';
    if (!at) return value;
    at += strlen(pattern);
    size_t n = strcspn(at, "\"");
    if (n >= sizeof(value)) n = sizeof(value) - 1;
    memcpy(value, at, n);
    value[n] = '\0';
    return value;
}

static long cli_file_size(const char *path) {
    FILE *f = test_fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

#endif
