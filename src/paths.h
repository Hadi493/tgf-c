#ifndef TGF_PATHS_H_
#define TGF_PATHS_H_

#include <stddef.h>

#define TGF_PATH_MAX 4096

int paths_config_file(char *out, size_t n);
int paths_state_dir(char *out, size_t n);
int paths_state_file(const char *name, char *out, size_t n);

#endif
