#include "library.h"
#include "launch.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *neo_library_validate(const char *source) {
    neo_session *session=NULL;
    const char *failure=neo_session_open(source,&session);
    neo_session_close(session); return failure;
}
neo_status neo_library_read_file(neo_services *services,neo_handle root,const char *name,char source[65537]) {
    size_t length=0;
    neo_status status=neo_services_file_read(services,root,name,source,65536,&length);
    if (status!=NEO_OK) { return status; }
    if (memchr(source,0,length)) { return NEO_INVALID; }
    source[length]=0; return neo_library_validate(source) ? NEO_INVALID : NEO_OK;
}
neo_status neo_library_sources(neo_services *services,neo_handle root,neo_directory_entry *entries,size_t capacity,size_t *count) {
    neo_status status=neo_services_directory_list(services,root,entries,capacity,count);
    if (status!=NEO_OK) { return status; }
    size_t out=0;
    for (size_t i=0;i<*count;++i) {
        size_t length=strlen(entries[i].name);
        if (!entries[i].directory && length>4 && !strcmp(entries[i].name+length-4,".neo")) { entries[out++]=entries[i]; }
    }
    *count=out;
    for (size_t i=1;i<out;++i) {
        neo_directory_entry entry=entries[i]; size_t at=i;
        while (at && strcmp(entries[at-1].name,entry.name)>0) { entries[at]=entries[at-1]; --at; }
        entries[at]=entry;
    }
    return NEO_OK;
}
neo_status neo_library_read(neo_services *services, neo_handle root, const char *key,
                                   char source[65537], uint64_t *revision) {
    size_t length=0;
    neo_status status=neo_services_store_read(services,root,key,source,65536,&length,revision);
    if (status!=NEO_OK) { return status; }
    if (memchr(source,0,length)) { return NEO_INVALID; }
    source[length]=0;
    return neo_library_validate(source) ? NEO_INVALID : NEO_OK;
}
neo_status neo_library_put(neo_services *services, neo_handle root, const char *key,
                           uint64_t expected, const char *source, uint64_t *revision) {
    *revision=0;
    size_t length=strlen(source);
    if (length>65536 || neo_library_validate(source)) { return NEO_INVALID; }
    return neo_services_store_replace(services,root,key,expected,source,length,revision);
}
static int neo_library_list(neo_services *services, const char *path) {
    neo_handle root;
    neo_status status=neo_services_root(services,path,NEO_RIGHT_READ,&root);
    static char listing[65536], source[65537];
    if (status==NEO_OK) { status=neo_services_store_list(services,root,listing,sizeof(listing)); }
    if (status!=NEO_OK) { fprintf(stderr,"neo library %s: %s\n",path,neo_status_name(status)); return 1; }
    char *key=listing;
    while (*key) {
        char *end=strchr(key,'\n'); if (end) { *end=0; }
        uint64_t revision=0;
        status=neo_library_read(services,root,key,source,&revision);
        printf("%s\t%s\t%s\t%" PRIu64 "\n",path,key,status==NEO_OK ? "image" : "invalid",revision);
        if (!end) { break; } key=end+1;
    }
    neo_services_revoke(services,root); return 0;
}
int neo_library_command(int argc, char **argv, const neo_code_platform *platform) {
    if (argc<4) {
        fputs("Usage: neo library list ROOT... | import ROOT KEY SOURCE | replace ROOT KEY REVISION SOURCE | show ROOT KEY | run ROOT KEY [PROGRAM]\n",stderr);
        return 1;
    }
    const char *command=argv[2];
    bool list=!strcmp(command,"list"), scan=!strcmp(command,"scan"), import=!strcmp(command,"import"), replace=!strcmp(command,"replace");
    bool show=!strcmp(command,"show"), run=!strcmp(command,"run");
    if ((!list && !scan && !import && !replace && !show && !run) ||
        (import && argc!=6) || (replace && argc!=7) || (show && argc!=5) || (run && argc!=5 && argc!=6)) {
        fputs("neo library: invalid operation or argument count\n",stderr); return 1;
    }
    neo_services *services=NULL;
    neo_status status=neo_platform_services(false,&services);
    if (status!=NEO_OK) { fprintf(stderr,"neo library: %s\n",neo_status_name(status)); return 1; }
    int result=0;
    if (scan) {
        neo_directory_entry *entries=neo_platform_calloc(128,sizeof(*entries));
        char *source=neo_platform_malloc(65537);
        if (!entries || !source) { result=1; }
        for (int i=3;entries && source && i<argc;++i) {
            neo_handle root={0}; size_t count=0;
            status=neo_services_root(services,argv[i],NEO_RIGHT_READ,&root);
            if (status==NEO_OK) { status=neo_library_sources(services,root,entries,128,&count); }
            if (status!=NEO_OK) { fprintf(stderr,"neo library scan: %s\n",neo_status_name(status)); result=1; }
            else { for (size_t j=0;j<count;++j) {
                neo_status inspected=neo_library_read_file(services,root,entries[j].name,source);
                printf("%s\t%s\t%s\n",argv[i],entries[j].name,inspected==NEO_OK ? "image" : "invalid");
            } }
            if (root.owner) { neo_services_revoke(services,root); }
        }
        neo_platform_free(entries); neo_platform_free(source);
    } else if (list) {
        for (int i=3; i<argc; ++i) { if (neo_library_list(services,argv[i])) { result=1; } }
    } else {
        neo_handle root;
        status=neo_services_root(services,argv[3],import || replace ? NEO_RIGHT_WRITE : NEO_RIGHT_READ,&root);
        static char source[65537]; uint64_t revision=0;
        if (status==NEO_OK && (import || replace)) {
            uint64_t expected=0;
            if (replace) {
                char *end=NULL; errno=0;
                expected=strtoull(argv[5],&end,10);
                if (errno || !*argv[5] || argv[5][0]=='-' || !end || *end) { status=NEO_INVALID; }
            }
            FILE *input=status==NEO_OK ? neo_platform_file_open(argv[replace ? 6 : 5],"rb") : NULL;
            size_t length=0;
            if (status==NEO_OK && !input) { status=NEO_IO_ERROR; }
            if (input) {
                length=fread(source,1,65536,input);
                bool valid=fgetc(input)==EOF && !ferror(input) && !memchr(source,0,length);
                if (fclose(input) || !valid) { status=NEO_INVALID; }
            }
            source[length]=0;
            if (status==NEO_OK && neo_library_validate(source)) { status=NEO_INVALID; }
            if (status==NEO_OK) { status=neo_library_put(services,root,argv[4],expected,source,&revision); }
            if (status==NEO_OK) { printf("revision %" PRIu64 "\n",revision); }
        } else if (status==NEO_OK) {
            status=neo_library_read(services,root,argv[4],source,&revision);
            if (status==NEO_OK && show) { printf("revision %" PRIu64 "\n%s\n",revision,source); }
            if (status==NEO_OK && run) {
                /* Start from validated graph data. Import/list/show never enter
                   native execution and never carry grants into the image. */
                result=neo_program_run(source,argc==6 ? argv[5] : NULL,NULL,0,NULL,0,NULL,true,true,false,true,platform);
            }
        }
        if (status!=NEO_OK) { fprintf(stderr,"neo library: %s\n",neo_status_name(status)); result=1; }
    }
    neo_services_close(services); return result;
}
