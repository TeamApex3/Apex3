#include "apex3/apex3.h"

#include <cstdlib>

struct apex3_engine {
    int reserved;
};

extern "C" const char* apex3_version(void) {
    return APEX3_VERSION_STRING;
}

extern "C" apex3_engine* apex3_create(void) {
    apex3_engine* engine = static_cast<apex3_engine*>(std::malloc(sizeof(apex3_engine)));
    if (engine) engine->reserved = 0;
    return engine;
}

extern "C" void apex3_destroy(apex3_engine* engine) {
    std::free(engine);
}
