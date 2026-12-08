#ifndef APEX3_APEX3_H
#define APEX3_APEX3_H

/*
 * Apex3 public C ABI.
 *
 * This is the interface used to embed the Apex3 runtime inside host
 * applications. The header is intentionally C-compatible so it can be
 * consumed from C and C++.
 */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APEX3_VERSION_STRING "0.2.0"

typedef struct apex3_engine apex3_engine;

/* A borrowed buffer set filled by apex3_execute(). Call apex3_result_free()
 * when done; fields are NULL when empty. */
typedef struct apex3_result {
    int ok;
    char* output;
    char* error;
} apex3_result;

/* Returns the Apex3 runtime version string, e.g. "0.2.0". */
const char* apex3_version(void);

/* Creates a new engine instance. Caller owns the result and must free it with
 * apex3_destroy. Returns NULL on allocation failure. */
apex3_engine* apex3_create(void);

/* Destroys an engine instance created by apex3_create. */
void apex3_destroy(apex3_engine* engine);

/* Initializes a result before passing it to apex3_execute(). */
void apex3_result_init(apex3_result* result);

/* Frees buffers owned by a result. Safe to call repeatedly. */
void apex3_result_free(apex3_result* result);

/* Executes one source string with default configuration. Returns 1 on success
 * and 0 on syntax/runtime failure; `result` always receives output/error text.
 * No C++ exception crosses this boundary. */
int apex3_execute(apex3_engine* engine, const char* source,
                  apex3_result* result);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* APEX3_APEX3_H */
