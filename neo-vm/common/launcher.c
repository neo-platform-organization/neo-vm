#include "launcher.h"
#include "library.h"
#include "platform.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct { unsigned char *write; const unsigned char *read; size_t at,size; bool valid; } neo_config_codec;
bool neo_launcher_absolute(const char *path) {
    if (!path || !*path) { return false; }
    if (path[0]=='/') { return true; }
    if (path[0]=='\\' && path[1]=='\\') { return true; }
    return ((path[0]>='A' && path[0]<='Z') || (path[0]>='a' && path[0]<='z')) && path[1]==':' && (path[2]=='/' || path[2]=='\\');
}
static unsigned neo_config_byte(neo_config_codec *codec,unsigned value) {
    if (codec->at>=codec->size) { codec->valid=false; return 0; }
    if (codec->write) { codec->write[codec->at++]=(unsigned char)value; return value; }
    return codec->read[codec->at++];
}
static unsigned neo_config_word(neo_config_codec *codec,unsigned value) {
    unsigned low=neo_config_byte(codec,value&255u),high=neo_config_byte(codec,value>>8);
    return low|(high<<8);
}
static void neo_config_text(neo_config_codec *codec,char *text,size_t capacity,bool required) {
    size_t length=codec->write ? strlen(text) : 0;
    length=neo_config_word(codec,(unsigned)length);
    if (length>=capacity || (required && !length) || codec->at>codec->size || length>codec->size-codec->at) { codec->valid=false; return; }
    if (codec->write) { memcpy(codec->write+codec->at,text,length); }
    else {
        if (memchr(codec->read+codec->at,0,length)) { codec->valid=false; return; }
        memcpy(text,codec->read+codec->at,length); text[length]=0;
    }
    codec->at+=length;
}
void neo_launcher_defaults(neo_launcher_config *config) {
    memset(config,0,sizeof(*config)); config->profile_count=1;
    strcpy(config->profiles[0].name,"Default"); config->profiles[0].full=true;
}
static bool neo_config_valid(const neo_launcher_config *config) {
    if (config->appearance<0 || config->appearance>2 || !config->profile_count ||
        config->profile_count>NEO_LAUNCHER_PROFILES || config->active_profile>=config->profile_count ||
        config->root_count>NEO_LAUNCHER_ROOTS || config->image_count>NEO_LAUNCHER_IMAGES) { return false; }
    for (size_t i=0;i<config->root_count;++i) {
        if (!memchr(config->roots[i],0,512) || !neo_launcher_absolute(config->roots[i])) { return false; }
        for (size_t j=0;j<i;++j) { if (!strcmp(config->roots[i],config->roots[j])) { return false; } }
    }
    for (size_t i=0;i<config->image_count;++i) {
        if (!memchr(config->images[i].path,0,512) || !neo_launcher_absolute(config->images[i].path) || config->images[i].profile>=config->profile_count) { return false; }
        for (size_t j=0;j<i;++j) { if (!strcmp(config->images[i].path,config->images[j].path)) { return false; } }
    }
    for (size_t i=0;i<config->profile_count;++i) {
        const neo_launch_profile *profile=&config->profiles[i];
        if (!memchr(profile->name,0,64) || !*profile->name || !memchr(profile->program,0,64) ||
            (unsigned)profile->renderer>NEO_RENDER_OPENGL || profile->argument_count>NEO_PROGRAM_ARGUMENTS || profile->store_count>NEO_PROFILE_STORES) { return false; }
        for (size_t j=0;j<i;++j) { if (!strcmp(profile->name,config->profiles[j].name)) { return false; } }
        for (size_t arg=0;arg<profile->argument_count;++arg) { if (!memchr(profile->arguments[arg],0,64)) { return false; } }
        for (size_t store=0;store<profile->store_count;++store) {
            const neo_profile_store *grant=&profile->stores[store];
            if (!memchr(grant->name,0,64) || !*grant->name || !memchr(grant->path,0,512) || !neo_launcher_absolute(grant->path) ||
                !grant->rights || (grant->rights&~(unsigned)(NEO_RIGHT_READ|NEO_RIGHT_WRITE))) { return false; }
            for (size_t j=0;j<store;++j) { if (!strcmp(grant->name,profile->stores[j].name)) { return false; } }
        }
    }
    return true;
}
static void neo_config_transfer(neo_config_codec *codec,neo_launcher_config *config) {
    static const unsigned char magic[]={'N','L','C','F',1,0,0,0};
    for (size_t i=0;i<sizeof(magic);++i) { if (neo_config_byte(codec,magic[i])!=magic[i]) { codec->valid=false; } }
    config->appearance=(int)neo_config_byte(codec,(unsigned)config->appearance);
    unsigned opaque=neo_config_byte(codec,config->opaque ? 1u : 0u); if (opaque>1) { codec->valid=false; } config->opaque=opaque!=0;
    config->active_profile=neo_config_byte(codec,(unsigned)config->active_profile);
    config->profile_count=neo_config_byte(codec,(unsigned)config->profile_count);
    config->root_count=neo_config_byte(codec,(unsigned)config->root_count);
    config->image_count=neo_config_byte(codec,(unsigned)config->image_count);
    if (!config->profile_count || config->profile_count>NEO_LAUNCHER_PROFILES || config->root_count>NEO_LAUNCHER_ROOTS || config->image_count>NEO_LAUNCHER_IMAGES) { codec->valid=false; return; }
    for (size_t i=0;i<config->root_count && codec->valid;++i) { neo_config_text(codec,config->roots[i],512,true); }
    for (size_t i=0;i<config->image_count && codec->valid;++i) {
        neo_config_text(codec,config->images[i].path,512,true);
        config->images[i].profile=neo_config_byte(codec,(unsigned)config->images[i].profile);
    }
    for (size_t i=0;i<config->profile_count && codec->valid;++i) {
        neo_launch_profile *profile=&config->profiles[i];
        neo_config_text(codec,profile->name,64,true); neo_config_text(codec,profile->program,64,false);
        unsigned full=neo_config_byte(codec,profile->full ? 1u : 0u); if (full>1) { codec->valid=false; } profile->full=full!=0;
        profile->renderer=(neo_renderer)neo_config_byte(codec,(unsigned)profile->renderer);
        profile->argument_count=neo_config_byte(codec,(unsigned)profile->argument_count);
        profile->store_count=neo_config_byte(codec,(unsigned)profile->store_count);
        if (profile->argument_count>NEO_PROGRAM_ARGUMENTS || profile->store_count>NEO_PROFILE_STORES) { codec->valid=false; return; }
        for (size_t arg=0;arg<profile->argument_count && codec->valid;++arg) { neo_config_text(codec,profile->arguments[arg],64,false); }
        for (size_t store=0;store<profile->store_count && codec->valid;++store) {
            neo_profile_store *grant=&profile->stores[store];
            neo_config_text(codec,grant->name,64,true); neo_config_text(codec,grant->path,512,true);
            grant->rights=neo_config_byte(codec,grant->rights);
        }
    }
}
neo_status neo_launcher_encode(const neo_launcher_config *config,unsigned char *bytes,size_t capacity,size_t *length) {
    *length=0; if (!config || !bytes || !neo_config_valid(config)) { return NEO_INVALID; }
    neo_launcher_config *copy=neo_platform_malloc(sizeof(*copy)); if (!copy) { return NEO_EXHAUSTED; }
    *copy=*config; neo_config_codec codec={.write=bytes,.size=capacity,.valid=true};
    neo_config_transfer(&codec,copy); neo_platform_free(copy);
    if (!codec.valid) { return NEO_EXHAUSTED; } *length=codec.at; return NEO_OK;
}
neo_status neo_launcher_decode(const unsigned char *bytes,size_t length,neo_launcher_config *config) {
    if (!bytes || !config) { return NEO_INVALID; }
    neo_launcher_config *copy=neo_platform_calloc(1,sizeof(*copy)); if (!copy) { return NEO_EXHAUSTED; }
    neo_config_codec codec={.read=bytes,.size=length,.valid=true}; neo_config_transfer(&codec,copy);
    bool valid=codec.valid && codec.at==length && neo_config_valid(copy);
    if (valid) { *config=*copy; } neo_platform_free(copy); return valid ? NEO_OK : NEO_INVALID;
}
neo_status neo_launcher_reload(neo_launcher *launcher) {
    unsigned char *bytes=neo_platform_malloc(NEO_SERVICE_BYTES); if (!bytes) { return NEO_EXHAUSTED; }
    size_t length=0; uint64_t revision=0;
    neo_status status=neo_services_store_read(launcher->services,launcher->root,"launcher-settings",bytes,NEO_SERVICE_BYTES,&length,&revision);
    if (status==NEO_EOF && !revision) { neo_launcher_defaults(&launcher->config); status=NEO_OK; }
    else if (status==NEO_OK) { status=neo_launcher_decode(bytes,length,&launcher->config); }
    if (status==NEO_OK) { launcher->revision=revision; launcher->enabled=true; }
    neo_platform_free(bytes); return status;
}
neo_status neo_launcher_open(neo_launcher *launcher,neo_services *services,const char *directory,bool clean) {
    memset(launcher,0,sizeof(*launcher)); neo_launcher_defaults(&launcher->config); launcher->services=services;
    if (clean) { return NEO_OK; }
    neo_status status=NEO_OK;
    if (directory) {
        if (!*directory || strlen(directory)>=sizeof(launcher->path)) { return NEO_INVALID; }
        strcpy(launcher->path,directory);
    } else { status=neo_services_user_directory(services,NEO_DIRECTORY_CONFIG,true,launcher->path,sizeof(launcher->path)); }
    if (status==NEO_OK) { status=neo_services_root(services,launcher->path,NEO_RIGHT_READ|NEO_RIGHT_WRITE,&launcher->root); }
    if (status==NEO_OK) { status=neo_launcher_reload(launcher); }
    return status;
}
neo_status neo_launcher_save(neo_launcher *launcher) {
    if (!launcher->enabled) { return NEO_UNSUPPORTED; }
    unsigned char *bytes=neo_platform_malloc(NEO_SERVICE_BYTES); if (!bytes) { return NEO_EXHAUSTED; }
    size_t length=0; neo_status status=neo_launcher_encode(&launcher->config,bytes,NEO_SERVICE_BYTES,&length);
    uint64_t revision;
    if (status==NEO_OK) { status=neo_services_store_replace(launcher->services,launcher->root,"launcher-settings",launcher->revision,bytes,length,&revision); }
    if (status==NEO_OK) { launcher->revision=revision; } neo_platform_free(bytes); return status;
}
void neo_launcher_close(neo_launcher *launcher) {
    if (launcher->root.owner) { neo_services_revoke(launcher->services,launcher->root); }
    memset(launcher,0,sizeof(*launcher));
}
static void neo_launcher_json(const char *text) {
    putchar('"');
    for (const unsigned char *at=(const unsigned char *)text;*at;++at) {
        if (*at=='"' || *at=='\\') { putchar('\\'); putchar(*at); }
        else if (*at<32) { printf("\\u%04x",(unsigned)*at); }
        else { putchar(*at); }
    }
    putchar('"');
}
static void neo_launcher_plan(const neo_launch_profile *profile,const char *image) {
    fputs("{\"format\":\"neo.launch-plan/1\",\"renderer\":",stdout);
    neo_launcher_json(profile->renderer==NEO_RENDER_OPENGL ? "opengl" : profile->renderer==NEO_RENDER_SOFTWARE ? "software" : "auto");
    fputs(",\"argv\":[\"neo\",\"script\",",stdout); neo_launcher_json(image);
    if (*profile->program) { fputs(",\"--program\",",stdout); neo_launcher_json(profile->program); }
    if (profile->full) { fputs(",\"--full\"",stdout); }
    for (size_t i=0;i<profile->store_count;++i) {
        const neo_profile_store *store=&profile->stores[i];
        fputs(",\"--store\",",stdout); neo_launcher_json(store->name); putchar(','); neo_launcher_json(store->path); putchar(',');
        neo_launcher_json(store->rights==(NEO_RIGHT_READ|NEO_RIGHT_WRITE) ? "read-write" : store->rights==NEO_RIGHT_READ ? "read" : "write");
    }
    fputs(",\"--print-result\",\"--\"",stdout);
    for (size_t i=0;i<profile->argument_count;++i) { putchar(','); neo_launcher_json(profile->arguments[i]); }
    puts("]}");
}

