#include "task.h"
#include "platform.h"
#include <stdio.h>
#include <string.h>

static void neo_task_complete(void *context, const char *id, const char *failure, int32_t result) {
    neo_program_task *task=context; (void)id;
    if (failure) { snprintf(task->failure,sizeof(task->failure),"%s",failure); }
    else { task->result=result; }
}
void neo_task_close(neo_program_task *task) {
    neo_events_close(&task->events); neo_ports_close(&task->ports);
    neo_session_close(task->session); neo_services_close(task->services);
    memset(task,0,sizeof(*task));
}
void neo_task_stop(neo_program_task *task) {
    char log[4097],failure[192]; strcpy(log,task->log); strcpy(failure,task->failure);
    int32_t result=task->result; size_t length=task->log_length;
    neo_task_close(task); task->finished=true; task->result=result; task->log_length=length;
    strcpy(task->log,log); strcpy(task->failure,failure);
}
const char *neo_task_start(neo_program_task *task, const char *source, const char *object,
                           bool full, const neo_code_platform *platform) {
    neo_launch_profile profile={0}; profile.full=full;
    if (object) { snprintf(profile.program,sizeof(profile.program),"%s",object); }
    return neo_task_start_profile(task,source,&profile,platform);
}
const char *neo_task_start_profile(neo_program_task *task, const char *source,
                                   const neo_launch_profile *profile, const neo_code_platform *platform) {
    neo_task_close(task); task->platform=platform;
    char receiver[64], selector[64], package[64];
    const char *args[NEO_PROGRAM_ARGUMENTS];
    if (profile->argument_count>NEO_PROGRAM_ARGUMENTS || profile->store_count>NEO_PROFILE_STORES) { return "invalid launch profile"; }
    for (size_t i=0;i<profile->argument_count;++i) { args[i]=profile->arguments[i]; }
    const char *failure=neo_program_open(source,*profile->program ? profile->program : NULL,args,profile->argument_count,profile->full,&task->session,receiver,selector,package);
    neo_status status=NEO_OK;
    if (!failure) { status=neo_platform_services(false,&task->services); task->ports.services=task->services; }
    if (!failure && status==NEO_OK) {
        status=neo_services_memory_stream(task->services,NEO_RIGHT_READ|NEO_RIGHT_WRITE,NULL,0,&task->output);
    }
    if (!failure && status==NEO_OK) { status=neo_ports_bind(&task->ports,package,"output",task->output,NEO_RIGHT_WRITE); }
    if (!failure && status==NEO_OK) { status=neo_ports_bind(&task->ports,package,"error",task->output,NEO_RIGHT_WRITE); }
    neo_handle input;
    if (!failure && status==NEO_OK) { status=neo_services_memory_stream(task->services,NEO_RIGHT_READ,NULL,0,&input); }
    if (!failure && status==NEO_OK) { status=neo_ports_bind(&task->ports,package,"input",input,NEO_RIGHT_READ); }
    for (size_t i=0;!failure && status==NEO_OK && i<profile->store_count;++i) {
        neo_handle root;
        const neo_profile_store *store=&profile->stores[i];
        status=neo_services_root(task->services,store->path,store->rights,&root);
        if (status==NEO_OK) { status=neo_ports_bind(&task->ports,package,store->name,root,store->rights); }
    }
    if (!failure && status!=NEO_OK) { failure=neo_status_name(status); }
    if (!failure) {
        task->events.platform=neo_native_event_platform();
        task->events.complete=neo_task_complete; task->events.completion_context=task;
        neo_session_io(task->session,neo_ports_submit,&task->ports);
        neo_session_schedule(task->session,neo_events_schedule,&task->events);
        failure=neo_session_send(task->session,receiver,selector,platform,&task->result);
    }
    if (failure) { snprintf(task->failure,sizeof(task->failure),"%s",failure); task->finished=true; }
    return failure;
}
void neo_task_poll(neo_program_task *task) {
    if (!task->session || task->finished) { return; }
    neo_events_poll(&task->events,task->session,task->platform);
    const char *failure=task->failure[0] ? task->failure : neo_ports_poll(&task->ports,task->session,task->platform);
    if (failure && failure!=task->failure) { snprintf(task->failure,sizeof(task->failure),"%s",failure); }
    unsigned char bytes[256]; size_t length=0;
    while (neo_services_memory_read(task->services,task->output,task->output_offset,bytes,sizeof(bytes),&length)==NEO_OK && length) {
        task->output_offset+=length;
        if (task->log_length+length>4096) {
            size_t drop=task->log_length+length-4096;
            memmove(task->log,task->log+drop,task->log_length-drop); task->log_length-=drop;
        }
        for (size_t i=0;i<length;++i) { task->log[task->log_length++]=bytes[i] ? (char)bytes[i] : '?'; }
        task->log[task->log_length]=0;
    }
    bool pending=neo_ports_pending(&task->ports);
    for (size_t i=0;i<NEO_EVENT_LIMIT;++i) { pending=pending || task->events.items[i].active; }
    task->finished=task->failure[0] || !pending;
}
