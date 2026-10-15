#ifndef APEX3_APEX3_H
#define APEX3_APEX3_H

/*
 * Apex3 public C ABI.
 *
 * This is the stable interface used to embed the Apex3 runtime inside host
 * applications (the same idea as hosting the CLR or the Zend engine). The
 * header is intentionally C-compatible so it can be consumed from C and C++.
 */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APEX3_VERSION_STRING "0.1.0"

typedef struct apex3_engine apex3_engine;

/* Returns the Apex3 runtime version string, e.g. "0.1.0". */
const char* apex3_version(void);

/* Creates a new engine instance. Caller owns the result and must free it with
 * apex3_destroy. Returns NULL on allocation failure. */
apex3_engine* apex3_create(void);

/* Destroys an engine instance created by apex3_create. */
void apex3_destroy(apex3_engine* engine);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* APEX3_APEX3_H */
