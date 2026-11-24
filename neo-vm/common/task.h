#ifndef NEO_TASK_H
#define NEO_TASK_H
#include "launch.h"
#include "launcher.h"
typedef struct {
    neo_session *session;
    neo_services *services;
    neo_ports ports;
    neo_events events;
    neo_handle output;
    const neo_code_platform *platform;
    int32_t result;
    bool finished;
    char failure[192], log[4097];
    size_t output_offset, log_length;
} neo_program_task;
const char *neo_task_start(neo_program_task *, const char *, const char *, bool, const neo_code_platform *);
const char *neo_task_start_profile(neo_program_task *, const char *, const neo_launch_profile *, const neo_code_platform *);
void neo_task_poll(neo_program_task *);
void neo_task_close(neo_program_task *);
void neo_task_stop(neo_program_task *);
#endif
