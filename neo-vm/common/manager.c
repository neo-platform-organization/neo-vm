#include "manager.h"
#include "library.h"
#include "task.h"
#include "ui.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum { NEO_MANAGER_IMAGES=64, NEO_MANAGER_ROOTS=8 };
typedef struct {
    char name[64], path[512], key[512], receiver[64], selector[64];
    int root;
    uint64_t revision;
    bool valid, loose;
} neo_manager_image;
typedef struct {
    neo_services *services;
    neo_launcher launcher;
    bool settings_dirty;
    uint64_t settings_changed;
    neo_handle surface;
    neo_manager_image images[NEO_MANAGER_IMAGES];
    size_t count, selected, scroll;
    char roots[NEO_MANAGER_ROOTS][512];
    neo_handle root_handles[NEO_MANAGER_ROOTS];
    size_t root_count, active_root;
    char search[128], path[512], root_path[512], program[64], status[192];
    char source[65537];
    int page, focus, cursor, mouse_x, mouse_y;
    bool select_all, full, dirty, quit;
    int appearance,press_x,press_y;
    bool system_dark,mouse_down;
    neo_renderer renderer, requested_renderer;
    neo_program_task tasks[8];
    size_t task_index, log_scroll;
    uint64_t next_run,run_ids[8];
    char run_names[8][64];
    uint64_t clipboard_request;
    uint64_t appearance_checked;
    neo_handle clipboard;
    int clipboard_field, clipboard_cursor;
    bool clipboard_selection;
    char clipboard_before[512];
    const neo_code_platform *platform;
    neo_ui ui;
} neo_manager_state;

