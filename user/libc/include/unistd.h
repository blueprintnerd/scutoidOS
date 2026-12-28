#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int chdir(const char *path);        // where fopen() and the rest look, if a path doesn't start with /
#ifdef __cplusplus
}
#endif