int neo_launcher_command(int argc,char **argv,const neo_code_platform *platform) {
    const char *arguments[64],*directory=NULL; size_t count=0;
    for (int i=2;i<argc;++i) {
        if (!strcmp(argv[i],"--config") && i+1<argc) { directory=argv[++i]; }
        else if (count<64) { arguments[count++]=argv[i]; } else { return 1; }
    }
    if (!count) { fputs("neo launcher: show | set KEY VALUE | root PATH | register PATH | profile add|select|set|args|grant ... | plan|run PROFILE IMAGE\n",stderr); return 1; }
    neo_services *services=NULL; neo_launcher *launcher=neo_platform_calloc(1,sizeof(*launcher));
    if (!launcher) { return 1; }
    neo_status status=neo_platform_services(false,&services); int result=0; bool changed=false;
    if (status==NEO_OK) { status=neo_launcher_open(launcher,services,directory,false); }
    neo_launcher_config *config=&launcher->config;
    if (status==NEO_OK && !strcmp(arguments[0],"show") && count==1) {
        printf("settings %s\nrevision %" PRIu64 "\nappearance %s\ntransparency %s\nactive-profile %s\n",launcher->path,launcher->revision,
            config->appearance==0 ? "system" : config->appearance==1 ? "light" : "dark",config->opaque ? "off" : "on",config->profiles[config->active_profile].name);
        for (size_t i=0;i<config->root_count;++i) { printf("root %s\n",config->roots[i]); }
        for (size_t i=0;i<config->image_count;++i) { printf("registered %s\n",config->images[i].path); }
        for (size_t i=0;i<config->profile_count;++i) {
            const neo_launch_profile *profile=&config->profiles[i];
            printf("profile %s %s %s\n",profile->name,profile->full ? "full" : "minimal",*profile->program ? profile->program : "image-entry");
        }
    } else if (status==NEO_OK && !strcmp(arguments[0],"set") && count==3) {
        if (!strcmp(arguments[1],"theme")) {
            if (!strcmp(arguments[2],"system")) { config->appearance=0; }
            else if (!strcmp(arguments[2],"light")) { config->appearance=1; }
            else if (!strcmp(arguments[2],"dark")) { config->appearance=2; } else { status=NEO_INVALID; }
        } else if (!strcmp(arguments[1],"transparency")) {
            if (!strcmp(arguments[2],"on")) { config->opaque=false; }
            else if (!strcmp(arguments[2],"off")) { config->opaque=true; } else { status=NEO_INVALID; }
        } else { status=NEO_INVALID; }
        changed=status==NEO_OK;
    } else if (status==NEO_OK && !strcmp(arguments[0],"root") && count==2 && config->root_count<NEO_LAUNCHER_ROOTS && strlen(arguments[1])<512) {
        neo_handle root; status=neo_services_root(services,arguments[1],NEO_RIGHT_READ,&root);
        if (status==NEO_OK) {
            for (size_t i=0;i<config->root_count;++i) { if (!strcmp(config->roots[i],arguments[1])) { status=NEO_CONFLICT; } }
            if (status==NEO_OK) { strcpy(config->roots[config->root_count++],arguments[1]); changed=true; }
            neo_services_revoke(services,root);
        }
    } else if (status==NEO_OK && !strcmp(arguments[0],"register") && count==2 && config->image_count<NEO_LAUNCHER_IMAGES && strlen(arguments[1])<512) {
        char *source=neo_platform_malloc(65537);
        if (!source) { status=NEO_EXHAUSTED; }
        else {
            FILE *file=neo_platform_file_open(arguments[1],"rb"); size_t length=0;
            if (!file) { status=NEO_IO_ERROR; }
            else { length=fread(source,1,65536,file); bool valid=fgetc(file)==EOF && !ferror(file) && !memchr(source,0,length); if (fclose(file) || !valid) { status=NEO_INVALID; } }
            source[length]=0;
            if (status==NEO_OK && neo_library_validate(source)) { status=NEO_INVALID; }
            for (size_t i=0;i<config->image_count;++i) { if (!strcmp(config->images[i].path,arguments[1])) { status=NEO_CONFLICT; } }
            if (status==NEO_OK) { neo_registered_image *image=&config->images[config->image_count++]; strcpy(image->path,arguments[1]); image->profile=config->active_profile; changed=true; }
            neo_platform_free(source);
        }
    } else if (status==NEO_OK && !strcmp(arguments[0],"profile") && count>=3) {
        size_t index=config->profile_count;
        for (size_t i=0;i<config->profile_count;++i) { if (!strcmp(config->profiles[i].name,arguments[2])) { index=i; } }
        if (!strcmp(arguments[1],"add") && count==3 && index==config->profile_count && index<NEO_LAUNCHER_PROFILES && strlen(arguments[2])<64 && *arguments[2]) {
            config->profiles[index]=config->profiles[config->active_profile]; strcpy(config->profiles[index].name,arguments[2]); ++config->profile_count; changed=true;
        } else if (index==config->profile_count) { status=NEO_INVALID; }
        else {
            neo_launch_profile *profile=&config->profiles[index];
            if (!strcmp(arguments[1],"select") && count==3) { config->active_profile=index; changed=true; }
            else if (!strcmp(arguments[1],"set") && count==5) {
                if (!strcmp(arguments[3],"program") && strlen(arguments[4])<64) { strcpy(profile->program,!strcmp(arguments[4],"-") ? "" : arguments[4]); }
                else if (!strcmp(arguments[3],"mode") && (!strcmp(arguments[4],"full") || !strcmp(arguments[4],"minimal"))) { profile->full=!strcmp(arguments[4],"full"); }
                else if (!strcmp(arguments[3],"renderer") && (!strcmp(arguments[4],"auto") || !strcmp(arguments[4],"software") || !strcmp(arguments[4],"opengl"))) {
                    profile->renderer=!strcmp(arguments[4],"software") ? NEO_RENDER_SOFTWARE : !strcmp(arguments[4],"opengl") ? NEO_RENDER_OPENGL : NEO_RENDER_AUTO;
                } else { status=NEO_INVALID; } changed=status==NEO_OK;
            } else if (!strcmp(arguments[1],"args") && count-3<=NEO_PROGRAM_ARGUMENTS) {
                profile->argument_count=count-3;
                for (size_t i=3;i<count;++i) { if (strlen(arguments[i])>=64) { status=NEO_INVALID; break; } strcpy(profile->arguments[i-3],arguments[i]); }
                changed=status==NEO_OK;
            } else if (!strcmp(arguments[1],"grant") && count==6 && profile->store_count<NEO_PROFILE_STORES && strlen(arguments[3])<64 && strlen(arguments[4])<512) {
                unsigned rights=!strcmp(arguments[5],"read") ? NEO_RIGHT_READ : !strcmp(arguments[5],"write") ? NEO_RIGHT_WRITE : !strcmp(arguments[5],"read-write") ? NEO_RIGHT_READ|NEO_RIGHT_WRITE : 0;
                if (!rights || !*arguments[3]) { status=NEO_INVALID; }
                else { neo_profile_store *store=&profile->stores[profile->store_count++]; strcpy(store->name,arguments[3]); strcpy(store->path,arguments[4]); store->rights=rights; changed=true; }
            } else { status=NEO_INVALID; }
        }
    } else if (status==NEO_OK && (!strcmp(arguments[0],"run") || !strcmp(arguments[0],"plan")) && count==3) {
        size_t index=config->profile_count;
        for (size_t i=0;i<config->profile_count;++i) { if (!strcmp(config->profiles[i].name,arguments[1])) { index=i; } }
        if (index==config->profile_count) { status=NEO_INVALID; }
        else {
            char *source=neo_platform_malloc(65537); FILE *file=source ? neo_platform_file_open(arguments[2],"rb") : NULL;
            if (!file) { status=source ? NEO_IO_ERROR : NEO_EXHAUSTED; }
            else {
                size_t length=fread(source,1,65536,file); bool valid=fgetc(file)==EOF && !ferror(file) && !memchr(source,0,length); if (fclose(file)) { valid=false; }
                source[length]=0;
                if (!valid) { status=NEO_INVALID; }
                else {
                    const neo_launch_profile *profile=&config->profiles[index];
                    const char *args[NEO_PROGRAM_ARGUMENTS]; neo_launch_grant stores[NEO_PROFILE_STORES];
                    for (size_t i=0;i<profile->argument_count;++i) { args[i]=profile->arguments[i]; }
                    for (size_t i=0;i<profile->store_count;++i) { stores[i]=(neo_launch_grant){profile->stores[i].name,profile->stores[i].path,profile->stores[i].rights,NEO_QUERY_NONE}; }
                    if (!strcmp(arguments[0],"plan")) {
                        neo_session *session=NULL; char receiver[64],selector[64],package[64];
                        const char *failure=neo_program_open(source,*profile->program ? profile->program : NULL,args,profile->argument_count,profile->full,&session,receiver,selector,package);
                        neo_session_close(session);
                        if (failure) { fprintf(stderr,"neo launcher plan: %s\n",failure); result=1; }
                        else { neo_launcher_plan(profile,arguments[2]); }
                    } else { result=neo_program_run(source,*profile->program ? profile->program : NULL,args,profile->argument_count,stores,profile->store_count,NULL,profile->full,true,false,true,platform); }
                }
            }
            neo_platform_free(source);
        }
    } else if (status==NEO_OK) { status=NEO_INVALID; }
    if (changed && status==NEO_OK) { status=neo_launcher_save(launcher); if (status==NEO_OK) { printf("revision %" PRIu64 "\n",launcher->revision); } }
    if (status!=NEO_OK) { fprintf(stderr,"neo launcher: %s\n",neo_status_name(status)); result=1; }
    neo_launcher_close(launcher); neo_services_close(services); neo_platform_free(launcher); return result;
}
bool neo_launcher_selftest(void) {
    neo_launcher *a=neo_platform_calloc(1,sizeof(*a)),*b=neo_platform_calloc(1,sizeof(*b));
    neo_launcher_config *copy=neo_platform_calloc(1,sizeof(*copy)); unsigned char *bytes=neo_platform_malloc(65536);
    neo_services *services=NULL; bool passed=a && b && copy && bytes && neo_services_headless(&services)==NEO_OK;
    if (passed) { passed=neo_launcher_open(a,services,"memory",false)==NEO_OK && neo_launcher_open(b,services,"memory",false)==NEO_OK; }
    if (passed) {
        a->config.appearance=2; a->config.opaque=true; a->config.root_count=1; strcpy(a->config.roots[0],"/a path with spaces");
        a->config.profiles[0].argument_count=2; strcpy(a->config.profiles[0].arguments[0],"a\"b\\c");
        size_t length=0;
        passed=neo_launcher_encode(&a->config,bytes,65536,&length)==NEO_OK && neo_launcher_decode(bytes,length,copy)==NEO_OK &&
            copy->appearance==2 && copy->opaque && !strcmp(copy->roots[0],a->config.roots[0]) && !strcmp(copy->profiles[0].arguments[0],"a\"b\\c");
        if (passed) {
            for (size_t i=0;i<length;++i) { if (neo_launcher_decode(bytes,i,copy)!=NEO_INVALID) { passed=false; break; } }
        }
        passed=passed && neo_launcher_save(a)==NEO_OK && neo_launcher_save(b)==NEO_CONFLICT && neo_launcher_reload(b)==NEO_OK && b->config.appearance==2;
        bytes[4]=99; copy->appearance=1;
        passed=passed && neo_launcher_decode(bytes,length,copy)==NEO_INVALID && copy->appearance==1;
    }
    if (a) { neo_launcher_close(a); } if (b) { neo_launcher_close(b); }
    neo_services_close(services); neo_platform_free(a); neo_platform_free(b); neo_platform_free(copy); neo_platform_free(bytes);
    if (passed) { puts("PASS launcher settings: versioned lossless codec, every truncated prefix rejected, atomic decode and concurrent-save conflict"); }
    return passed;
}
