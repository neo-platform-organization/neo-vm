#include "ports.h"
#include "platform.h"
#include <stdio.h>
#include <string.h>

#define NEO_PORT_CHECK(value) do { if (!(value)) { fprintf(stderr,"port test line %d: %s (%s)\n",__LINE__,#value,failure ? failure : "no send error"); goto done; } } while (0)
static const char *neo_ports_drain(neo_ports *ports, neo_session *session, const neo_code_platform *platform) {
    for (unsigned i=0; i<64 && neo_ports_pending(ports); ++i) {
        const char *failure=neo_ports_poll(ports,session,platform);
        if (failure) { return failure; }
    }
    return neo_ports_pending(ports) ? "I/O did not finish" : NULL;
}
static bool neo_ports_contents(neo_services *services, neo_handle handle, const char *expected) {
    uint64_t id=0; neo_completion completion;
    if (neo_services_submit(services,handle,NEO_IO_READ,NULL,64,0,&id)!=NEO_OK) { return false; }
    neo_services_poll(services);
    if (neo_services_next(services,&completion)!=NEO_OK) { return false; }
    bool passed=completion.id==id && completion.status==NEO_OK && completion.length==strlen(expected) &&
        !memcmp(completion.bytes,expected,completion.length);
    neo_services_release(services,id); return passed;
}
typedef struct { uint64_t now; unsigned entropy_calls; } neo_query_fixture;

static uint64_t neo_query_clock(void *context) { return ((neo_query_fixture *)context)->now; }

static neo_status neo_query_entropy(void *context,void *output,size_t length) {
    neo_query_fixture *fixture=context;
    ++fixture->entropy_calls;
    unsigned char *bytes=output;
    for (size_t i=0;i<length;++i) { bytes[i]=(unsigned char)(i+1u); }
    return NEO_OK;
}

static neo_status neo_query_machine(void *context,neo_machine *machine) {
    (void)context;
    *machine=(neo_machine){4096,8,64,1};
    return NEO_OK;
}

