#undef assert
#ifdef NDEBUG
#define assert(x) ((void)0)
#else
#include <stdio.h>
#include <stdlib.h>
#define assert(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: this isn't true: %s\n", __FILE__, __LINE__, #x), abort()))
#endif
