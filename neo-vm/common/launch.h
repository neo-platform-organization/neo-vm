#ifndef NEO_LAUNCH_H
#define NEO_LAUNCH_H
#include "jit.h"
#include "events.h"
#include "ports.h"
/* Inert inspection/export and an explicit execution diagnostic. These do not
   implement the later script lifecycle or graphical presentation manager. */
int neo_launch_command(const char *, const char *, const char *, const neo_code_platform *);
/* Borrow the same live image and event queues. No new image/app is instantiated. */
int neo_repl_session(neo_session **, neo_events *, neo_ports *, const neo_code_platform *);
typedef struct {
    const char *name,*path;
    unsigned rights;
    neo_service_query query;
} neo_launch_grant;
typedef struct { const char *path, *key; bool resume; } neo_launch_checkpoint;
const char *neo_program_open(const char *, const char *, const char *const *, size_t, bool,
                            neo_session **, char [64], char [64], char [64]);
int neo_program_run(const char *, const char *, const char *const *, size_t, const neo_launch_grant *, size_t,
                    const neo_launch_checkpoint *, bool, bool, bool, bool,
                    const neo_code_platform *);
#endif