static bool neo_query_selftest(const neo_code_platform *platform) {
    const char *source="(warp 1 (entry app idle) (object app (package demo) "
        "(slot status 0) (slot length 0) (slot data #) (handler idle 0) "
        "(handler noise (io-read noise self done 24)) (handler time (io-read time self done 8)) "
        "(handler machine (io-read machine self done 20)) (handler small (io-read time self done 7)) "
        "(handler write (io-write noise self done #01)) "
        "(handler stream (io-write output self done #01)) "
        "(handler done data status length request (do (set-bytes self data data) (set self status status) (set self length length))) "
        "(handler status (get self status)) (handler length (get self length)) (handler data (return-bytes (get self data)))) "
        "(object outsider (package other) (handler noise (io-read noise self done 24)) (handler done a b c d 0)))";
    neo_query_fixture fixture={1000,0};
    neo_service_backend backend={.clock_ns=neo_query_clock,.entropy=neo_query_entropy,.machine=neo_query_machine};
    neo_services *services=NULL;
    neo_session *session=NULL;
    neo_ports ports={0};
    const char *failure=NULL;
    bool passed=false;
    int32_t value=0;
    char data[NEO_TEXT_RESULT_CAPACITY];
    NEO_PORT_CHECK(neo_services_open(&backend,&fixture,(neo_capabilities){.entropy=true},&services)==NEO_OK);
    ports.services=services;
    NEO_PORT_CHECK(!neo_session_open(source,&session) && !neo_session_io(session,neo_ports_submit,&ports));
    NEO_PORT_CHECK(neo_ports_bind_query(&ports,"demo","noise",NEO_QUERY_ENTROPY)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind_query(&ports,"demo","time",NEO_QUERY_CLOCK)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind_query(&ports,"demo","machine",NEO_QUERY_MACHINE)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind_query(&ports,"demo","noise",NEO_QUERY_ENTROPY)==NEO_CONFLICT);
    NEO_PORT_CHECK(neo_ports_bind_query(&ports,"demo","invalid",NEO_QUERY_NONE)==NEO_INVALID);
    NEO_PORT_CHECK(!neo_session_send(session,"app","noise",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform) && fixture.entropy_calls==1);
    NEO_PORT_CHECK(!neo_session_receive_sequence(session,"app","data",NULL,0,platform,'#',data));
    NEO_PORT_CHECK(!strcmp(data,"#0102030405060708090a0b0c0d0e0f101112131415161718"));
    failure=neo_session_send(session,"outsider","noise",platform,&value);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O channel access denied") && fixture.entropy_calls==1);
    failure=neo_session_send(session,"app","write",platform,&value);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O channel access denied"));
    NEO_PORT_CHECK(!neo_session_send(session,"app","time",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_receive_sequence(session,"app","data",NULL,0,platform,'#',data));
    NEO_PORT_CHECK(!strcmp(data,"#e803000000000000"));
    fixture.now=UINT64_MAX;
    NEO_PORT_CHECK(!neo_session_send(session,"app","time",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform) && !neo_ports_pending(&ports));
    NEO_PORT_CHECK(!neo_session_receive_sequence(session,"app","data",NULL,0,platform,'#',data));
    NEO_PORT_CHECK(!strcmp(data,"#ffffffffffffffff"));
    neo_handle output;
    NEO_PORT_CHECK(neo_services_memory_stream(services,NEO_RIGHT_READ|NEO_RIGHT_WRITE,NULL,0,&output)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind(&ports,"demo","output",output,NEO_RIGHT_WRITE)==NEO_OK);
    NEO_PORT_CHECK(!neo_session_send(session,"app","stream",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform) && !neo_ports_pending(&ports));
    NEO_PORT_CHECK(!neo_session_send(session,"app","status",platform,&value) && value==NEO_EXHAUSTED);
    unsigned char observed=0; size_t observed_length=0;
    NEO_PORT_CHECK(neo_services_memory_read(services,output,0,&observed,1,&observed_length)==NEO_OK && !observed_length);
    fixture.now=1000;
    NEO_PORT_CHECK(!neo_session_send(session,"app","stream",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform) && !neo_ports_pending(&ports));
    NEO_PORT_CHECK(neo_services_memory_read(services,output,0,&observed,1,&observed_length)==NEO_OK && observed_length==1 && observed==1);
    NEO_PORT_CHECK(!neo_session_send(session,"app","machine",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_receive_sequence(session,"app","data",NULL,0,platform,'#',data));
    NEO_PORT_CHECK(!strcmp(data,"#0010000008000000400000000100000000000000"));
    NEO_PORT_CHECK(!neo_session_send(session,"app","small",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"app","status",platform,&value) && value==NEO_TRUNCATED);
    NEO_PORT_CHECK(!neo_session_send(session,"app","length",platform,&value) && !value);

    /* Accepted work retains the alias generation. Rebinding the same spelling
       must not let queued work borrow the new grant or consume entropy. */
    NEO_PORT_CHECK(!neo_session_send(session,"app","noise",platform,&value));
    NEO_PORT_CHECK(neo_ports_unbind(&ports,"demo","noise")==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind_query(&ports,"demo","noise",NEO_QUERY_ENTROPY)==NEO_OK);
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform) && fixture.entropy_calls==1);
    NEO_PORT_CHECK(!neo_session_send(session,"app","status",platform,&value) && value==NEO_DENIED);
    NEO_PORT_CHECK(!neo_session_send(session,"app","noise",platform,&value));
    NEO_PORT_CHECK(!neo_session_clone(&session,1,"app","copy"));
    failure=neo_ports_poll(&ports,session,platform);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O completion targets a stale graph revision") && fixture.entropy_calls==1);

    unsigned char buffer[20]; size_t length=0;
    memset(buffer,0xa5,sizeof(buffer));
    NEO_PORT_CHECK(neo_services_query(services,NEO_QUERY_CLOCK,buffer,7,&length)==NEO_TRUNCATED && length==8);
    for (size_t i=0;i<sizeof(buffer);++i) { NEO_PORT_CHECK(buffer[i]==0xa5); }
    neo_services_shutdown(services,NULL,NULL);
    NEO_PORT_CHECK(neo_services_query(services,NEO_QUERY_CLOCK,buffer,sizeof(buffer),&length)==NEO_CLOSED && !length);
    neo_ports_close(&ports); neo_services_close(services); services=NULL; ports.services=NULL;
    backend=(neo_service_backend){.clock_ns=neo_query_clock};
    NEO_PORT_CHECK(neo_services_open(&backend,&fixture,(neo_capabilities){0},&services)==NEO_OK);
    ports.services=services;
    NEO_PORT_CHECK(neo_ports_bind_query(&ports,"demo","noise",NEO_QUERY_ENTROPY)==NEO_OK);
    NEO_PORT_CHECK(!neo_session_send(session,"app","noise",platform,&value));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"app","status",platform,&value) && value==NEO_UNSUPPORTED);
    NEO_PORT_CHECK(neo_services_query(services,NEO_QUERY_MACHINE,buffer,sizeof(buffer),&length)==NEO_UNSUPPORTED && !length);
    passed=true;