static bool neo_inside(int x,int y,int left,int top,int width,int height) {
    return x>=left && x<left+width && y>=top && y<top+height;
}
static void neo_manager_status(neo_manager_state *state, const char *message) {
    snprintf(state->status,sizeof(state->status),"%s",message); state->dirty=true;
}
static bool neo_manager_file(const char *path, char source[65537]) {
    FILE *file=neo_platform_file_open(path,"rb"); if (!file) { return false; }
    size_t length=fread(source,1,65536,file);
    bool valid=fgetc(file)==EOF && !ferror(file) && !memchr(source,0,length);
    if (fclose(file)) { valid=false; }
    source[length]=0; return valid;
}
static void neo_manager_name(const char *path, char name[64]) {
    const char *base=path;
    for (const char *ch=path;*ch;++ch) { if (*ch=='/' || *ch=='\\') { base=ch+1; } }
    size_t length=strlen(base); if (length>4 && !strcmp(base+length-4,".neo")) { length-=4; }
    if (length>63) { length=63; }
    for (size_t i=0;i<length;++i) {
        unsigned char c=(unsigned char)base[i];
        if (c>='A' && c<='Z') { c=(unsigned char)(c+('a'-'A')); }
        name[i]=(c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-' || c=='_' ? (char)c : '-';
    }
    name[length]=0; if (!length) { strcpy(name,"image"); }
}
static void neo_manager_metadata(neo_manager_state *state, neo_manager_image *image) {
    neo_session *session=NULL;
    const char *failure=neo_session_open(state->source,&session);
    image->valid=!failure;
    if (!failure) { neo_session_entry(session,image->receiver,image->selector); }
    neo_session_close(session);
}
static bool neo_manager_load(neo_manager_state *state, neo_manager_image *image) {
    if (image->root<0) { return neo_manager_file(image->path,state->source); }
    if (image->loose) { return neo_library_read_file(state->services,state->root_handles[image->root],image->key,state->source)==NEO_OK; }
    return neo_library_read(state->services,state->root_handles[image->root],image->key,state->source,&image->revision)==NEO_OK;
}
static bool neo_manager_open(neo_manager_state *state, const char *path) {
    if (!*path || strlen(path)>=512 || !neo_manager_file(path,state->source)) {
        neo_manager_status(state,"Could not read that image. Check its path and size."); return false;
    }
    const char *failure=neo_library_validate(state->source);
    if (failure) { neo_manager_status(state,failure); return false; }
    for (size_t i=0;i<state->count;++i) {
        if (state->images[i].root<0 && !strcmp(state->images[i].path,path)) {
            state->selected=i; state->page=0; state->focus=0; state->dirty=true; return true;
        }
    }
    if (state->count==NEO_MANAGER_IMAGES) { neo_manager_status(state,"The library view is full (64 images)."); return false; }
    neo_manager_image *image=&state->images[state->count]; memset(image,0,sizeof(*image));
    image->root=-1; strcpy(image->path,path); neo_manager_name(path,image->name);
    neo_manager_metadata(state,image); state->selected=state->count++; state->page=0; state->scroll=0; state->focus=0;
    neo_manager_status(state,"Opened in place. No copy was installed and no code was run."); return true;
}
static bool neo_manager_root(neo_manager_state *state, const char *path) {
    if (!*path || strlen(path)>=512) { neo_manager_status(state,"Enter an existing managed-library directory."); return false; }
    for (size_t i=0;i<state->root_count;++i) {
        if (!strcmp(state->roots[i],path)) { state->active_root=i; return true; }
    }
    if (state->root_count==NEO_MANAGER_ROOTS) { neo_manager_status(state,"Eight library roots are already open."); return false; }
    neo_handle root;
    neo_status status=neo_services_root(state->services,path,NEO_RIGHT_READ|NEO_RIGHT_WRITE,&root);
    if (status!=NEO_OK) { neo_manager_status(state,neo_status_name(status)); return false; }
    size_t index=state->root_count++; state->active_root=index;
    strcpy(state->roots[index],path); state->root_handles[index]=root; return true;
}
static void neo_manager_refresh(neo_manager_state *state) {
    size_t out=0;
    for (size_t i=0;i<state->count;++i) { if (state->images[i].root<0) { state->images[out++]=state->images[i]; } }
    state->count=out;
    char *listing=neo_platform_malloc(65536);
    if (!listing) { neo_manager_status(state,"Not enough memory to list this library."); return; }
    for (size_t root=0;root<state->root_count;++root) {
        neo_directory_entry *entries=neo_platform_calloc(128,sizeof(*entries)); size_t count=0;
        neo_status found=entries ? neo_library_sources(state->services,state->root_handles[root],entries,128,&count) : NEO_EXHAUSTED;
        if (found==NEO_OK) {
            for (size_t i=0;i<count && state->count<NEO_MANAGER_IMAGES;++i) {
                neo_manager_image *image=&state->images[state->count++]; memset(image,0,sizeof(*image));
                image->root=(int)root; image->loose=true; strcpy(image->key,entries[i].name); neo_manager_name(image->key,image->name);
                if (neo_manager_load(state,image)) { neo_manager_metadata(state,image); }
            }
        } else if (found!=NEO_UNSUPPORTED) { neo_manager_status(state,"Directory scan failed or exceeded 128 entries. Managed records are listed separately."); }
        neo_platform_free(entries);
        neo_status status=neo_services_store_list(state->services,state->root_handles[root],listing,65536);
        if (status!=NEO_OK) { if (status!=NEO_UNSUPPORTED) { neo_manager_status(state,neo_status_name(status)); } continue; }
        for (char *key=listing;*key;) {
            char *end=strchr(key,'\n'); if (end) { *end=0; }
            if (strlen(key)<64 && state->count<NEO_MANAGER_IMAGES) {
                neo_manager_image *image=&state->images[state->count++]; memset(image,0,sizeof(*image));
                image->root=(int)root; strcpy(image->key,key); strcpy(image->name,key);
                if (neo_manager_load(state,image)) { neo_manager_metadata(state,image); }
            }
            if (!end) { break; } key=end+1;
        }
    }
    neo_platform_free(listing);
    if (state->selected>=state->count) { state->selected=0; }
    state->scroll=0; state->dirty=true;
}
static void neo_manager_import(neo_manager_state *state) {
    if (!state->root_count) { neo_manager_status(state,"Add a managed-library directory before importing a copy."); return; }
    if (!neo_manager_file(state->path,state->source)) { neo_manager_status(state,"Could not read the source image."); return; }
    char key[64]; neo_manager_name(state->path,key); uint64_t revision;
    neo_status status=neo_library_put(state->services,state->root_handles[state->active_root],key,0,state->source,&revision);
    if (status!=NEO_OK) { neo_manager_status(state,status==NEO_CONFLICT ? "That name already exists. The existing image was kept." : neo_status_name(status)); return; }
    neo_manager_refresh(state);
    for (size_t i=0;i<state->count;++i) {
        if (state->images[i].root==(int)state->active_root && !strcmp(state->images[i].key,key)) { state->selected=i; }
    }
    state->page=0; neo_manager_status(state,"Imported a validated copy. The source image was kept.");
}
static bool neo_manager_match(const char *text, const char *search) {
    if (!*search) { return true; }
    for (;*text;++text) {
        const unsigned char *a=(const unsigned char *)text, *b=(const unsigned char *)search;
        while (*a && *b) {
            unsigned ca=*a>='A' && *a<='Z' ? *a+32u : *a, cb=*b>='A' && *b<='Z' ? *b+32u : *b;
            if (ca!=cb) { break; } ++a; ++b;
        }
        if (!*b) { return true; }
    }
    return false;
}
static size_t neo_manager_visible(neo_manager_state *state, size_t indices[NEO_MANAGER_IMAGES]) {
    size_t count=0;
    for (size_t i=0;i<state->count;++i) {
        if (neo_manager_match(state->images[i].name,state->search)) { indices[count++]=i; }
    }
    return count;
}
static void neo_manager_launch(neo_manager_state *state) {
    size_t slot=8;
    for (size_t i=0;i<8;++i) { if (!state->run_ids[i]) { slot=i; break; } }
    if (slot==8) { neo_manager_status(state,"Eight sessions are retained. Clear a finished session from Running to make room."); return; }
    if (!state->count || !state->images[state->selected].valid) { neo_manager_status(state,"Select a valid image first."); return; }
    if (!neo_manager_load(state,&state->images[state->selected])) { neo_manager_status(state,"The image is no longer available."); return; }
    state->task_index=slot; state->log_scroll=0; state->run_ids[slot]=++state->next_run;
    strcpy(state->run_names[slot],state->images[state->selected].name);
    neo_native_begin();
    neo_launch_profile profile=state->launcher.config.profiles[state->launcher.config.active_profile];
    profile.full=state->full; strcpy(profile.program,state->program);
    const char *failure=neo_task_start_profile(&state->tasks[state->task_index],state->source,&profile,state->platform);
    neo_manager_status(state,failure ? failure : "Image started. Output and completion appear below.");
}

static void neo_button(neo_manager_state *state,int x,int y,int width,const char *label,bool primary,bool enabled) {
    neo_ui *ui=&state->ui; const neo_ui_theme *t=ui->theme;
    bool hover=enabled && neo_inside(state->mouse_x,state->mouse_y,x,y,width,40);
    bool pressed=enabled && state->mouse_down && hover && neo_inside(state->press_x,state->press_y,x,y,width,40);
    bool selected=primary && state->page==2;
    neo_ui_metal(ui,x,y,width,40,5,selected,hover,pressed,primary && !selected);
    neo_ui_text(ui,x+15,y+11,0,enabled ? t->ink : neo_ui_mix(t->muted,t->bottom,40),label,width-22);
}
static char *neo_manager_field(neo_manager_state *state,int field,size_t *capacity) {
    if (field==1) { *capacity=sizeof(state->search); return state->search; }
    if (field==2) { *capacity=sizeof(state->path); return state->path; }
    if (field==3) { *capacity=sizeof(state->root_path); return state->root_path; }
    *capacity=sizeof(state->program); return state->program;
}
static void neo_field(neo_manager_state *state,int field,int x,int y,int width,const char *placeholder) {
    size_t capacity; const char *value=neo_manager_field(state,field,&capacity); (void)capacity;
    bool focus=state->focus==field; const neo_ui_theme *t=state->ui.theme;
    neo_ui_panel(&state->ui,x,y,width,42,7,focus ? t->blue : t->edge,focus ? t->blue : t->edge);
    neo_ui_panel(&state->ui,x+1,y+1,width-2,40,6,neo_ui_mix(t->paper,t->shadow,5),t->paper);
    size_t length=strlen(value), cursor=focus ? (size_t)state->cursor : length;
    if (cursor>length) { cursor=length; }
    const char *display=value;
    while ((size_t)(display-value)<cursor && neo_ui_text_width(0,display,cursor-(size_t)(display-value))>width-28) {
        ++display; while (((unsigned char)*display&0xc0u)==0x80u) { ++display; }
    }
    if (focus && state->select_all && *value) {
        int selected=neo_ui_text_width(0,display,strlen(display))+6;
        if (selected>width-18) { selected=width-18; }
        neo_ui_panel(&state->ui,x+9,y+8,selected,26,2,neo_ui_mix(t->paper,t->blue,22),neo_ui_mix(t->paper,t->blue,22));
    }
    neo_ui_text(&state->ui,x+12,y+13,0,*value ? t->ink : t->muted,*value ? display : placeholder,width-24);
    if (focus && !state->select_all) {
        int caret=x+12+neo_ui_text_width(0,display,cursor-(size_t)(display-value));
        if (caret>x+width-12) { caret=x+width-12; }
        neo_ui_panel(&state->ui,caret,y+11,1,21,0,t->blue,t->blue);
    }
}
static void neo_document(neo_ui *ui,int x,int y,int size) {
    const neo_ui_theme *t=ui->theme;
    neo_ui_panel_alpha(ui,x,y+2,size,size+8,3,t->shadow,t->shadow,t->shadow_alpha/2u);
    uint32_t edge=neo_ui_mix(t->edge,t->blue,40);
    neo_ui_panel(ui,x,y,size,size+8,3,edge,edge);
    neo_ui_panel(ui,x+1,y+1,size-2,size+6,2,neo_ui_mix(t->paper,t->blue,10),neo_ui_mix(t->paper,t->blue,26));
    neo_ui_panel_alpha(ui,x+3,y+1,size-6,1,0,t->highlight,t->highlight,t->highlight_alpha);
    for (int i=0;i<3;++i) { neo_ui_panel(ui,x+8,y+12+i*6,size-16,2,0,t->blue,t->blue); }
}
static void neo_manager_draw(neo_manager_state *state,neo_frame *frame) {
    state->ui.theme=(state->appearance==2 || (!state->appearance && state->system_dark)) ? &neo_theme_dark : &neo_theme_light;
    neo_ui_begin(&state->ui,frame); neo_ui *ui=&state->ui; const neo_ui_theme *t=ui->theme;
    neo_ui_glass(ui,0,0,208,720,0);
    neo_ui_panel_alpha(ui,208,0,816,720,0,t->glass,t->glass,ui->reduce_transparency ? 255u : 72u);
    neo_ui_glass(ui,208,0,816,100,0);
    neo_ui_panel(ui,207,0,1,720,0,t->edge,t->edge);
    neo_ui_metal(ui,24,30,36,36,5,false,false,false,false);
    neo_ui_text(ui,33,34,2,t->blue,"n",24);
    neo_ui_text(ui,72,30,2,t->ink,"neo",115);
    neo_ui_text(ui,25,91,0,t->muted,"IMAGE LAUNCHER",170);
    static const char *navigation[]={"Image library","Open image","Settings","Running"};
    for (int i=0;i<4;++i) {
        if (state->page==i) { neo_ui_metal(ui,14,132+i*52,180,42,4,true,false,false,false); }
        neo_ui_panel(ui,30,147+i*52,10,10,3,state->page==i ? t->blue : t->muted,state->page==i ? t->blue : t->muted);
        neo_ui_text(ui,53,145+i*52,0,state->page==i ? t->ink : t->muted,navigation[i],135);
    }
    neo_ui_line(ui,24,320,160,t->muted);
    neo_ui_text(ui,25,340,0,t->muted,"LOCAL WORLD",160);
    char counts[80]; snprintf(counts,sizeof(counts),"%u images / %u roots",(unsigned)state->count,(unsigned)state->root_count);
    neo_ui_text(ui,25,372,0,t->muted,counts,162);
    neo_ui_text(ui,25,397,0,t->muted,"Nightash Metal",164);
    neo_ui_text(ui,25,671,0,t->muted,"Warp / Weft / Knight",170);
    if (state->page==0) {
        neo_ui_text(ui,240,30,3,t->ink,"Image library",540);
        neo_ui_text(ui,242,72,0,t->muted,"Choose a live world. Nothing runs until you launch it.",690);
        neo_button(state,860,30,140,"Open image",false,true);
        neo_ui_card(ui,240,111,760,68,8,true);
        neo_ui_text(ui,259,124,0,t->muted,"LIBRARY ROOT",545);
        neo_ui_text(ui,259,148,0,t->ink,state->root_count ? state->roots[state->active_root] : "Open images in place, or add a managed library directory.",550);
        neo_button(state,860,125,122,"Add library",false,true);
        neo_field(state,1,240,197,445,"Search images");
        neo_button(state,700,198,133,"Refresh",false,true);
        neo_button(state,848,198,152,"Next library",false,state->root_count>1);
        size_t indices[NEO_MANAGER_IMAGES], count=neo_manager_visible(state,indices);
        neo_ui_card(ui,240,258,447,314,8,false);
        if (!count) {
            neo_document(ui,426,323,48);
            neo_ui_text(ui,288,407,1,t->muted,state->count ? "No matching images" : "Your library starts here",365);
            neo_ui_text(ui,286,443,0,t->muted,"Open an image or add a library root.",370);
        }
        for (size_t row=0;row<5 && row+state->scroll<count;++row) {
            size_t index=indices[row+state->scroll]; neo_manager_image *image=&state->images[index]; int y=267+(int)row*59;
            if (index==state->selected) { neo_ui_metal(ui,249,y,429,55,4,true,false,false,false); }
            neo_document(ui,262,y+9,26);
            neo_ui_text(ui,306,y+7,1,t->ink,image->name,350);
            char detail[160]; snprintf(detail,sizeof(detail),"%s%s%s",image->valid ? image->receiver : "Invalid image",image->valid ? " / " : "",image->valid ? image->selector : "");
            neo_ui_text(ui,307,y+34,0,image->valid ? t->muted : t->error,detail,348);
        }
        neo_ui_card(ui,708,258,291,312,8,false);
        if (state->count) {
            neo_manager_image *image=&state->images[state->selected];
            neo_document(ui,731,282,40);
            neo_ui_text(ui,788,285,1,t->ink,image->name,190);
            neo_ui_text(ui,788,315,0,image->valid ? t->green : t->error,image->valid ? "Ready to open" : "Needs attention",190);
            neo_ui_line(ui,731,355,244,t->muted);
            neo_ui_text(ui,731,373,0,t->muted,"ENTRY POINT",240);
            char entry[160]; snprintf(entry,sizeof(entry),"%s / %s",*state->program ? state->program : image->receiver,*state->program ? "program entry" : image->selector);
            neo_ui_text(ui,731,399,0,t->ink,entry,242);
            neo_ui_text(ui,731,435,0,t->muted,"DEPLOYMENT",240);
            neo_ui_text(ui,731,461,0,t->ink,state->full ? "Full live image" : "Minimal program package",240);
            char revision[80]; snprintf(revision,sizeof(revision),image->root<0 || image->loose ? "Opened in place" : "Stored revision %" PRIu64,image->revision);
            neo_ui_text(ui,731,494,0,t->muted,revision,240);
            neo_button(state,731,519,244,"Launch image",true,image->valid);
        } else { neo_ui_text(ui,736,301,1,t->muted,"Image details",236); }
    } else if (state->page==1) {
        neo_ui_text(ui,240,30,3,t->ink,"Open an image",700);
        neo_ui_text(ui,242,73,0,t->muted,"Open in place, or import a separate copy into your library.",730);
        neo_ui_card(ui,240,123,760,425,8,false);
        neo_ui_text(ui,266,153,1,t->ink,"Image source",680);
        neo_ui_text(ui,267,184,0,t->muted,"Path to a Warp .neo image. Opening does not execute it.",680);
        neo_field(state,2,266,216,708,"Enter an image path");
        neo_button(state,266,281,168,"Open once",true,true);
        neo_button(state,450,281,184,"Import a copy",false,state->root_count>0);
        neo_button(state,650,281,220,"Register in place",false,state->launcher.enabled);
        neo_ui_line(ui,266,349,706,t->muted);
        neo_ui_text(ui,266,372,1,t->ink,"Library directory",680);
        neo_ui_text(ui,267,403,0,t->muted,"Choose an existing directory for managed image copies.",680);
        neo_field(state,3,266,438,520,"Enter a library directory");
        neo_button(state,802,439,169,"Add library",false,true);
        neo_ui_text(ui,266,506,0,t->muted,"Remote sources will appear here when verified downloads are supported.",705);
    } else if (state->page==4) {
        neo_ui_text(ui,240,30,3,t->ink,"Session output",700);
        neo_ui_text(ui,242,73,0,t->muted,"Captured output and errors. Scroll to read; Running selects another session.",730);
        neo_ui_card(ui,240,123,760,445,8,false);
        const neo_program_task *task=&state->tasks[state->task_index];
        const char *at=*task->failure ? task->failure : task->log;
        size_t line=0; int y=145;
        while (*at && y<545) {
            char text[128]; size_t length=0;
            while (*at && *at!='\n' && length<sizeof(text)-1) {
                text[length]=*at;
                if (length && neo_ui_text_width(0,text,length+1)>700) { break; }
                ++length; ++at;
            }
            text[length]=0; if (*at=='\n') { ++at; }
            if (line++>=state->log_scroll) { neo_ui_text(ui,267,y,0,t->ink,text,700); y+=20; }
        }
    } else if (state->page==3) {
        neo_ui_text(ui,240,30,3,t->ink,"Running sessions",700);
        neo_ui_text(ui,242,73,0,t->muted,"Each launch owns a separate image. Select a session to inspect its output.",730);
        neo_ui_card(ui,240,123,760,445,8,false);
        for (size_t i=0;i<8;++i) {
            if (!state->run_ids[i]) { continue; }
            int y=142+(int)i*50; char label[192];
            const neo_program_task *task=&state->tasks[i];
            const char *phase=*task->failure ? "failed" : task->finished ? task->session ? "finished" : "stopped" : "running";
            snprintf(label,sizeof(label),"#%" PRIu64 "  %s  /  %s  /  result %" PRId32,state->run_ids[i],state->run_names[i],phase,task->result);
            if (i==state->task_index) { neo_ui_metal(ui,254,y-5,730,44,4,true,false,false,false); }
            neo_ui_text(ui,267,y+7,0,t->ink,label,700);
        }
    } else {
        neo_ui_text(ui,240,30,3,t->ink,"Settings",700);
        neo_ui_text(ui,242,73,0,t->muted,state->launcher.enabled ? state->launcher.path : "Session settings. Persistent storage is unavailable or disabled.",730);
        neo_ui_card(ui,240,123,760,445,8,false);
        neo_ui_text(ui,267,145,1,t->ink,"Appearance",680);
        static const char *appearances[]={"System","Light","Dark"};
        for (int i=0;i<3;++i) { neo_button(state,267+i*154,180,140,appearances[i],state->appearance==i,true); }
        neo_button(state,733,180,239,ui->reduce_transparency ? "Transparency off" : "Transparency on",ui->reduce_transparency,true);
        neo_ui_text(ui,267,232,0,t->muted,"F6: appearance / F7: transparency. System falls back to Light when unavailable.",700);
        neo_ui_line(ui,267,260,706,t->edge);
        neo_ui_text(ui,267,278,1,t->ink,"Rendering",680);
        static const char *names[]={"Automatic","Software","OpenGL"};
        for (int i=0;i<3;++i) { neo_button(state,267+i*234,314,218,names[i],state->renderer==(neo_renderer)i,true); }
        neo_ui_line(ui,267,376,706,t->edge);
        neo_ui_text(ui,267,390,1,t->ink,"Launch mode",680);
        neo_button(state,267,427,218,"Full live image",state->full,true);
        neo_button(state,501,427,218,"Minimal package",!state->full,true);
        neo_button(state,735,427,237,state->launcher.config.profiles[state->launcher.config.active_profile].name,false,true);
        neo_ui_text(ui,267,488,0,t->muted,"Program object (optional). The right button cycles saved profiles.",690);
        neo_field(state,4,267,512,705,"Default image entry");
    }
    neo_ui_card(ui,240,591,760,85,8,true);
    const char *title="No image running"; char result[128];
    if (state->run_ids[state->task_index]) {
        snprintf(result,sizeof(result),state->tasks[state->task_index].failure[0] ? "Image stopped with an error" : state->tasks[state->task_index].finished ? "Image finished / result %" PRId32 : "Image running / result %" PRId32,state->tasks[state->task_index].result);
        title=result;
    }
    neo_ui_text(ui,259,607,0,state->tasks[state->task_index].failure[0] ? t->error : t->green,title,605);
    const char *detail=*state->tasks[state->task_index].failure ? state->tasks[state->task_index].failure : *state->tasks[state->task_index].log ? state->tasks[state->task_index].log : "Program output appears here. The launcher keeps its own state.";
    neo_ui_text(ui,259,637,0,t->muted,detail,605);
    if (state->run_ids[state->task_index]) { neo_button(state,886,610,96,state->tasks[state->task_index].finished ? "Clear" : "Stop",false,true); }
    neo_ui_text(ui,242,695,0,t->muted,state->status,750);
    if (!neo_services_capabilities(state->services).host_windows) {
        for (int row=0;row<14;++row) { neo_ui_panel(ui,state->mouse_x,state->mouse_y+row,1+row/2,1,0,t->ink,t->ink); }
    }
}

static void neo_manager_focus(neo_manager_state *state,int field) {
    size_t capacity; char *value=neo_manager_field(state,field,&capacity); (void)capacity;
    state->focus=field; state->cursor=(int)strlen(value); state->select_all=false;
}
static void neo_manager_insert(neo_manager_state *state,const char *bytes,size_t count) {
    if (!state->focus || !count) { return; }
    size_t capacity; char *text=neo_manager_field(state,state->focus,&capacity);
    size_t length=state->select_all ? 0 : strlen(text), cursor=state->select_all ? 0 : (size_t)state->cursor;
    for (size_t i=0;i<count;++i) { if ((unsigned char)bytes[i]<32 || bytes[i]==127) { return; } }
    if (length+count>=capacity || cursor>length) { neo_manager_status(state,"This field has reached its length limit."); return; }
    if (state->select_all) { text[0]=0; }
    memmove(text+cursor+count,text+cursor,length-cursor+1);
    memcpy(text+cursor,bytes,count); state->cursor=(int)(cursor+count); state->select_all=false;
    if (state->focus==1) { state->scroll=0; } state->dirty=true;
}
static void neo_manager_paste_poll(neo_manager_state *state);
static void neo_manager_paste(neo_manager_state *state) {
    if (!state->focus || state->clipboard_request) { return; }
    neo_status status=neo_services_clipboard(state->services,NEO_RIGHT_READ,&state->clipboard);
    if (status==NEO_OK) {
        status=neo_services_submit(state->services,state->clipboard,NEO_IO_READ,NULL,511,
            neo_services_clock(state->services)+UINT64_C(2000000000),&state->clipboard_request);
    }
    if (status!=NEO_OK) {
        if (state->clipboard.owner) { neo_services_revoke(state->services,state->clipboard); }
        state->clipboard=(neo_handle){0}; neo_manager_status(state,neo_status_name(status)); return;
    }
    size_t capacity; const char *text=neo_manager_field(state,state->focus,&capacity); (void)capacity;
    strcpy(state->clipboard_before,text); state->clipboard_field=state->focus;
    state->clipboard_cursor=state->cursor; state->clipboard_selection=state->select_all;
    /* Capture an immediately available clipboard during the paste gesture,
       before another application can replace its contents. Pending providers
       still finish through the regular nonblocking event loop. */
    neo_manager_paste_poll(state);
}
static void neo_manager_paste_poll(neo_manager_state *state) {
    if (!state->clipboard_request) { return; }
    neo_services_poll(state->services); neo_completion completion;
    if (neo_services_next(state->services,&completion)!=NEO_OK) { return; }
    if (completion.id==state->clipboard_request) {
        size_t capacity; const char *text=neo_manager_field(state,state->clipboard_field,&capacity); (void)capacity;
        bool current=state->focus==state->clipboard_field && state->cursor==state->clipboard_cursor &&
            state->select_all==state->clipboard_selection && !strcmp(text,state->clipboard_before);
        if (completion.status==NEO_OK && current) {
            size_t length=completion.length;
            while (length && (completion.bytes[length-1]=='\r' || completion.bytes[length-1]=='\n')) { --length; }
            neo_manager_insert(state,(const char *)completion.bytes,length);
        } else { neo_manager_status(state,current ? neo_status_name(completion.status) : "Paste cancelled because the active field changed."); }
    }
    neo_services_release(state->services,completion.id); neo_services_revoke(state->services,state->clipboard);
    state->clipboard_request=0; state->clipboard=(neo_handle){0}; state->dirty=true;
}
static void neo_manager_click(neo_manager_state *state,int x,int y) {
    if (x<208) {
        for (int i=0;i<4;++i) { if (neo_inside(x,y,14,132+i*52,180,42)) { state->page=i; state->focus=0; } }
        return;
    }
    if (neo_inside(x,y,886,610,96,40) && state->run_ids[state->task_index]) {
        if (state->tasks[state->task_index].finished) {
            neo_task_close(&state->tasks[state->task_index]); state->run_ids[state->task_index]=0;
            neo_manager_status(state,"Session cleared. Its private resources were released.");
        } else {
            neo_task_stop(&state->tasks[state->task_index]);
            neo_manager_status(state,"Session stopped. Output is retained until Clear.");
        }
        return;
    }
    if (neo_inside(x,y,259,607,605,55) && state->run_ids[state->task_index]) { state->page=4; state->focus=0; state->log_scroll=0; return; }
    if (state->page==0) {
        if (neo_inside(x,y,860,30,140,40) || neo_inside(x,y,860,125,122,40)) { state->page=1; neo_manager_focus(state,y<100 ? 2 : 3); }
        else if (neo_inside(x,y,240,197,445,42)) { neo_manager_focus(state,1); }
        else if (neo_inside(x,y,700,198,133,40)) { neo_manager_refresh(state); }
        else if (neo_inside(x,y,848,198,152,40) && state->root_count>1) { state->active_root=(state->active_root+1)%state->root_count; }
        else if (neo_inside(x,y,731,519,244,40)) { neo_manager_launch(state); }
        else if (neo_inside(x,y,249,267,429,295)) {
            size_t indices[NEO_MANAGER_IMAGES], count=neo_manager_visible(state,indices);
            size_t row=(size_t)(y-267)/59u+state->scroll;
            if (row<count) { state->selected=indices[row]; } state->focus=0;
        } else { state->focus=0; }
    } else if (state->page==1) {
        if (neo_inside(x,y,266,216,708,42)) { neo_manager_focus(state,2); }
        else if (neo_inside(x,y,266,438,520,42)) { neo_manager_focus(state,3); }
        else if (neo_inside(x,y,266,281,168,40)) { neo_manager_open(state,state->path); }
        else if (neo_inside(x,y,450,281,184,40)) { neo_manager_import(state); }
        else if (neo_inside(x,y,650,281,220,40) && state->launcher.enabled) {
            neo_launcher_config *config=&state->launcher.config;
            if (!neo_launcher_absolute(state->path)) { neo_manager_status(state,"Registration needs an absolute path so it survives a change of directory."); }
            else if (config->image_count==NEO_LAUNCHER_IMAGES) { neo_manager_status(state,"The saved image list is full."); }
            else if (neo_manager_open(state,state->path)) {
                bool found=false;
                for (size_t i=0;i<config->image_count;++i) { found=found || !strcmp(config->images[i].path,state->path); }
                if (!found) {
                    neo_registered_image *image=&config->images[config->image_count++];
                    strcpy(image->path,state->path); image->profile=config->active_profile;
                    state->settings_dirty=true; state->settings_changed=neo_services_clock(state->services);
                }
                neo_manager_status(state,"Image registered in place. Its source was not copied or executed.");
            }
        }
        else if (neo_inside(x,y,802,439,169,40)) {
            if (neo_manager_root(state,state->root_path)) { neo_manager_refresh(state); state->page=0; neo_manager_status(state,"Library added. Images were inspected without running them."); }
        } else { state->focus=0; }
    } else if (state->page==3) {
        if (neo_inside(x,y,254,137,730,400)) {
            size_t row=(size_t)(y-137)/50u;
            if (state->run_ids[row]) { state->task_index=row; }
        }
    } else {
        for (int i=0;i<3;++i) {
            if (neo_inside(x,y,267+i*154,180,140,40)) { state->appearance=i; }
            if (neo_inside(x,y,267+i*234,314,218,40)) { state->requested_renderer=(neo_renderer)i; }
        }
        if (neo_inside(x,y,733,180,239,40)) { state->ui.reduce_transparency=!state->ui.reduce_transparency; }
        if (neo_inside(x,y,267,427,218,40)) { state->full=true; }
        if (neo_inside(x,y,501,427,218,40)) { state->full=false; }
        if (neo_inside(x,y,735,427,237,40)) {
            neo_launcher_config *config=&state->launcher.config;
            neo_launch_profile *old=&config->profiles[config->active_profile];
            old->full=state->full; old->renderer=state->renderer; strcpy(old->program,state->program);
            config->active_profile=(config->active_profile+1)%config->profile_count;
            const neo_launch_profile *profile=&config->profiles[config->active_profile];
            state->full=profile->full; state->requested_renderer=profile->renderer; strcpy(state->program,profile->program);
            state->settings_dirty=true; state->settings_changed=neo_services_clock(state->services);
        }
        if (neo_inside(x,y,267,512,705,42)) { neo_manager_focus(state,4); } else { state->focus=0; }
    }
}
static void neo_manager_edit(neo_manager_state *state,const neo_input *input) {
    if (!state->focus) { return; }
    size_t capacity; char *text=neo_manager_field(state,state->focus,&capacity); size_t length=strlen(text);
    if ((size_t)state->cursor>length) { state->cursor=(int)length; }
    if (input->kind==NEO_INPUT_TEXT) {
        neo_manager_insert(state,input->text,strlen(input->text));
    } else if (input->kind==NEO_INPUT_KEY && input->pressed) {
        if (input->code==NEO_KEY_A && (input->modifiers&2)) { state->select_all=true; return; }
        if ((input->code==NEO_KEY_BACKSPACE || input->code==NEO_KEY_DELETE) && state->select_all) {
            text[0]=0; state->cursor=0; state->select_all=false; return;
        }
        if (input->code==NEO_KEY_HOME) { state->cursor=0; }
        if (input->code==NEO_KEY_END) { state->cursor=(int)length; }
        if ((input->code==NEO_KEY_LEFT || input->code==NEO_KEY_BACKSPACE) && state->cursor>0) {
            int previous=state->cursor-1;
            while (previous>0 && ((unsigned char)text[previous]&0xc0u)==0x80u) { --previous; }
            if (input->code==NEO_KEY_BACKSPACE) { memmove(text+previous,text+state->cursor,length-(size_t)state->cursor+1); }
            state->cursor=previous;
        }
        if ((input->code==NEO_KEY_RIGHT || input->code==NEO_KEY_DELETE) && (size_t)state->cursor<length) {
            int next=state->cursor+1;
            while ((size_t)next<length && ((unsigned char)text[next]&0xc0u)==0x80u) { ++next; }
            if (input->code==NEO_KEY_DELETE) { memmove(text+state->cursor,text+next,length-(size_t)next+1); }
            else { state->cursor=next; }
        }
        if (input->code!=NEO_KEY_A) { state->select_all=false; }
    }
}
static void neo_manager_input(neo_manager_state *state,const neo_input *input) {
    state->dirty=true;
    if (input->kind==NEO_INPUT_FOCUS && !input->code) { state->mouse_down=false; }
    if (input->kind==NEO_INPUT_CLOSE) { state->quit=true; return; }
    if (input->kind==NEO_INPUT_POINTER || input->kind==NEO_INPUT_BUTTON) {
        neo_ui_point(&state->ui,input->x,input->y,&state->mouse_x,&state->mouse_y);
    }
    if (input->kind==NEO_INPUT_BUTTON && input->code==1) {
        if (input->pressed) { state->mouse_down=true; state->press_x=state->mouse_x; state->press_y=state->mouse_y; }
        else {
            int dx=state->mouse_x-state->press_x,dy=state->mouse_y-state->press_y;
            if (state->mouse_down && dx>=-10 && dx<=10 && dy>=-10 && dy<=10) { neo_manager_click(state,state->mouse_x,state->mouse_y); }
            state->mouse_down=false;
        }
    }
    if (input->kind==NEO_INPUT_WHEEL && state->page==0) {
        size_t indices[NEO_MANAGER_IMAGES], count=neo_manager_visible(state,indices);
        if (input->dy<0 && state->scroll+5<count) { ++state->scroll; }
        if (input->dy>0 && state->scroll) { --state->scroll; }
    }
    if (input->kind==NEO_INPUT_WHEEL && state->page==4) {
        if (input->dy<0 && state->log_scroll<4096) { ++state->log_scroll; }
        if (input->dy>0 && state->log_scroll) { --state->log_scroll; }
    }
    if (input->kind==NEO_INPUT_KEY && input->pressed) {
        if (input->code==NEO_KEY_F6) { state->appearance=(state->appearance+1)%3; return; }
        if (input->code==NEO_KEY_F7) { state->ui.reduce_transparency=!state->ui.reduce_transparency; return; }
        if ((input->code==NEO_KEY_V && (input->modifiers&2)) ||
            (input->code==NEO_KEY_INSERT && (input->modifiers&1))) { neo_manager_paste(state); return; }
        if (input->code==NEO_KEY_ESCAPE) { state->focus=0; state->page=0; }
        if (input->code==NEO_KEY_TAB && state->page<3) { neo_manager_focus(state,state->page==0 ? 1 : state->page==2 ? 4 : state->focus==2 ? 3 : 2); }
        if (input->code==NEO_KEY_ENTER) {
            if (state->page==0 && state->focus!=1) { neo_manager_launch(state); }
            else if (state->page==0 && state->focus==1) {
                size_t indices[NEO_MANAGER_IMAGES], count=neo_manager_visible(state,indices);
                if (count) { state->selected=indices[0]; state->focus=0; state->scroll=0; }
            }
            else if (state->page==1 && state->focus==2) { neo_manager_open(state,state->path); }
            else if (state->page==1 && state->focus==3 && neo_manager_root(state,state->root_path)) { neo_manager_refresh(state); state->page=0; }
        }
        if (!state->focus && state->page==0 && state->count) {
            size_t indices[NEO_MANAGER_IMAGES], count=neo_manager_visible(state,indices), position=0;
            for (size_t i=0;i<count;++i) { if (indices[i]==state->selected) { position=i; break; } }
            if (input->code==NEO_KEY_DOWN && position+1<count) { ++position; }
            if (input->code==NEO_KEY_UP && position) { --position; }
            if (count && (input->code==NEO_KEY_DOWN || input->code==NEO_KEY_UP)) { state->selected=indices[position]; }
            if (position<state->scroll) { state->scroll=position; }
            if (position>=state->scroll+5) { state->scroll=position-4; }
        }
    }
    neo_manager_edit(state,input);
}

static void neo_manager_close(neo_manager_state *state) {
    for (size_t i=0;i<8;++i) { neo_task_close(&state->tasks[i]); }
    neo_native_end(); neo_launcher_close(&state->launcher); neo_services_close(state->services); neo_platform_free(state);
}
static void neo_manager_settings(neo_manager_state *state,bool closing) {
    neo_launcher *launcher=&state->launcher;
    if (!launcher->enabled) { return; }
    neo_launcher_config *config=&launcher->config;
    neo_launch_profile *profile=&config->profiles[config->active_profile];
    bool changed=config->appearance!=state->appearance || config->opaque!=state->ui.reduce_transparency ||
        profile->full!=state->full || profile->renderer!=state->renderer || strcmp(profile->program,state->program);
    config->appearance=state->appearance; config->opaque=state->ui.reduce_transparency;
    profile->full=state->full; profile->renderer=state->renderer; strcpy(profile->program,state->program);
    for (size_t i=0;i<state->root_count && config->root_count<NEO_LAUNCHER_ROOTS;++i) {
        bool found=false;
        for (size_t j=0;j<config->root_count;++j) { found=found || !strcmp(state->roots[i],config->roots[j]); }
        if (!found && neo_launcher_absolute(state->roots[i])) { strcpy(config->roots[config->root_count++],state->roots[i]); changed=true; }
    }
    uint64_t now=neo_services_clock(state->services);
    if (changed) { state->settings_dirty=true; state->settings_changed=now; }
    if (state->settings_dirty && (closing || now-state->settings_changed>=UINT64_C(500000000))) {
        neo_status status=neo_launcher_save(launcher); state->settings_dirty=false;
        if (status!=NEO_OK) {
            launcher->enabled=false;
            neo_manager_status(state,status==NEO_CONFLICT ? "Settings changed in another launcher. Reopen to reload them; this session was not saved." : "Settings could not be saved. This session remains usable.");
            fprintf(stderr,"neo manager settings: %s; session changes were not saved\n",neo_status_name(status));
        }
    }
}
static neo_status neo_manager_present(neo_manager_state *state) {
    neo_frame frame;
    neo_status status=neo_services_acquire(state->services,state->surface,&frame);
    if (status!=NEO_OK) { return status; }
    neo_manager_draw(state,&frame); state->dirty=false;
    return neo_services_present(state->services,&frame);
}
int neo_manager(int argc,char **argv,const neo_code_platform *platform) {
    neo_manager_state *state=neo_platform_calloc(1,sizeof(*state)); if (!state) { return 1; }
    state->platform=platform; state->full=true; state->dirty=true; state->mouse_x=-50; state->mouse_y=-50;
    const char *preview=NULL,*config_path=NULL; bool clean=false; int requested_page=-1;
    for (int i=2;i<argc;++i) {
        if (!strcmp(argv[i],"--config") && i+1<argc) { config_path=argv[++i]; }
        else if (!strcmp(argv[i],"--clean")) { clean=true; }
    }
#ifndef NEO_FREESTANDING
    for (int i=2;i+1<argc;++i) { if (!strcmp(argv[i],"--preview")) { preview=argv[i+1]; } }
#endif
    neo_status status=preview ? neo_services_headless(&state->services) : neo_platform_services(true,&state->services);
    if (status!=NEO_OK) { fprintf(stderr,"neo manager: %s\n",neo_status_name(status)); neo_manager_close(state); return 1; }
    neo_status settings=neo_launcher_open(&state->launcher,state->services,config_path,clean || preview);
    if (settings!=NEO_OK && settings!=NEO_UNSUPPORTED) { fprintf(stderr,"neo manager settings: %s; persistence disabled\n",neo_status_name(settings)); }
    neo_launcher_config *config=&state->launcher.config;
    state->appearance=config->appearance; state->ui.reduce_transparency=config->opaque;
    const neo_launch_profile *profile=&config->profiles[config->active_profile];
    state->full=profile->full; state->renderer=profile->renderer; strcpy(state->program,profile->program);
    for (size_t i=0;i<config->root_count;++i) { neo_manager_root(state,config->roots[i]); }
    if (!config->root_count && state->launcher.enabled && !config_path) {
        char directory[512];
        if (neo_services_user_directory(state->services,NEO_DIRECTORY_DATA,true,directory,sizeof(directory))==NEO_OK) { neo_manager_root(state,directory); }
    }
    for (size_t i=0;i<config->image_count;++i) { neo_manager_open(state,config->images[i].path); }
    neo_services_appearance(state->services,&state->system_dark);
    for (int i=2;i<argc;++i) {
        if (!strcmp(argv[i],"--config") && i+1<argc) { ++i; }
        else if (!strcmp(argv[i],"--clean")) { }
        else if (!strcmp(argv[i],"--preview") && i+1<argc && preview) { ++i; }
        else if (!strcmp(argv[i],"--view") && i+1<argc) {
            const char *page=argv[++i];
            requested_page=!strcmp(page,"open") ? 1 : !strcmp(page,"settings") ? 2 : !strcmp(page,"running") ? 3 : !strcmp(page,"output") ? 4 : !strcmp(page,"library") ? 0 : -1;
            if (requested_page<0) { status=NEO_INVALID; }
        }
        else if (!strcmp(argv[i],"--theme") && i+1<argc) {
            const char *theme=argv[++i];
            state->appearance=!strcmp(theme,"light") ? 1 : !strcmp(theme,"dark") ? 2 : 0;
            if (strcmp(theme,"system") && strcmp(theme,"light") && strcmp(theme,"dark")) { status=NEO_INVALID; }
        }
        else if (!strcmp(argv[i],"--opaque")) { state->ui.reduce_transparency=true; }
        else if (!strcmp(argv[i],"--library") && i+1<argc) { neo_manager_root(state,argv[++i]); }
        else if (!strcmp(argv[i],"--renderer") && i+1<argc) {
            const char *renderer=argv[++i]; state->renderer=!strcmp(renderer,"software") ? NEO_RENDER_SOFTWARE : !strcmp(renderer,"opengl") ? NEO_RENDER_OPENGL : NEO_RENDER_AUTO;
            if (strcmp(renderer,"software") && strcmp(renderer,"opengl") && strcmp(renderer,"auto")) { status=NEO_INVALID; }
        } else if (!strcmp(argv[i],"--program") && i+1<argc) { snprintf(state->program,sizeof(state->program),"%s",argv[++i]); }
        else if (argv[i][0]=='-') { status=NEO_INVALID; }
        else { neo_manager_open(state,argv[i]); }
    }
    if (state->root_count) { neo_manager_refresh(state); }
    if (!state->count) {
        static const char *defaults[]={"../neo-image/neo-os/image.neo","neo-os/image.neo","neo/neo-os/image.neo"};
        for (size_t i=0;i<sizeof(defaults)/sizeof(defaults[0]);++i) { if (neo_manager_open(state,defaults[i])) { break; } }
        if (!state->count && argc>0) {
            const char *separator=NULL;
            for (const char *ch=argv[0];*ch;++ch) { if (*ch=='/' || *ch=='\\') { separator=ch; } }
            if (separator && (size_t)(separator-argv[0])<400) {
                char path[512]; size_t prefix=(size_t)(separator-argv[0])+1;
                memcpy(path,argv[0],prefix); strcpy(path+prefix,"../../../../neo-image/neo-os/image.neo");
                neo_manager_open(state,path);
            }
        }
    }
    neo_manager_refresh(state);
    if (requested_page>=0) { state->page=requested_page; }
    if (status==NEO_OK) { status=neo_services_renderer(state->services,state->renderer); }
    if (status==NEO_OK) { status=neo_services_surface(state->services,1024,720,&state->surface); }
    state->requested_renderer=state->renderer;
    if (status==NEO_OK) {
        for (unsigned i=0;i<32;++i) {
            neo_input initial; neo_status next=neo_services_input(state->services,&initial);
            if (next==NEO_PENDING) { break; }
            if (next==NEO_CLOSED) { continue; }
            if (next!=NEO_OK) { status=next; break; }
            if (initial.kind==NEO_INPUT_RESIZE && initial.width && initial.height) {
                status=neo_services_resize(state->services,state->surface,initial.width,initial.height);
            }
        }
    }
    if (status==NEO_OK) { neo_manager_status(state,"Select an image to inspect its entry and launch settings."); status=neo_manager_present(state); }
    if (status==NEO_OK && !preview) { printf("neo manager library %zu images\n",state->count); puts("neo manager ready"); fflush(stdout); }
#ifndef NEO_FREESTANDING
    if (preview && status==NEO_OK) {
        neo_frame frame; status=neo_services_acquire(state->services,state->surface,&frame);
        if (status==NEO_OK) {
            FILE *output=neo_platform_file_open(preview,"wb");
            if (!output) { status=NEO_IO_ERROR; }
            else {
                fprintf(output,"P6\n%u %u\n255\n",frame.width,frame.height);
                for (uint32_t y=0;y<frame.height;++y) {
                    for (uint32_t x=0;x<frame.width;++x) { fwrite(frame.pixels+(size_t)y*frame.stride+x*4u,1,3,output); }
                }
                bool failed=ferror(output)!=0; if (fclose(output)) { failed=true; }
                if (failed) { status=NEO_IO_ERROR; }
            }
            neo_services_abandon(state->services,&frame);
        }
        state->quit=true;
    }
#endif
    while (status==NEO_OK && !state->quit) {
        uint64_t now=neo_services_clock(state->services);
        if (!state->appearance && now-state->appearance_checked>=UINT64_C(1000000000)) {
            bool dark=false; neo_services_appearance(state->services,&dark);
            if (dark!=state->system_dark) { state->system_dark=dark; state->dirty=true; }
            state->appearance_checked=now;
        }
        neo_manager_paste_poll(state);
        for (size_t i=0;i<8;++i) {
            neo_program_task *task=&state->tasks[i];
            if (!task->session || task->finished) { continue; }
            neo_task_poll(task); state->dirty=true;
            if (task->finished) { printf("neo manager result %" PRId32 "\n",task->result); fflush(stdout); }
        }
        for (unsigned batch=0;batch<32;++batch) {
            neo_input input; neo_status next=neo_services_input(state->services,&input);
            if (next==NEO_PENDING) { break; }
            if (next==NEO_CLOSED) { continue; }
            if (next!=NEO_OK) { status=next; break; }
            if (input.kind==NEO_INPUT_RESIZE) {
                if (input.width && input.height) { status=neo_services_resize(state->services,state->surface,input.width,input.height); state->dirty=true; }
            } else { neo_manager_input(state,&input); }
        }
        if (state->requested_renderer!=state->renderer) {
            neo_renderer previous=state->renderer;
            neo_services_revoke(state->services,state->surface);
            neo_status changed=neo_services_renderer(state->services,state->requested_renderer);
            if (changed==NEO_OK) { changed=neo_services_surface(state->services,1024,720,&state->surface); }
            if (changed!=NEO_OK) {
                state->requested_renderer=previous;
                status=neo_services_renderer(state->services,previous);
                if (status==NEO_OK) { status=neo_services_surface(state->services,1024,720,&state->surface); }
                neo_manager_status(state,"That renderer is unavailable. The previous choice was restored.");
            }
            state->renderer=state->requested_renderer;
            state->dirty=true;
        }
        neo_manager_settings(state,state->quit);
        if (status==NEO_OK && state->dirty && !state->quit) { status=neo_manager_present(state); }
        neo_services_wait(state->services,16);
    }
    if (status!=NEO_OK) { fprintf(stderr,"neo manager: %s\n",neo_status_name(status)); }
    neo_manager_close(state); return status==NEO_OK ? 0 : 1;
}

typedef struct { const char *text; bool delayed; } neo_manager_test_clipboard;
static uint64_t neo_manager_test_clock(void *context) { (void)context; return 1; }
static neo_status neo_manager_test_clip(void *context,void **native) { *native=context; return NEO_OK; }
static neo_status neo_manager_test_step(void *context,void *native,neo_io_kind operation,void **ticket,
    unsigned char *bytes,size_t capacity,size_t *length,void **accepted) {
    neo_manager_test_clipboard *clipboard=context; (void)native; (void)accepted;
    if (operation!=NEO_IO_READ) { return NEO_DENIED; }
    if (clipboard->delayed && !*ticket) { *ticket=context; return NEO_PENDING; }
    *length=strlen(clipboard->text);
    if (*length>capacity) { return NEO_TRUNCATED; }
    memcpy(bytes,clipboard->text,*length); return NEO_OK;
}
bool neo_manager_selftest(const char *source_path,const neo_code_platform *platform) {
    neo_manager_state *state=neo_platform_calloc(1,sizeof(*state)); if (!state) { return false; }
    state->platform=platform; state->full=true; neo_launcher_defaults(&state->launcher.config);
    bool passed=neo_services_headless(&state->services)==NEO_OK &&
        neo_services_surface(state->services,1024,720,&state->surface)==NEO_OK && neo_manager_open(state,source_path);
    if (passed) { passed=neo_manager_present(state)==NEO_OK; }
    if (passed) {
        passed=state->count==1 && state->images[0].valid;
        neo_frame frame;
        passed=passed && neo_services_acquire(state->services,state->surface,&frame)==NEO_OK;
        if (passed) {
            const unsigned char *pixel=frame.pixels+500*frame.stride+400*4;
            passed=pixel[0]==0xfa && pixel[1]==0xf7 && pixel[2]==0xef;
            neo_services_abandon(state->services,&frame);
        }
        state->appearance=2;
        passed=passed && neo_manager_present(state)==NEO_OK && neo_services_acquire(state->services,state->surface,&frame)==NEO_OK;
        if (passed) {
            const unsigned char *pixel=frame.pixels+500*frame.stride+400*4;
            passed=pixel[0]==0x29 && pixel[1]==0x29 && pixel[2]==0x26;
            neo_services_abandon(state->services,&frame);
        }
        state->ui.reduce_transparency=true;
        passed=passed && neo_manager_present(state)==NEO_OK && neo_services_acquire(state->services,state->surface,&frame)==NEO_OK;
        if (passed) {
            const unsigned char *pixel=frame.pixels+600*frame.stride+100*4;
            passed=pixel[0]==0x33 && pixel[1]==0x3b && pixel[2]==0x43;
            neo_services_abandon(state->services,&frame);
        }
        neo_input press={.kind=NEO_INPUT_BUTTON,.code=1,.pressed=true,.x=760,.y=530};
        neo_manager_input(state,&press); passed=passed && state->mouse_down && !state->tasks[state->task_index].session;
        press.pressed=false; neo_manager_input(state,&press);
        for (unsigned i=0;i<64 && state->tasks[state->task_index].session && !state->tasks[state->task_index].finished;++i) { neo_task_poll(&state->tasks[state->task_index]); }
        passed=passed && state->tasks[state->task_index].session && state->tasks[state->task_index].finished && !state->tasks[state->task_index].failure[0] && state->tasks[state->task_index].result==42;
        neo_manager_click(state,900,630); passed=passed && !state->tasks[state->task_index].session;
        strcpy(state->program,"text-tool");
        neo_launch_profile *profile=&state->launcher.config.profiles[0];
        profile->argument_count=1; strcpy(profile->arguments[0],"abc");
        neo_manager_launch(state); size_t first=state->task_index;
        strcpy(profile->arguments[0],"1234567"); neo_manager_launch(state); size_t second=state->task_index;
        for (unsigned i=0;i<64;++i) { neo_task_poll(&state->tasks[first]); neo_task_poll(&state->tasks[second]); }
        passed=passed && first!=second && state->tasks[first].session!=state->tasks[second].session &&
            state->tasks[first].result==3 && state->tasks[second].result==7 && state->run_ids[first]!=state->run_ids[second];
        if (!passed) { fprintf(stderr,"manager sessions: slots %zu/%zu results %d/%d failures %s / %s\n",first,second,state->tasks[first].result,state->tasks[second].result,state->tasks[first].failure,state->tasks[second].failure); }
        neo_manager_click(state,45,301); passed=passed && state->page==3;
        neo_manager_click(state,300,150+(int)first*50); passed=passed && state->task_index==first;
        neo_manager_click(state,900,630);
        passed=passed && !state->tasks[first].session && state->tasks[second].session;
        neo_manager_click(state,45,196); neo_manager_focus(state,2);
        neo_input text={.kind=NEO_INPUT_TEXT}; strcpy(text.text,"missing.neo"); neo_manager_edit(state,&text);
        neo_manager_click(state,280,295); passed=passed && state->count==1 && state->page==1;
        neo_manager_click(state,45,249); passed=passed && state->page==2;
        passed=passed && neo_manager_present(state)==NEO_OK;
        passed=passed && neo_launcher_open(&state->launcher,state->services,"memory",false)==NEO_OK;
        neo_manager_settings(state,true);
        neo_launcher *reopened=neo_platform_calloc(1,sizeof(*reopened));
        if (reopened) {
            passed=passed && neo_launcher_open(reopened,state->services,"memory",false)==NEO_OK &&
                reopened->config.appearance==2 && reopened->config.opaque && !strcmp(reopened->config.profiles[0].program,"text-tool");
            neo_launcher_close(reopened); neo_platform_free(reopened);
        } else { passed=false; }
        neo_launcher_close(&state->launcher);
        if (!passed) { fputs("manager selftest: navigation or persistence failed\n",stderr); }
    }
    if (passed) {
        state->program[0]=0;
        neo_services_close(state->services); state->services=NULL;
        if (!passed) { fputs("manager selftest: clipboard setup failed\n",stderr); }
        neo_manager_test_clipboard clipboard={"text-tool",false};
        neo_service_backend backend={.clock_ns=neo_manager_test_clock,.clipboard=neo_manager_test_clip,.step=neo_manager_test_step};
        passed=neo_services_open(&backend,&clipboard,(neo_capabilities){0},&state->services)==NEO_OK;
        if (passed) {
            neo_manager_focus(state,4); neo_manager_paste(state);
            passed=!strcmp(state->program,"text-tool");
            clipboard.text="abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz";
            state->select_all=true; neo_manager_paste(state);
            passed=passed && !strcmp(state->program,"text-tool") && state->select_all;
            clipboard.text="discard"; clipboard.delayed=true;
            neo_manager_paste(state); neo_manager_focus(state,2); neo_manager_paste_poll(state);
            passed=passed && !strcmp(state->program,"text-tool") && !strcmp(state->path,"missing.neo");
        }
        neo_services_close(state->services); state->services=NULL;
        if (!passed) { fputs("manager selftest: clipboard edit failed\n",stderr); }
    }
    if (passed) { puts("PASS portable manager: Nightash palettes, release activation, independent profiled sessions, Running selection/clear, bounded paste and invalid-path recovery"); }
    neo_manager_close(state); return passed;
}
