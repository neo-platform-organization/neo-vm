#ifndef NEO_LIBRARY_H
#define NEO_LIBRARY_H
#include "platform.h"
const char *neo_library_validate(const char *);
neo_status neo_library_read(neo_services *, neo_handle, const char *, char [65537], uint64_t *);
neo_status neo_library_put(neo_services *, neo_handle, const char *, uint64_t, const char *, uint64_t *);
neo_status neo_library_read_file(neo_services *,neo_handle,const char *,char [65537]);
neo_status neo_library_sources(neo_services *,neo_handle,neo_directory_entry *,size_t,size_t *);
int neo_library_command(int, char **, const neo_code_platform *);
#endif