done:
    neo_ports_close(&ports); neo_session_close(session); neo_services_close(services);
    if (passed) { puts("PASS graph service queries: portable bytes, explicit grants, revocation, stale revisions, truncation, unsupported and shutdown"); }
    return passed;
}

bool neo_ports_selftest(const neo_code_platform *platform) {
    if (!neo_query_selftest(platform)) { return false; }
    static const char source[]=
        "(warp 1 (entry client idle)"
        " (object client (package app) (slot status 0) (slot length 0) (slot revision 0) (slot blob #) (slot message \"old\")"
        "  (knight add a b (+ a b)) (handler idle 0)"
        "  (handler start (io-write output self done \"abc\"))"
        "  (handler read (io-read input self done 31))"
        "  (handler read-too-large (io-read input self done 512))"
        "  (handler bad (do (set self status 99) (io-write output self done \"discard\") (call self add 2147483647 1)))"
        "  (handler batch (do (io-write output self done \"first\") (io-write output self done \"second\")))"
        "  (handler denied-batch (do (set self status 99) (io-write output self done \"discard\") (io-write missing self done \"no\")))"
        "  (handler copy (do (io-write output self done (get self message)) (set-text self message \"changed\")))"
        "  (handler done payload status length request (do (set-bytes self blob payload) (set self status status) (set self length length)))"
        "  (handler store-save (store-write documents note (get self revision) self stored \"saved\"))"
        "  (handler store-read (store-read documents note self stored))"
        "  (handler store-large (store-write documents large 0 self stored (argument 0)))"
        "  (handler read-large (store-read documents large self stored))"
        "  (handler blob (return-bytes (get self blob)))"
        "  (handler store-list (store-list documents self stored))"
        "  (handler store-stale (store-write documents note 0 self stored \"wrong\"))"
        "  (handler store-delete (store-delete documents note (get self revision) self stored))"
        "  (handler store-escape (store-read documents ../note self stored))"
        "  (handler store-bad-batch (do (set self status 99) (store-write documents uncommitted 0 self stored \"no\") (store-read missing note self stored)))"
        "  (handler stored payload status length revision (do (set-bytes self blob payload) (set self status status) (set self length length) (set self revision revision)))"
        "  (handler revision (get self revision))"
        "  (handler status (get self status)) (handler length (get self length))"
        "  (handler arg (text-length (argument 0))) (handler argc (argument-count)))"
        " (object outsider (package other) (handler try (io-write output self done \"no\"))"
        "  (handler argc (argument-count)) (handler arg (text-length (argument 0)))"
        "  (handler done payload status length request 0)))";
    neo_services *services=NULL; neo_session *session=NULL;
    neo_ports ports={0}; neo_handle output, input; int32_t result=0; bool passed=false;
    const char *failure=NULL;
    NEO_PORT_CHECK(neo_services_headless(&services)==NEO_OK); ports.services=services;
    NEO_PORT_CHECK(!neo_session_open(source,&session));
    NEO_PORT_CHECK(neo_services_memory_stream(services,NEO_RIGHT_READ|NEO_RIGHT_WRITE,NULL,0,&output)==NEO_OK);
    NEO_PORT_CHECK(neo_services_memory_stream(services,NEO_RIGHT_READ,"input",5,&input)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind(&ports,"app","output",output,NEO_RIGHT_WRITE)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind(&ports,"app","input",input,NEO_RIGHT_READ)==NEO_OK);
    neo_session_io(session,neo_ports_submit,&ports);
    const char *arguments[]={"\"hello\""};
    NEO_PORT_CHECK(!neo_session_arguments(session,"app",arguments,1));
    NEO_PORT_CHECK(!neo_session_send(session,"client","arg",platform,&result) && result==5);
    NEO_PORT_CHECK(!neo_session_send(session,"outsider","argc",platform,&result) && result==0);
    failure=neo_session_send(session,"outsider","arg",platform,&result);
    NEO_PORT_CHECK(failure && !strcmp(failure,"program argument index out of bounds"));
    failure=neo_session_send(session,"outsider","try",platform,&result);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O channel access denied") && !neo_ports_pending(&ports));
    NEO_PORT_CHECK(!neo_session_send(session,"client","start",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(neo_ports_contents(services,output,"abc"));
    failure=neo_session_send(session,"client","bad",platform,&result);
    NEO_PORT_CHECK(failure && !strcmp(failure,"integer overflow") && !neo_ports_pending(&ports));
    failure=neo_session_send(session,"client","denied-batch",platform,&result);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O channel access denied") && !neo_ports_pending(&ports));
    NEO_PORT_CHECK(!neo_session_send(session,"client","status",platform,&result) && result==0);
    NEO_PORT_CHECK(!neo_session_send(session,"client","batch",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(neo_ports_contents(services,output,"firstsecond"));
    NEO_PORT_CHECK(!neo_session_send(session,"client","copy",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(neo_ports_contents(services,output,"old"));
    NEO_PORT_CHECK(!neo_session_send(session,"client","read",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","length",platform,&result) && result==5);
    NEO_PORT_CHECK(!neo_session_send(session,"client","read",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","status",platform,&result) && result==NEO_EOF);
    NEO_PORT_CHECK(!neo_session_send(session,"client","start",platform,&result));
    NEO_PORT_CHECK(neo_ports_unbind(&ports,"app","output")==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind(&ports,"app","output",output,NEO_RIGHT_WRITE)==NEO_OK);
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","status",platform,&result) && result==NEO_DENIED);
    /* A queued request cannot execute against definitions published later. */
    NEO_PORT_CHECK(!neo_session_send(session,"client","start",platform,&result));
    NEO_PORT_CHECK(!neo_session_reload(&session,1,source));
    failure=neo_ports_poll(&ports,session,platform);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O completion targets a stale graph revision"));
    NEO_PORT_CHECK(!neo_session_send(session,"client","arg",platform,&result) && result==5);
    /* The lower transport may report partial writes; one graph completion must
       account for the entire queued payload without reordering subsequent I/O. */
    neo_script_step partial[]={
        {.operation=NEO_IO_WRITE,.status=NEO_OK,.length=1,.bytes={'a'}},
        {.operation=NEO_IO_WRITE,.status=NEO_OK,.length=2,.bytes={'b','c'}}};
    neo_handle fragmented;
    NEO_PORT_CHECK(neo_services_script_stream(services,partial,2,NEO_RIGHT_WRITE,&fragmented)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_unbind(&ports,"app","output")==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind(&ports,"app","output",fragmented,NEO_RIGHT_WRITE)==NEO_OK);
    NEO_PORT_CHECK(!neo_session_send(session,"client","start",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","length",platform,&result) && result==3);
    NEO_PORT_CHECK(!neo_session_send(session,"client","status",platform,&result) && result==NEO_OK);
    neo_handle root;
    NEO_PORT_CHECK(neo_services_root(services,"memory",NEO_RIGHT_READ|NEO_RIGHT_WRITE,&root)==NEO_OK);
    NEO_PORT_CHECK(neo_ports_bind(&ports,"app","documents",root,NEO_RIGHT_READ|NEO_RIGHT_WRITE)==NEO_OK);
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-save",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","revision",platform,&result) && result==1);
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-stale",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","status",platform,&result) && result==NEO_CONFLICT);
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-read",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","length",platform,&result) && result==5);
    NEO_PORT_CHECK(!neo_session_send(session,"client","revision",platform,&result) && result==1);
    failure=neo_session_send(session,"client","store-bad-batch",platform,&result);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O channel access denied") && !neo_ports_pending(&ports));
    unsigned char stored[32]; size_t stored_length; uint64_t stored_revision;
    NEO_PORT_CHECK(neo_services_store_read(services,root,"uncommitted",stored,sizeof(stored),&stored_length,&stored_revision)==NEO_EOF);
    failure=neo_session_send(session,"client","store-escape",platform,&result);
    NEO_PORT_CHECK(failure && !strcmp(failure,"invalid I/O message") && !neo_ports_pending(&ports));
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-list",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","length",platform,&result) && result==5);
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-read",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-delete",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","revision",platform,&result) && result==2);
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-read",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","status",platform,&result) && result==NEO_EOF);
    /* Exercise the largest binary completion through the full store bridge.
       The graph callback receives a 1023-byte hexadecimal token and retains
       all 511 raw bytes. This must not truncate at an old 31/64-byte boundary. */
    unsigned char large[NEO_IO_BYTES];
    memset(large,'x',sizeof(large));
    char large_argument[NEO_VALUE_CAPACITY];
    large_argument[0]='"';
    memset(large_argument+1,'x',sizeof(large));
    large_argument[1+sizeof(large)]='"';
    large_argument[2+sizeof(large)]=0;
    const char *large_arguments[]={large_argument};
    NEO_PORT_CHECK(!neo_session_arguments(session,"app",large_arguments,1));
    NEO_PORT_CHECK(!neo_session_send(session,"client","store-large",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    unsigned char large_stored[NEO_IO_BYTES];
    NEO_PORT_CHECK(neo_services_store_read(services,root,"large",large_stored,sizeof(large_stored),
        &stored_length,&stored_revision)==NEO_OK && stored_length==sizeof(large) &&
        !memcmp(large,large_stored,sizeof(large)));
    NEO_PORT_CHECK(!neo_session_send(session,"client","read-large",platform,&result));
    NEO_PORT_CHECK(!neo_ports_drain(&ports,session,platform));
    NEO_PORT_CHECK(!neo_session_send(session,"client","length",platform,&result) && result==NEO_IO_BYTES);
    char received[NEO_TEXT_RESULT_CAPACITY];
    NEO_PORT_CHECK(!neo_session_receive_sequence(session,"client","blob",NULL,0,platform,'#',received));
    NEO_PORT_CHECK(strlen(received)==1u+2u*sizeof(large) && received[0]=='#');
    for (size_t i=0; i<sizeof(large); ++i) {
        NEO_PORT_CHECK(received[1u+2u*i]=='7' && received[2u+2u*i]=='8');
    }
    failure=neo_session_send(session,"client","read-too-large",platform,&result);
    NEO_PORT_CHECK(failure && !strcmp(failure,"I/O read exceeds current byte-value limit") && !neo_ports_pending(&ports));
    NEO_PORT_CHECK(!neo_session_arguments(session,"app",arguments,1));

    /* Shutdown cancels accepted but undelivered work without invoking code. */
    NEO_PORT_CHECK(!neo_session_send(session,"client","read",platform,&result));
    neo_ports_close(&ports);
    NEO_PORT_CHECK(!neo_ports_pending(&ports));
    passed=true;
done:
    neo_ports_close(&ports); neo_session_close(session); neo_services_close(services);
    if (passed) { puts("PASS graph I/O: scoped streams and stores, revision conflicts, tombstones, listing, escape denial, batch rollback, partial writes, revocation, and shutdown"); }
    return passed;
}
