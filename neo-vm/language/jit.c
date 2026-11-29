#include "language_bindings.h"
#include "platform.h"
#include "jit.h"
#include "weft.h"
#include "machine.h"
#include "literal.h"

#include <limits.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

enum { NEO_DEPTH=NEO_TEXT_FRAMES, NEO_CELLS=NEO_GRAPH_CELLS, NEO_WRITE_MARK=NEO_CELLS, NEO_ARGUMENT=NEO_CELLS+1, NEO_TRACE_COUNT=NEO_ARGUMENT+NEO_MAX_ARGUMENTS, NEO_TRACE_BASE=NEO_TRACE_COUNT+1, NEO_DEFERRED_BASE=NEO_TRACE_BASE+2*NEO_TRACE_LIMIT, NEO_LIFECYCLE=NEO_DEFERRED_BASE+NEO_DEFERRED_WORDS,
       NEO_RECURSION_CONTROL=NEO_LIFECYCLE+2, NEO_RECURSION_ARGUMENT=NEO_RECURSION_CONTROL+5,
       NEO_RECURSION_RICH=NEO_RECURSION_ARGUMENT+NEO_MAX_ARGUMENTS,
       NEO_RECURSION_RESULT=NEO_RECURSION_RICH+NEO_MAX_ARGUMENTS*NEO_TEXT_WORDS,
       NEO_TEXT_BASE=NEO_RECURSION_RESULT+NEO_TEXT_WORDS,
       NEO_BYTES=NEO_NATIVE_CODE_LIMIT, NEO_FRAME=NEO_MAX_ARGUMENTS*4, NEO_STACK=NEO_DEPTH*NEO_FRAME };
_Static_assert((int)NEO_TEXT_BASE==(int)NEO_NATIVE_PREFIX,"native frame prefix agrees with public bounds");
_Static_assert(NEO_VALUE_RECORDS<UINT16_MAX,"record identifiers fit the compact map");
typedef struct {
    size_t child, next;
    char *atom;
} neo_cell;

/* Structural cells and unused IDs share only this immutable empty spelling.
   Nonempty atoms own their allocation; graph connections remain numeric IDs. */
static char neo_empty_atom[]="";

enum { NEO_IMPORT_GRANTS=32 };
typedef struct {
    char receiver[64], alias[64], target[64], selector[64];
    char caller_package[64], target_package[64];
    bool active;
} neo_import_grant;

typedef struct {
    uint64_t revision;
    size_t body,receiver,parameters,count;
    unsigned rights;
    char receive_kind;
    bool tracing;
} neo_compile_key;

enum { NEO_PREPARED_BODIES=4 };

/* These are templates, not executable pages. Trace names borrow spellings from
   this graph revision, so entries must be released before the graph's atoms.
   Keep code actual-sized and bound the number of retained preparations. */
typedef struct {
    neo_compile_key key;
    size_t length,record_count,trace_count,persistent_records,activation_words,activation_depth;
    uint16_t records[NEO_VALUE_RECORDS];
    neo_trace_event trace[NEO_TRACE_LIMIT];
    unsigned char code[];
} neo_prepared_body;

enum { NEO_MEMORY_DEFAULT=32*1024*1024, NEO_MEMORY_MAX=256*1024*1024 };
typedef struct {
    size_t used,peak,limit,references;
    const char *failure;
} neo_memory_budget;

/* Every runtime-owned allocation retains this shared budget. Header alignment
   must support any C payload, including doubles and session structs. Counting
   headers and the budget itself makes simultaneous candidates visible too. */
typedef union {
    struct { neo_memory_budget *budget; size_t bytes; } allocation;
    max_align_t alignment;
} neo_memory_header;

struct neo_session {
    neo_memory_budget *memory;
    neo_cell cells[NEO_CELLS];
    const char *cursor;
    const char *parse_failure;
    size_t count, objects, receiver, length, jumps, branch, address;
    int32_t slots[NEO_CELLS];
    char *text_slots[NEO_CELLS];
    size_t live_value_bytes,live_value_limit;
    size_t source_atom_bytes,source_atom_limit;
    uint16_t records[NEO_VALUE_RECORDS];
    size_t record_count;
    size_t persistent_records,activation_words,activation_depth;
    bool records_locked;
    size_t text_argument;
    char *text_result;
    char receive_kind;
    uint32_t text_destination;
    uint32_t requested_text;
    unsigned char code[NEO_BYTES];
    size_t overflow[NEO_CELLS];
    size_t returns[NEO_CELLS], return_count;
    bool tracing, code_failed;
    size_t trace_count;
    neo_trace_event trace[NEO_TRACE_LIMIT];
    size_t root, entry;
    uint64_t revision;
    int32_t *document;
    neo_document_sink *document_sink;
    void *document_context;
    unsigned document_rights, compile_rights;
    size_t scope_object;
    bool checking;
    bool executing;
    neo_import_grant imports[NEO_IMPORT_GRANTS];
    char document_package[64];
    neo_deferred_sink *schedule;
    void *schedule_context;
    bool scheduling;
    neo_buffer_sink *buffer;
    void *buffer_context;
    char buffer_package[64];
    neo_io_sink *io;
    void *io_context;
    char argument_package[64], arguments[NEO_PROGRAM_ARGUMENTS][NEO_VALUE_CAPACITY];
    size_t argument_count;
    size_t sub_members[NEO_DEPTH], sub_objects[NEO_DEPTH], sub_owners[NEO_DEPTH];
    size_t sub_offsets[NEO_DEPTH], sub_count;
    char sub_kinds[NEO_DEPTH][NEO_MAX_ARGUMENTS];
    unsigned sub_results[NEO_DEPTH];
    size_t sub_relocs[NEO_CELLS], sub_reloc_targets[NEO_CELLS], sub_reloc_count;
    neo_compile_key prepared_key;
    bool prepared_valid;
    neo_prepared_body *prepared[NEO_PREPARED_BODIES];
    size_t prepared_next;
    uint64_t compile_attempts,cache_hits;
};
typedef neo_session neo_jit;

static size_t neo_frame_words(const neo_jit *session) {
    return NEO_TEXT_BASE+session->record_count*NEO_TEXT_WORDS+session->activation_words;
}

static void *neo_memory_malloc(neo_memory_budget *budget,size_t bytes) {
    if (!budget) { return NULL; }
    budget->failure=NULL;
    if (bytes>SIZE_MAX-sizeof(neo_memory_header) ||
        bytes+sizeof(neo_memory_header)>budget->limit-budget->used) {
        budget->failure="runtime memory limit exceeded";
        return NULL;
    }
    size_t charge=bytes+sizeof(neo_memory_header);
    neo_memory_header *header=neo_platform_malloc(charge);
    if (!header) { budget->failure="out of memory"; return NULL; }
    header->allocation.budget=budget;
    header->allocation.bytes=charge;
    budget->used+=charge;
    if (budget->used>budget->peak) { budget->peak=budget->used; }
    ++budget->references;
    return header+1;
}

static void *neo_jit_malloc(const neo_jit *session,size_t bytes) {
    return session ? neo_memory_malloc(session->memory,bytes) : NULL;
}

static void *neo_jit_calloc(const neo_jit *session,size_t count,size_t bytes) {
    if (bytes && count>SIZE_MAX/bytes) {
        session->memory->failure="runtime allocation size overflow";
        return NULL;
    }
    void *memory=neo_jit_malloc(session,count*bytes);
    if (memory) { memset(memory,0,count*bytes); }
    return memory;
}

static const char *neo_memory_failure(const neo_jit *session) {
    return session->memory->failure ? session->memory->failure : "out of memory";
}

static void neo_jit_free(void *memory) {
    if (!memory) { return; }
    neo_memory_header *header=(neo_memory_header *)memory-1;
    neo_memory_budget *budget=header->allocation.budget;
    budget->used-=header->allocation.bytes;
    neo_platform_free(header);
    if (!--budget->references) { neo_platform_free(budget); }
}

/* Policy changes invalidate every retained body, including ones that are not
   currently selected. A revoked grant must never be recovered by a cache hit. */
static void neo_prepared_clear(neo_jit *session) {
    session->prepared_valid=false;
    for (size_t i=0; i<NEO_PREPARED_BODIES; ++i) {
        neo_jit_free(session->prepared[i]);
        session->prepared[i]=NULL;
    }
    session->prepared_next=0;
}

static bool neo_compile_key_equal(const neo_compile_key *a,const neo_compile_key *b) {
    return a->revision==b->revision && a->body==b->body && a->receiver==b->receiver &&
        a->parameters==b->parameters && a->count==b->count && a->rights==b->rights &&
        a->receive_kind==b->receive_kind && a->tracing==b->tracing;
}

static bool neo_prepared_restore(neo_jit *session,const neo_compile_key *key) {
    for (size_t i=0; i<NEO_PREPARED_BODIES; ++i) {
        const neo_prepared_body *body=session->prepared[i];
        if (!body || !neo_compile_key_equal(&body->key,key)) { continue; }

        memcpy(session->code,body->code,body->length);
        memcpy(session->records,body->records,sizeof(body->records));
        memcpy(session->trace,body->trace,body->trace_count*sizeof(*body->trace));
        session->length=body->length;
        session->record_count=body->record_count;
        session->trace_count=body->trace_count;
        session->persistent_records=body->persistent_records;
        session->activation_words=body->activation_words;
        session->activation_depth=body->activation_depth;
        session->records_locked=true;
        session->code_failed=false;
        session->prepared_key=*key;
        session->prepared_valid=true;
        return true;
    }
    return false;
}

static void neo_prepared_remember(neo_jit *session,const neo_compile_key *key) {
    /* Cache allocation is optional. Failure only loses reuse; the successfully
       prepared active body remains usable. FIFO replacement bounds retention
       without adding access counters or another allocation failure path. */
    neo_prepared_body *body=neo_jit_malloc(session,sizeof(*body)+session->length);
    if (!body) { return; }
    body->key=*key;
    body->length=session->length;
    body->record_count=session->record_count;
    body->trace_count=session->trace_count;
    body->persistent_records=session->persistent_records;
    body->activation_words=session->activation_words;
    body->activation_depth=session->activation_depth;
    memcpy(body->records,session->records,sizeof(body->records));
    memcpy(body->trace,session->trace,body->trace_count*sizeof(*body->trace));
    memcpy(body->code,session->code,body->length);

    size_t index=session->prepared_next;
    neo_jit_free(session->prepared[index]);
    session->prepared[index]=body;
    session->prepared_next=(index+1u)%NEO_PREPARED_BODIES;
}

/* Source spellings have a distinct budget from live values. Allocate before
   replacing an owning pointer so denial leaves both spelling and charge intact. */
static bool neo_cell_set_atom(neo_jit *session,neo_cell *cell,const char *text,size_t length) {
    if (length>=NEO_VALUE_CAPACITY) { session->parse_failure="source atom exceeds size limit"; return false; }
    size_t previous=cell->atom!=neo_empty_atom ? strlen(cell->atom)+1u : 0;
    size_t retained=session->source_atom_bytes-previous;
    if (retained>session->source_atom_limit || length+1u>session->source_atom_limit-retained) {
        session->parse_failure="source atom memory limit exceeded";
        return false;
    }
    char *copy=neo_jit_malloc(session,length+1u);
    if (!copy) { session->parse_failure=neo_memory_failure(session); return false; }
    memcpy(copy,text,length);
    copy[length]=0;
    if (cell->atom!=neo_empty_atom) { neo_jit_free(cell->atom); }
    cell->atom=copy;
    session->source_atom_bytes=retained+length+1u;
    return true;
}

/* Only rich slots own value buffers. Ordinary graph cells and integer slots
   reserve no rich payload. Values retain the public serialized size limit;
   this is sparse live storage, not yet an arbitrary-size value heap. */
static const char *neo_live_text(const neo_jit *session,size_t slot) {
    return session->text_slots[slot] ? session->text_slots[slot] : "";
}

/* Owned values are their serialized spelling plus a terminating byte. Never
   resize a live allocation in place: a failed replacement preserves the old
   value and accounting. Native staging records remain separately bounded. */
static const char *neo_store_owned_value(neo_jit *session,size_t slot,const char *value) {
    size_t bytes=strlen(value)+1u;
    size_t previous=session->text_slots[slot] ? strlen(session->text_slots[slot])+1u : 0;
    size_t retained=session->live_value_bytes-previous;
    if (retained>session->live_value_limit || bytes>session->live_value_limit-retained) {
        return "live value memory limit exceeded";
    }
    char *copy=neo_jit_malloc(session,bytes);
    if (!copy) { return neo_memory_failure(session); }
    memcpy(copy,value,bytes);
    neo_jit_free(session->text_slots[slot]);
    session->text_slots[slot]=copy;
    session->live_value_bytes=retained+bytes;
    return NULL;
}

static neo_jit *neo_session_create(neo_memory_budget *budget) {
    bool fresh=!budget;
    if (fresh) {
        budget=neo_platform_calloc(1,sizeof(*budget));
        if (!budget) { return NULL; }
        budget->used=sizeof(*budget);
        budget->peak=budget->used;
        budget->limit=NEO_MEMORY_DEFAULT;
    }
    neo_jit *session=neo_memory_malloc(budget,sizeof(neo_jit));
    if (session) {
        memset(session,0,sizeof(*session));
        session->memory=budget;
        session->live_value_limit=NEO_CELLS*NEO_VALUE_CAPACITY;
        session->source_atom_limit=NEO_CELLS*NEO_VALUE_CAPACITY;
        for (size_t id=0; id<NEO_CELLS; ++id) { session->cells[id].atom=neo_empty_atom; }
    }
    else if (fresh) { neo_platform_free(budget); }
    return session;
}

static void neo_session_release(neo_jit *session) {
    if (!session) { return; }
    neo_prepared_clear(session);
    for (size_t slot=0; slot<NEO_CELLS; ++slot) {
        neo_jit_free(session->text_slots[slot]);
        if (session->cells[slot].atom!=neo_empty_atom) { neo_jit_free(session->cells[slot].atom); }
    }
    neo_jit_free(session);
}

/* Copy values independently. Service callbacks and contexts remain borrowed;
   duplicating state never grants additional authority over external resources.
   Clear copied pointers before allocation so partial failure cannot free the
   original session's buffers. */
static neo_jit *neo_session_duplicate(const neo_jit *source) {
    neo_jit *copy=neo_jit_malloc(source,sizeof(*copy));
    if (!copy) { return NULL; }
    *copy=*source;
    memset(copy->text_slots,0,sizeof(copy->text_slots));
    copy->source_atom_bytes=0;
    copy->parse_failure=NULL;
    /* Trace names and compiler metadata can refer to source spellings. A
       duplicated graph must prepare its own code before it can execute. */
    copy->prepared_valid=false;
    copy->executing=false;
    memset(copy->prepared,0,sizeof(copy->prepared));
    copy->prepared_next=0;
    for (size_t id=0; id<NEO_CELLS; ++id) { copy->cells[id].atom=neo_empty_atom; }

    for (size_t id=0; id<NEO_CELLS; ++id) {
        if (!source->cells[id].atom[0]) { continue; }
        if (!neo_cell_set_atom(copy,&copy->cells[id],source->cells[id].atom,strlen(source->cells[id].atom))) {
            neo_session_release(copy);
            return NULL;
        }
    }

    for (size_t slot=0; slot<NEO_CELLS; ++slot) {
        if (!source->text_slots[slot]) { continue; }
        copy->text_slots[slot]=neo_jit_malloc(source,strlen(source->text_slots[slot])+1u);
        if (!copy->text_slots[slot]) {
            neo_session_release(copy);
            return NULL;
        }
        strcpy(copy->text_slots[slot],source->text_slots[slot]);
    }
    return copy;
}

/* Adopt a validated replacement while preserving the public session address.
   Free old values, move replacement ownership, then free only its container. */
static void neo_session_adopt(neo_jit *target,neo_jit *source) {
    bool executing=target->executing;
    neo_prepared_clear(target);
    for (size_t slot=0; slot<NEO_CELLS; ++slot) {
        neo_jit_free(target->text_slots[slot]);
        if (target->cells[slot].atom!=neo_empty_atom) { neo_jit_free(target->cells[slot].atom); }
    }
    *target=*source;
    target->executing=executing;
    neo_jit_free(source);
}

static void neo_skip(neo_jit *jit) {
    for (;;) {
        char c=*jit->cursor;
        if (c && strchr(" \r\n\t",c)) { ++jit->cursor; }
        else if (c=='/' && jit->cursor[1]=='/') {
            while (*jit->cursor && *jit->cursor!='\n') { ++jit->cursor; }
        } else { return; }
    }
}

static size_t neo_parse(neo_jit *jit, unsigned depth) {
    neo_skip(jit);
    if (depth>=NEO_DEPTH || jit->count+1>=NEO_CELLS || !*jit->cursor || *jit->cursor==')') {
        return 0;
    }
    size_t id=++jit->count;
    neo_cell *cell=&jit->cells[id];
    if (*jit->cursor=='(') {
        ++jit->cursor;
        neo_skip(jit);
        size_t *link=&cell->child;
        while (*jit->cursor!=')') {
            *link=neo_parse(jit,depth+1);
            if (!*link) { return 0; }
            link=&jit->cells[*link].next;
            neo_skip(jit);
        }
        ++jit->cursor;
        return cell->child ? id : 0;
    }
    if (*jit->cursor=='"' || *jit->cursor=='[' ||
        (jit->cursor[0]=='~' && jit->cursor[1]=='[')) {
        const char *start=jit->cursor;
        size_t bytes;
        bool valid=*start=='~' ? neo_f64_vector_literal(&jit->cursor,&bytes,NULL) :
            *start=='[' ? neo_vector_literal(&jit->cursor,&bytes,NULL) :
            neo_text_literal(&jit->cursor,&bytes);
        if (!valid) { return 0; }
        size_t length=(size_t)(jit->cursor-start);
        if (length>=NEO_VALUE_CAPACITY) { return 0; }
        if (!neo_cell_set_atom(jit,cell,start,length)) { return 0; }
        return id;
    }
    size_t limit=*jit->cursor=='#' ? NEO_VALUE_CAPACITY : 64u;
    const char *start=jit->cursor;
    size_t length=0;
    while (*jit->cursor && !strchr("() \r\n\t",*jit->cursor)) {
        unsigned char c=(unsigned char)*jit->cursor++;
        if (length>=limit-1 || c<33 || c>126 || c=='"') { return 0; }
        ++length;
    }
    if (!neo_cell_set_atom(jit,cell,start,length)) { return 0; }
    if (cell->atom[0]=='#') {
        const char *end=cell->atom;
        size_t bytes;
        if (!neo_bytes_literal(&end,&bytes) || *end) { return 0; }
    }
    if (cell->atom[0]=='~') {
        const char *end=cell->atom;
        double value;
        if (!neo_f64_literal(&end,&value) || *end) { return 0; }
    }
    return id;
}

static bool neo_is(const neo_jit *jit, size_t id, const char *atom) {
    return id && jit->cells[id].atom[0] && !strcmp(jit->cells[id].atom,atom);
}

static bool neo_name(const neo_cell *cell) {
    return cell->atom[0] && strlen(cell->atom)<64 && !strchr("\"#[~",cell->atom[0]);
}

static const char *neo_slot_literal(const neo_jit *jit, size_t slot) {
    size_t tag=jit->cells[slot].child;
    size_t label=jit->cells[tag].next;
    const char *value=jit->cells[jit->cells[label].next].atom;
    return *value && strchr("\"#[@~",*value) ? value : NULL;
}

static size_t neo_object(const neo_jit *jit, const char *name) {
    for (size_t id=jit->objects; id; id=jit->cells[id].next) {
        size_t tag=jit->cells[id].child;
        if (neo_is(jit,tag,"object") && neo_is(jit,jit->cells[tag].next,name)) { return id; }
    }
    return 0;
}

static size_t neo_member(const neo_jit *jit, size_t object, const char *kind, const char *name) {
    size_t tag=jit->cells[object].child;
    size_t identity=jit->cells[tag].next;
    for (size_t id=jit->cells[identity].next; id; id=jit->cells[id].next) {
        tag=jit->cells[id].child;
        size_t label=jit->cells[tag].next;
        if (neo_is(jit,tag,kind) && neo_is(jit,label,name)) { return id; }
    }
    return 0;
}

static const char *neo_package(const neo_jit *jit, size_t object) {
    size_t label=jit->cells[jit->cells[object].child].next;
    for (size_t item=jit->cells[label].next; item; item=jit->cells[item].next) {
        size_t tag=jit->cells[item].child;
        if (neo_is(jit,tag,"package")) { return jit->cells[jit->cells[tag].next].atom; }
    }
    return "root";
}

static bool neo_same_package(const neo_jit *jit, size_t first, size_t second) {
    return !strcmp(neo_package(jit,first),neo_package(jit,second));
}

static size_t neo_parent(const neo_jit *jit, size_t object) {
    size_t tag=jit->cells[object].child, name=jit->cells[tag].next;
    for (size_t item=jit->cells[name].next; item; item=jit->cells[item].next) {
        tag=jit->cells[item].child;
        if (neo_is(jit,tag,"delegate")) {
            const char *target=jit->cells[jit->cells[tag].next].atom;
            return *target=='@' ? neo_object(jit,target+1) : 0;
        }
    }
    return 0;
}

static size_t neo_behavior(const neo_jit *jit, size_t object, const char *kind, const char *name, size_t *owner) {
    for (size_t depth=0; object && depth<NEO_CELLS; ++depth) {
        size_t member=neo_member(jit,object,kind,name);
        if (member) {
            if (owner) { *owner=object; }
            return member;
        }
        object=neo_parent(jit,object);
    }
    return 0;
}

static size_t neo_receiver(const neo_jit *jit, size_t target, size_t self) {
    const char *name=jit->cells[target].atom;
    if (!strcmp(name,"self")) { return self; }
    return *name=='@' ? neo_object(jit,name+1) : 0;
}

static bool neo_import_binding(const neo_jit *jit, size_t object, size_t import,
                                neo_import_grant *binding) {
    size_t tag=jit->cells[import].child, alias=jit->cells[tag].next;
    size_t target=jit->cells[alias].next, selector=jit->cells[target].next;
    size_t receiver=neo_receiver(jit,target,0);
    if (!receiver || !selector) { return false; }
    *binding=(neo_import_grant){0};
    strcpy(binding->receiver,jit->cells[jit->cells[jit->cells[object].child].next].atom);
    strcpy(binding->alias,jit->cells[alias].atom);
    strcpy(binding->target,jit->cells[target].atom+1);
    strcpy(binding->selector,jit->cells[selector].atom);
    strcpy(binding->caller_package,neo_package(jit,object));
    strcpy(binding->target_package,neo_package(jit,receiver));
    binding->active=true;
    return true;
}

static bool neo_import_authorized(const neo_jit *jit, const neo_import_grant *binding) {
    for (size_t i=0; i<NEO_IMPORT_GRANTS; ++i) {
        const neo_import_grant *grant=&jit->imports[i];
        if (grant->active && !strcmp(grant->receiver,binding->receiver) &&
            !strcmp(grant->alias,binding->alias) && !strcmp(grant->target,binding->target) &&
            !strcmp(grant->selector,binding->selector) &&
            !strcmp(grant->caller_package,binding->caller_package) &&
            !strcmp(grant->target_package,binding->target_package)) { return true; }
    }
    return false;
}

/* The final form is the body. All preceding forms are positional names. */
static size_t neo_signature(const neo_jit *jit, size_t first, size_t *count) {
    *count=0;
    size_t id=first;
    for (; jit->cells[id].next; id=jit->cells[id].next) {
        const char *name=jit->cells[id].atom;
        if (!neo_name(&jit->cells[id]) || ++*count>NEO_MAX_ARGUMENTS) { return 0; }
        for (size_t prior=first; prior!=id; prior=jit->cells[prior].next) {
            if (neo_is(jit,prior,name)) { return 0; }
        }
    }
    return id;
}
static char neo_contract_kind(const char *name) {
    const char *names[]={"integer","text","bytes","vector","ref","f64","f64-vector","any"};
    const char kinds[]={'i','"','#','[','@','f','d','*'};
    for (size_t i=0;i<sizeof(kinds);++i) { if (!strcmp(name,names[i])) { return kinds[i]; } }
    return 0;
}

/* Contracts name a local operation by role and selector. They are ordinary
   graph metadata; an editor need not execute or enforce them to inspect them.
   Invocation checks use the contract belonging to the resolved definition. */
static size_t neo_contract_inputs(const neo_jit *jit,size_t owner,size_t member,char *result) {
    size_t method_tag=jit->cells[member].child,method_name=jit->cells[method_tag].next;
    size_t name=jit->cells[jit->cells[owner].child].next;
    *result='*';
    for (size_t item=jit->cells[name].next;item;item=jit->cells[item].next) {
        size_t tag=jit->cells[item].child,role=jit->cells[tag].next,target=jit->cells[role].next;
        if (!neo_is(jit,tag,"contract") || !neo_is(jit,role,jit->cells[method_tag].atom) ||
            !neo_is(jit,target,jit->cells[method_name].atom)) { continue; }
        size_t first=jit->cells[target].next,arrow=first;
        while (arrow && !neo_is(jit,arrow,"->")) { arrow=jit->cells[arrow].next; }
        *result=neo_contract_kind(jit->cells[jit->cells[arrow].next].atom);
        return first;
    }
    return 0;
}

static char neo_result_kind(unsigned kind) {
    const char kinds[]={'i','"','#','[','@','f',0,'d'};
    return kind<sizeof(kinds) ? kinds[kind] : 0;
}

static bool neo_contract_accepts(const neo_jit *jit,size_t declaration,char actual) {
    char expected=neo_contract_kind(jit->cells[declaration].atom);
    return !declaration || expected=='*' || expected==(actual ? actual : 'i');
}

static char neo_explicit_return_kind(const neo_jit *jit,size_t op) {
    if (neo_is(jit,op,"return")) { return 'i'; }
    if (neo_is(jit,op,"return-text")) { return '"'; }
    if (neo_is(jit,op,"return-bytes")) { return '#'; }
    if (neo_is(jit,op,"return-vector")) { return '['; }
    if (neo_is(jit,op,"return-ref")) { return '@'; }
    if (neo_is(jit,op,"return-f64")) { return 'f'; }
    if (neo_is(jit,op,"return-f64-vector")) { return 'd'; }
    return 0;
}

static bool neo_contract_return_tags(const neo_jit *jit,size_t form,char expected) {
    size_t op=jit->cells[form].child;
    if (!op) { return true; }
    char kind=neo_explicit_return_kind(jit,op);
    if (kind && kind!=expected) { return false; }
    for (size_t child=jit->cells[op].next;child;child=jit->cells[child].next) {
        if (!neo_contract_return_tags(jit,child,expected)) { return false; }
    }
    return true;
}

/* Rich contracts require an explicit matching return on every normal tail
   path. Failure and nontermination remain possible; this is not a totality
   proof. The walk sees argument expressions, never a called method's body. */
static bool neo_contract_tail(const neo_jit *jit,size_t form,char expected) {
    size_t op=jit->cells[form].child,a=jit->cells[op].next,b=jit->cells[a].next;
    if (neo_explicit_return_kind(jit,op)==expected) { return true; }
    if (neo_is(jit,op,"if")) {
        size_t alternative=jit->cells[b].next;
        return alternative && neo_contract_tail(jit,b,expected) && neo_contract_tail(jit,alternative,expected);
    }
    if (neo_is(jit,op,"require")) { return neo_contract_tail(jit,b,expected); }
    if (neo_is(jit,op,"let")) { return neo_contract_tail(jit,jit->cells[b].next,expected); }
    if (neo_is(jit,op,"do")) {
        if (!a) { return false; }
        while (jit->cells[a].next) { a=jit->cells[a].next; }
        return neo_contract_tail(jit,a,expected);
    }
    return false;
}

static bool neo_validate(const neo_jit *jit) {
    if (!jit->objects) { return false; }
    for (size_t id=jit->objects; id; id=jit->cells[id].next) {
        size_t tag=jit->cells[id].child, name=jit->cells[tag].next;
        if (!neo_name(&jit->cells[name]) || neo_object(jit,jit->cells[name].atom)!=id) {
            return false;
        }
        bool delegated=false;
        bool packaged=false;
        for (size_t item=jit->cells[name].next; item; item=jit->cells[item].next) {
            tag=jit->cells[item].child;
            size_t label=jit->cells[tag].next, value=jit->cells[label].next;
            if (neo_is(jit,tag,"contract")) {
                if ((!neo_is(jit,label,"handler") && !neo_is(jit,label,"knight")) || !neo_name(&jit->cells[value])) {
                    return false;
                }
                size_t method=neo_member(jit,id,jit->cells[label].atom,jit->cells[value].atom),count=0;
                if (!method) { return false; }
                size_t method_name=jit->cells[jit->cells[method].child].next;
                size_t body=neo_signature(jit,jit->cells[method_name].next,&count);
                if (!body) { return false; }
                size_t input=jit->cells[value].next;
                for (size_t i=0;i<count;++i) {
                    if (!input || jit->cells[input].child || !neo_contract_kind(jit->cells[input].atom)) { return false; }
                    input=jit->cells[input].next;
                }
                size_t output=jit->cells[input].next;
                if (!neo_is(jit,input,"->") || !output || jit->cells[output].child ||
                    !neo_contract_kind(jit->cells[output].atom) || jit->cells[output].next) { return false; }
                char result=neo_contract_kind(jit->cells[output].atom);
                if (result!='*' && (!neo_contract_return_tags(jit,body,result) ||
                    (result!='i' && !neo_contract_tail(jit,body,result)))) { return false; }
                for (size_t prior=jit->cells[name].next;prior!=item;prior=jit->cells[prior].next) {
                    size_t head=jit->cells[prior].child,role=jit->cells[head].next,target=jit->cells[role].next;
                    if (neo_is(jit,head,"contract") && neo_is(jit,role,jit->cells[label].atom) &&
                        neo_is(jit,target,jit->cells[value].atom)) { return false; }
                }
                continue;
            }
            if (neo_is(jit,tag,"package")) {
                if (packaged || !neo_name(&jit->cells[label]) || value) { return false; }
                packaged=true;
                continue;
            }
            if (neo_is(jit,tag,"export")) {
                if (!neo_name(&jit->cells[label]) || value ||
                    neo_member(jit,id,"export",jit->cells[label].atom)!=item ||
                    !neo_behavior(jit,id,"handler",jit->cells[label].atom,NULL)) { return false; }
                continue;
            }
            if (neo_is(jit,tag,"import")) {
                size_t selector=jit->cells[value].next;
                size_t target=neo_receiver(jit,value,0);
                if (!neo_name(&jit->cells[label]) || !target || !neo_name(&jit->cells[selector]) ||
                    jit->cells[selector].next ||
                    neo_member(jit,id,"import",jit->cells[label].atom)!=item ||
                    !neo_member(jit,target,"export",jit->cells[selector].atom)) { return false; }
                continue;
            }
            if (neo_is(jit,tag,"delegate")) {
                size_t target=neo_receiver(jit,label,0);
                if (delegated || value || !target || !neo_same_package(jit,id,target)) { return false; }
                delegated=true;
                continue;
            }
            if (!neo_name(&jit->cells[label]) ||
                neo_member(jit,id,jit->cells[tag].atom,jit->cells[label].atom)!=item || !value) {
                return false;
            }
            if (neo_is(jit,tag,"link")) {
                const char *reference=jit->cells[value].atom;
                size_t target=*reference=='@' ? neo_object(jit,reference+1) : 0;
                if (!target || !neo_same_package(jit,id,target)) { return false; }
            } else if (neo_is(jit,tag,"handler") || neo_is(jit,tag,"knight")) {
                size_t count;
                value=neo_signature(jit,value,&count);
            } else if (!neo_is(jit,tag,"slot")) { return false; }
            if (!value || jit->cells[value].next) { return false; }
        }
        size_t slow=id, fast=id;
        do {
            slow=neo_parent(jit,slow);
            fast=neo_parent(jit,neo_parent(jit,fast));
            if (slow && slow==fast) { return false; }
        } while (slow && fast);
    }
    return true;
}

static neo_machine_code neo_code(neo_jit *jit) {
    return (neo_machine_code){jit->code,sizeof(jit->code),jit->length,jit->branch,jit->address};
}
static bool neo_instruction(neo_jit *jit, neo_machine_operation operation, const uint64_t *args, size_t count) {
    if (jit->code_failed) { return false; }
    neo_machine_code code=neo_code(jit);
    if (!neo_machine_emit(&code,operation,args,count)) { return false; }
    jit->length=code.length; jit->branch=code.branch; jit->address=code.address; return true;
}
#define NEO_MACHINE(jit, operation, ...) neo_instruction(jit,NEO_MACHINE_##operation, \
    (const uint64_t[]){0,__VA_ARGS__}+1,sizeof((const uint64_t[]){0,__VA_ARGS__})/sizeof(uint64_t)-1)
#define NEO_MACHINE0(jit, operation) neo_instruction(jit,NEO_MACHINE_##operation,NULL,0)
static bool neo_emit(neo_jit *jit, const unsigned char *bytes, size_t count) {
    neo_machine_code code=neo_code(jit);
    if (!neo_machine_data(&code,bytes,count)) { return false; }
    jit->length=code.length; return true;
}
static bool neo_u32(neo_jit *jit, uint32_t value) {
    neo_machine_code code=neo_code(jit);
    if (!neo_machine_word(&code,value)) { return false; }
    jit->length=code.length; return true;
}
static void neo_patch_branch(neo_jit *jit, size_t offset, size_t target) {
    neo_machine_code code=neo_code(jit);
    if (!neo_machine_patch(&code,offset,target)) { jit->code_failed=true; }
}

static const char *neo_integer(const char *text, int32_t *result) {
    bool negative=*text=='-';
    if (negative) { ++text; }
    if (!*text) { return "expected a signed 32-bit integer"; }
    int64_t value=0;
    for (; *text; ++text) {
        if (*text<'0' || *text>'9') { return "expected a signed 32-bit integer"; }
        value=value*10+(*text-'0');
        if (value>(int64_t)INT32_MAX+negative) { return "integer overflow"; }
    }
    *result=(int32_t)(negative ? -value : value);
    return NULL;
}

typedef struct neo_binding {
    const char *name;
    uint32_t offset;
    const struct neo_binding *outer;
    size_t literal;
    uint32_t text_offset;
    char record_kind;
} neo_binding;

static const neo_binding *neo_find_binding(const neo_binding *binding, const char *name) {
    for (; binding; binding=binding->outer) {
        if (!strcmp(name,binding->name)) { return binding; }
    }
    return NULL;
}

static size_t neo_bound_literal(const neo_jit *jit, size_t form, const neo_binding *scope) {
    const char *atom=jit->cells[form].atom;
    if (*atom && strchr("\"#[@~",*atom)) { return form; }
    const neo_binding *binding=neo_find_binding(scope,atom);
    return binding ? binding->literal : 0;
}

static size_t neo_bound_receiver(const neo_jit *jit, size_t form,
                                 const neo_binding *scope, size_t self) {
    const char *atom=jit->cells[form].atom;
        if (*atom=='@') {
        size_t target=neo_object(jit,atom+1);
        return target && neo_same_package(jit,jit->scope_object,target) ? target : 0;
    }
    if (!strcmp(atom,"self")) { return self; }
    const neo_binding *binding=neo_find_binding(scope,atom);
    if (!binding) { return 0; }
    const char *literal=jit->cells[binding->literal].atom;
        size_t target=*literal=='@' ? neo_object(jit,literal+1) : 0;
    return target && neo_same_package(jit,jit->scope_object,target) ? target : 0;
}

static size_t neo_argument_literal(const neo_jit *jit, size_t form,
                                   const neo_binding *scope, size_t self) {
    size_t literal=neo_bound_literal(jit,form,scope);
    size_t op=jit->cells[form].child;
    if (!self || !neo_is(jit,op,"link-ref")) { return literal; }
    size_t target=jit->cells[op].next, name=jit->cells[target].next;
    size_t owner=neo_bound_receiver(jit,target,scope,self);
    if (!owner || !neo_name(&jit->cells[name]) || jit->cells[name].next) { return 0; }
    size_t link=neo_member(jit,owner,"link",jit->cells[name].atom);
    size_t label=jit->cells[jit->cells[link].child].next;
    return jit->cells[label].next;
}

enum { NEO_TEXT_TOKEN_OFFSET=8+NEO_VALUE_CAPACITY,
       NEO_TEXT_RESULT=NEO_CELLS+NEO_DEPTH*NEO_MAX_ARGUMENTS,
       NEO_IO_TEXT=NEO_TEXT_RESULT+1+NEO_DEPTH,
       NEO_ARG_TEXT=NEO_IO_TEXT+NEO_DEFERRED_LIMIT,
       NEO_RECURSION_SLOT=NEO_VALUE_RECORDS-1,
       NEO_RECURSION_LIMIT=256 };
_Static_assert(NEO_TEXT_WORDS*4>=NEO_TEXT_TOKEN_OFFSET+NEO_VALUE_CAPACITY,
               "text staging record must hold the serialized atom");
_Static_assert(NEO_TEXT_WORDS*4%16==0, "text copy uses whole 16-byte chunks");
_Static_assert(NEO_VALUE_CAPACITY>=NEO_VECTOR_LIMIT*8, "decoded record must hold binary64 vectors");

static uint32_t neo_text_record(neo_jit *jit,size_t slot) {
    if (slot>=NEO_VALUE_RECORDS || (!jit->records[slot] && jit->records_locked)) { jit->code_failed=true; return 0; }
    if (!jit->records[slot]) {
        if (slot>=NEO_IO_TEXT && slot<NEO_ARG_TEXT) {
            if (jit->record_count>NEO_VALUE_RECORDS-NEO_DEFERRED_LIMIT) { jit->code_failed=true; return 0; }
            for (size_t i=NEO_IO_TEXT;i<NEO_ARG_TEXT;++i) { jit->records[i]=(uint16_t)++jit->record_count; }
        } else { jit->records[slot]=(uint16_t)++jit->record_count; }
    }
    return (uint32_t)(NEO_TEXT_BASE+((size_t)jit->records[slot]-1u)*NEO_TEXT_WORDS)*4u;
}

static uint32_t neo_text_location(neo_jit *jit, size_t form,
                                  const neo_binding *scope, size_t self, char kind) {
    const neo_binding *binding=neo_find_binding(scope,jit->cells[form].atom);
    if (binding && binding->text_offset && binding->record_kind==kind) { return binding->text_offset; }
    size_t op=jit->cells[form].child;
    if (!self || !neo_is(jit,op,"get")) { return 0; }
    size_t target=jit->cells[op].next, label=jit->cells[target].next;
    if (!neo_name(&jit->cells[label]) || jit->cells[label].next) { return 0; }
    size_t object=neo_bound_receiver(jit,target,scope,self);
    size_t slot=neo_member(jit,object,"slot",jit->cells[label].atom);
    const char *literal=neo_slot_literal(jit,slot);
    if (kind=='f' && literal && literal[0]=='~' && literal[1]=='[') { return 0; }
    if (kind=='d') { return literal && literal[0]=='~' && literal[1]=='[' ? neo_text_record(jit,slot) : 0; }
    char slot_kind=kind=='f' ? '~' : kind;
    return literal && *literal==slot_kind ? neo_text_record(jit,slot) : 0;
}

static bool neo_emit_text_copy(neo_jit *jit, uint32_t destination, uint32_t source) {
    return NEO_MACHINE(jit,COPY,source,destination,NEO_TEXT_WORDS*4u);
}
static const char *neo_emit_byte_literal(neo_jit *jit, uint32_t offset, const char *literal) {
    bool binary=*literal=='#'; const char *end=literal; size_t length=0;
    if (!neo_sequence_literal(&end,&length,binary) || *end || strlen(literal)>=NEO_VALUE_CAPACITY) { return "expected bounded text or bytes"; }
    if (!NEO_MACHINE(jit,STORE_WORD,offset+4u,(uint32_t)length)) {
        return "code limit exceeded";
    }
    const char *decoded=literal+1;
    for (uint32_t i=0; i<length; ++i) {
        if (!NEO_MACHINE(jit,STORE_BYTE,offset+8u+i,neo_sequence_byte(&decoded,binary))) { return "code limit exceeded"; }
    }
    for (uint32_t i=0; i<=strlen(literal); ++i) {
        if (!NEO_MACHINE(jit,STORE_BYTE,offset+NEO_TEXT_TOKEN_OFFSET+i,(unsigned char)literal[i])) { return "code limit exceeded"; }
    }
    return NULL;
}
static void neo_finish_returns(neo_jit *jit, size_t first) {
    while (jit->return_count>first) {
        neo_patch_branch(jit,jit->returns[--jit->return_count],jit->length);
    }
}
static const char *neo_object_name(const neo_jit *jit, size_t object) {
    return object ? jit->cells[jit->cells[jit->cells[object].child].next].atom : NULL;
}

static bool neo_mark_trace(neo_jit *jit, neo_trace_kind kind, size_t sender,
                           size_t receiver, size_t owner, const char *name) {
    if (!jit->tracing) { return true; }
    if (jit->trace_count==NEO_TRACE_LIMIT) { return false; }
    uint32_t site=(uint32_t)jit->trace_count+1u;
    jit->trace[jit->trace_count++]=(neo_trace_event){
        kind,neo_object_name(jit,sender),neo_object_name(jit,receiver),name,
        neo_object_name(jit,owner),0,false
    };
    /* Index the bounded event stream while preserving the expression value. */
    if (!NEO_MACHINE(jit,INDEX_LOAD,NEO_TRACE_COUNT*4u) ||
        !NEO_MACHINE(jit,INDEX_LIMIT,NEO_TRACE_LIMIT) ||
        !NEO_MACHINE0(jit,BRANCH_AT_LEAST)) { return false; }
    size_t full=jit->branch;
    if (!NEO_MACHINE(jit,INDEX_STORE_WORD,NEO_TRACE_BASE*4u,site)) { return false; }
    if (kind==NEO_TRACE_WRITE &&
        (!NEO_MACHINE(jit,INDEX_STORE_VALUE,NEO_TRACE_BASE*4u+4u))) {
        return false;
    }
    if (!NEO_MACHINE(jit,INDEX_INCREMENT_STORE,NEO_TRACE_COUNT*4u)) { return false; }
    neo_patch_branch(jit,full,jit->length);
    return true;
}
static bool neo_deferred_store(neo_jit *jit, uint32_t word) {
    return NEO_MACHINE(jit,REQUEST_STORE,NEO_DEFERRED_BASE*4u,(NEO_DEFERRED_BASE+1u+word)*4u);
}

static bool neo_form_calls_knight(neo_jit *jit, size_t form, size_t target_member,
                                  size_t scope_object, size_t *visited, size_t *visited_count) {
    if (!form) { return false; }
    const neo_cell *cell=&jit->cells[form];
    if (!cell->child) { return false; }
    size_t op=cell->child;
    if (neo_is(jit,op,"call") || neo_is(jit,op,"call-text") || neo_is(jit,op,"call-bytes") ||
        neo_is(jit,op,"call-vector") || neo_is(jit,op,"call-f64") || neo_is(jit,op,"call-f64-vector")) {
        size_t a=jit->cells[op].next, b=jit->cells[a].next;
        size_t receiver=0;
        if (neo_is(jit,a,"self")) { receiver=scope_object; }
        else if (jit->cells[a].atom[0]=='@') { receiver=neo_object(jit,jit->cells[a].atom+1); }
        /* A reference parameter can close a cycle through another function
           object. Follow every package-local candidate for its selector during
           cycle discovery. Runtime dispatch still checks the actual identity;
           this conservative walk only decides whether native frames are needed. */
        if (neo_name(&jit->cells[b])) {
            for (size_t candidate=receiver ? receiver : jit->objects; candidate;
                 candidate=receiver ? 0 : jit->cells[candidate].next) {
                if (!receiver && !neo_same_package(jit,scope_object,candidate)) { continue; }
                size_t owner=0;
                size_t member=neo_behavior(jit,candidate,"knight",jit->cells[b].atom,&owner);
                if (member==target_member) { return true; }
                if (member) {
                    bool seen=false;
                    for (size_t i=0; i<*visited_count; ++i) {
                        if (visited[i]==member) { seen=true; break; }
                    }
                    if (!seen && *visited_count<NEO_DEPTH) {
                        visited[(*visited_count)++]=member;
                        size_t tag=jit->cells[member].child;
                        size_t label=jit->cells[tag].next, name=jit->cells[label].next, count=0;
                        size_t body=neo_signature(jit,name,&count);
                        if (neo_form_calls_knight(jit,body,target_member,candidate,visited,visited_count)) {
                            return true;
                        }
                    }
                }
            }
        }
    }
    for (size_t child=cell->child; child; child=jit->cells[child].next) {
        if (neo_form_calls_knight(jit,child,target_member,scope_object,visited,visited_count)) {
            return true;
        }
    }
    return false;
}

static bool neo_knight_is_recursive(neo_jit *jit, size_t member, size_t object) {
    size_t visited[NEO_DEPTH];
    size_t visited_count=1;
    visited[0]=member;
    size_t tag=jit->cells[member].child;
    size_t label=jit->cells[tag].next, name=jit->cells[label].next, count=0;
    size_t body=neo_signature(jit,name,&count);
    return neo_form_calls_knight(jit,body,member,object,visited,&visited_count);
}

static size_t neo_register_subroutine(neo_jit *jit, size_t member, size_t object, size_t owner,
                                      const char kinds[NEO_MAX_ARGUMENTS],unsigned result) {
    for (size_t i=0; i<jit->sub_count; ++i) {
        if (jit->sub_members[i]==member && jit->sub_objects[i]==object && jit->sub_results[i]==result &&
            !memcmp(jit->sub_kinds[i],kinds,NEO_MAX_ARGUMENTS)) { return i; }
    }
    if (jit->sub_count>=NEO_DEPTH) { return NEO_DEPTH; }
    size_t idx=jit->sub_count++;
    jit->sub_members[idx]=member;
    jit->sub_objects[idx]=object;
    jit->sub_owners[idx]=owner;
    jit->sub_offsets[idx]=0;
    memcpy(jit->sub_kinds[idx],kinds,NEO_MAX_ARGUMENTS);
    jit->sub_results[idx]=result;
    return idx;
}

static const char *neo_compile(neo_jit *jit, size_t form, const neo_binding *parameter,
                               size_t self, unsigned depth);

static unsigned char neo_f64_instruction(const neo_jit *jit, size_t op) {
    if (neo_is(jit,op,"f64-add")) { return NEO_FLOAT_ADD; }
    if (neo_is(jit,op,"f64-sub")) { return NEO_FLOAT_SUBTRACT; }
    if (neo_is(jit,op,"f64-mul")) { return NEO_FLOAT_MULTIPLY; }
    if (neo_is(jit,op,"f64-div")) { return NEO_FLOAT_DIVIDE; }
    return 0;
}

static const char *neo_compile_sequence_operation(neo_jit *,size_t,const neo_binding *,size_t,unsigned,uint32_t *);
static const char *neo_compile_sequence_update(neo_jit *,size_t,const neo_binding *,size_t,unsigned,char,uint32_t *);
static bool neo_text_compare(neo_jit *,uint32_t,uint32_t,bool,neo_machine_comparison);
static bool neo_text_guard(neo_jit *,bool,uint32_t);

static const char *neo_compile_sequence_source(neo_jit *jit, size_t form, const neo_binding *scope,
                                           size_t self, unsigned depth, char kind, uint32_t *offset);

static const char *neo_compile_f64(neo_jit *jit, size_t form, const neo_binding *scope,
                                   size_t self, unsigned depth) {
#ifdef NEO_INTEGER_PROFILE
    (void)jit; (void)form; (void)scope; (void)self; (void)depth;
    return "binary64 is unavailable in the initial standalone integer profile";
#else
    if (!form || depth>=NEO_DEPTH) { return "invalid binary64 expression"; }
    uint32_t offset;
    const char *failure=neo_compile_sequence_source(jit,form,scope,self,depth,'f',&offset);
    if (failure) { return failure; }
    if (offset) {
        return NEO_MACHINE(jit,LOAD_F64,offset+8u) ?
            NULL : "code limit exceeded";
    }
    size_t op=jit->cells[form].child;
    size_t first=jit->cells[op].next, second=jit->cells[first].next;
    const char *atom=jit->cells[neo_bound_literal(jit,form,scope)].atom;
    if (neo_is(jit,op,"f64-vector-at")) {
        uint32_t source=0;
        failure=neo_compile_sequence_source(jit,first,scope,self,depth,'d',&source);
        if (failure) { return failure; }
        if (source) {
            if (!second || jit->cells[second].next) { return "expected vector and integer index"; }
            if (depth+3>=NEO_DEPTH) { return "indexed read depth exceeded"; }

            /* Index expressions may send messages. Read the captured value,
               including its original length, rather than the changed slot. */
            uint32_t captured=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
            if (!neo_emit_text_copy(jit,captured,source)) { return "code limit exceeded"; }
            source=captured;
            failure=neo_compile(jit,second,scope,self,depth+2);
            if (failure) { return failure; }
            if (!NEO_MACHINE(jit,COMPARE_WORD,source+4u) ||
                !NEO_MACHINE0(jit,BRANCH_BELOW)) { return "code limit exceeded"; }
            size_t valid=jit->branch;
            if (!NEO_MACHINE(jit,FAIL,6,NEO_STACK)) { return "code limit exceeded"; }
            neo_patch_branch(jit,valid,jit->length);
            return NEO_MACHINE(jit,INDEXED_F64,source+8u) ?
                NULL : "code limit exceeded";
        }
        const char *literal=jit->cells[neo_bound_literal(jit,first,scope)].atom;
        double values[NEO_VECTOR_LIMIT];
        size_t count;
        if (!second || jit->cells[second].next ||
            !neo_f64_vector_literal(&literal,&count,values) || *literal) {
            return "f64-vector-at expects a binary64 vector and integer index";
        }
        failure=neo_compile(jit,second,scope,self,depth+1);
        if (failure) { return failure; }
        if (!NEO_MACHINE(jit,TABLE_F64,(uint32_t)count,NEO_STACK)) { return "code limit exceeded"; }
        size_t done=jit->branch;
        neo_patch_branch(jit,jit->address,jit->length);
        for (size_t i=0; i<count; ++i) {
            uint64_t bits;
            memcpy(&bits,&values[i],sizeof(bits));
            if (!neo_u32(jit,(uint32_t)bits) || !neo_u32(jit,(uint32_t)(bits>>32))) {
                return "code limit exceeded";
            }
        }
        neo_patch_branch(jit,done,jit->length);
        return NULL;
    }
    if (*atom=='~' || neo_is(jit,op,"f64")) {
        double value;
        if (*atom=='~') {
            if (!neo_f64_literal(&atom,&value) || *atom) { return "invalid finite binary64 literal"; }
        } else {
            const char *literal=jit->cells[neo_bound_literal(jit,first,scope)].atom;
            if (*literal!='"' || second) { return "f64 expects a quoted decimal"; }
            const char *start=literal+1;
            char *end;
            value=strtod(start,&end);
            if (end==start || *end!='"' || end[1] ||
                strspn(start,"0123456789+-.eE")!=(size_t)(end-start) || !isfinite(value)) {
                return "invalid finite binary64 literal";
            }
        }
        uint64_t bits;
        _Static_assert(sizeof(bits)==sizeof(value),"binary64 host representation");
        memcpy(&bits,&value,sizeof(bits));
        return NEO_MACHINE(jit,CONSTANT_F64,bits) ?
            NULL : "code limit exceeded";
    }
    if (neo_is(jit,op,"int-to-f64")) {
        if (!first || second) { return "int-to-f64 expects one integer"; }
        failure=neo_compile(jit,first,scope,0,depth+1);
        if (failure) { return failure; }
        return NEO_MACHINE(jit,INT_TO_F64,) ? NULL : "code limit exceeded";
    }
    unsigned char instruction=neo_f64_instruction(jit,op);
    if (!instruction || !first || !second || jit->cells[second].next) {
        return "expected a binary64 operation with two operands";
    }
    failure=neo_compile_f64(jit,first,scope,self,depth+1);
    if (failure) { return failure; }
    uint32_t saved=depth*NEO_FRAME;
    if (!NEO_MACHINE(jit,STORE_F64_LOCAL,saved)) {
        return "code limit exceeded";
    }
    failure=neo_compile_f64(jit,second,scope,self,depth+1);
    if (failure) { return failure; }
    return NEO_MACHINE(jit,F64_LEFT,saved) && NEO_MACHINE(jit,F64_BINARY,instruction) &&
        NEO_MACHINE(jit,GUARD_F64,16,NEO_STACK) ?
        NULL : "code limit exceeded";
#endif
}

static const char *neo_compile_sequence_source(neo_jit *jit, size_t form, const neo_binding *scope,
                                           size_t self, unsigned depth, char kind, uint32_t *offset) {
    *offset=neo_text_location(jit,form,scope,self,kind);
    size_t op=jit->cells[form].child;
    if ((kind=='#' && neo_is(jit,op,"bytes-with")) ||
        (kind=='[' && neo_is(jit,op,"vector-with"))) {
        return neo_compile_sequence_update(jit,form,scope,self,depth,kind,offset);
    }
    if ((kind=='"' && (neo_is(jit,op,"text-concat") || neo_is(jit,op,"text-slice"))) ||
        (kind=='#' && (neo_is(jit,op,"bytes-concat") || neo_is(jit,op,"bytes-slice"))) ||
        (kind=='[' && (neo_is(jit,op,"vector-concat") || neo_is(jit,op,"vector-slice")))) {
        return neo_compile_sequence_operation(jit,form,scope,self,depth,offset);
    }
    if (kind=='"' && neo_is(jit,op,"argument")) {
        size_t index=jit->cells[op].next; int32_t number;
        if (!self || !index || jit->cells[index].next || neo_integer(jit->cells[index].atom,&number) ||
            number<0 || number>=NEO_PROGRAM_ARGUMENTS) { return "argument expects a literal index from 0 to 15 in a handler"; }
        size_t available=!strcmp(neo_package(jit,self),jit->argument_package) ? jit->argument_count : 0;
        if ((size_t)number>=available && !jit->checking) {
            if (!NEO_MACHINE(jit,FAIL,11,NEO_STACK)) { return "code limit exceeded"; }
        }
        *offset=neo_text_record(jit,NEO_ARG_TEXT+(size_t)number); return NULL;
    }

    if ((kind=='d' && neo_is(jit,op,"f64-vector")) || (kind=='[' && neo_is(jit,op,"vector")) ||
        (kind=='#' && neo_is(jit,op,"bytes"))) {
        if (depth+1>=NEO_DEPTH) { return "vector construction depth exceeded"; }
        *offset=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
        uint32_t count=0;
        for (size_t arg=jit->cells[op].next; arg; arg=jit->cells[arg].next) {
            uint32_t limit=kind=='#' ? (NEO_VALUE_CAPACITY-2u)/2u : NEO_VECTOR_LIMIT;
            if (count==limit) { return "collection element limit exceeded"; }
            const char *failure=kind=='d' ? neo_compile_f64(jit,arg,scope,self,depth+1) :
                neo_compile(jit,arg,scope,self,depth+1);
            if (failure) { return failure; }
            /* Capture each element before compiling the next operand. A later
               operand may send a message which changes the source slot. */
            if (kind=='#') {
                /* A byte constructor rejects out-of-range integers rather
                   than silently masking them. Capture before both guards. */
                uint32_t saved=depth*NEO_FRAME;
                if (!NEO_MACHINE(jit,STORE_LOCAL,saved) ||
                    !neo_text_compare(jit,saved,0,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,true,14) ||
                    !neo_text_compare(jit,saved,255,true,NEO_COMPARE_GREATER) || !neo_text_guard(jit,true,14) ||
                    !NEO_MACHINE(jit,CONSTANT,count) || !NEO_MACHINE(jit,STORE_LOCAL,saved+4u) ||
                    !NEO_MACHINE(jit,LOAD_LOCAL,saved) ||
                    !NEO_MACHINE(jit,STORE_BYTE_INDEXED,*offset+8u,saved+4u)) {
                    return "code limit exceeded";
                }
            } else if (!(kind=='d' ? NEO_MACHINE(jit,STORE_F64,*offset+8u+count*8u) :
                         NEO_MACHINE(jit,STORE_VALUE,*offset+8u+count*4u))) {
                return "code limit exceeded";
            }
            ++count;
        }
        return NEO_MACHINE(jit,STORE_WORD,*offset,kind=='d' ? 7u : kind=='#' ? 2u : 3u) &&
            NEO_MACHINE(jit,STORE_WORD,*offset+4u,count) && NEO_MACHINE(jit,STORE_BYTE,*offset+NEO_TEXT_TOKEN_OFFSET,0) ?
            NULL : "code limit exceeded";
    }
    const char *send=kind=='d' ? "send-f64-vector" : kind=='f' ? "send-f64" : kind=='@' ? "send-ref" :
        kind=='[' ? "send-vector" : kind=='#' ? "send-bytes" : "send-text";
    if (!neo_is(jit,op,send) && !(kind=='"' && neo_is(jit,op,"call-text")) &&
        !(kind=='#' && neo_is(jit,op,"call-bytes")) && !(kind=='[' && neo_is(jit,op,"call-vector")) &&
        !(kind=='f' && neo_is(jit,op,"call-f64")) &&
        !(kind=='d' && neo_is(jit,op,"call-f64-vector"))) { return NULL; }
    *offset=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
    jit->requested_text=*offset;
    const char *failure=neo_compile(jit,form,scope,self,depth+1);
    jit->requested_text=0;
    return failure;
}
static bool neo_text_constant(neo_jit *jit,uint32_t local,uint32_t value) {
    return NEO_MACHINE(jit,CONSTANT,value) && NEO_MACHINE(jit,STORE_LOCAL,local);
}
static bool neo_text_increment(neo_jit *jit,uint32_t local) {
    return NEO_MACHINE(jit,CONSTANT,1) && NEO_MACHINE(jit,BINARY_LEFT,local) &&
        NEO_MACHINE0(jit,ADD) && NEO_MACHINE(jit,STORE_LOCAL,local);
}
static bool neo_text_compare(neo_jit *jit,uint32_t left,uint32_t right,bool constant,neo_machine_comparison comparison) {
    return (constant ? NEO_MACHINE(jit,CONSTANT,right) : NEO_MACHINE(jit,LOAD_LOCAL,right)) &&
        NEO_MACHINE(jit,BINARY_LEFT,left) && NEO_MACHINE(jit,COMPARE,comparison);
}
static bool neo_text_guard(neo_jit *jit,bool forbidden,uint32_t failure) {
    if (!(forbidden ? NEO_MACHINE0(jit,BRANCH_ZERO) : NEO_MACHINE0(jit,BRANCH_NONZERO))) { return false; }
    size_t valid=jit->branch;
    if (!NEO_MACHINE(jit,FAIL,failure,NEO_STACK)) { return false; }
    neo_patch_branch(jit,valid,jit->length); return !jit->code_failed;
}
static bool neo_text_token_byte(neo_jit *jit,uint32_t record,uint32_t cursor,uint32_t byte,int constant) {
    if (constant>=0 && !neo_text_constant(jit,byte,(uint32_t)constant)) { return false; }
    return neo_text_compare(jit,cursor,NEO_VALUE_CAPACITY-1,true,NEO_COMPARE_LESS) &&
        neo_text_guard(jit,false,12) && NEO_MACHINE(jit,LOAD_LOCAL,byte) &&
        NEO_MACHINE(jit,STORE_BYTE_INDEXED,record+NEO_TEXT_TOKEN_OFFSET,cursor) && neo_text_increment(jit,cursor);
}
static bool neo_text_append(neo_jit *jit,uint32_t record,uint32_t out,uint32_t cursor,uint32_t byte) {
    if (!neo_text_compare(jit,out,NEO_VALUE_CAPACITY,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,false,12) ||
        !NEO_MACHINE(jit,LOAD_LOCAL,byte) || !NEO_MACHINE(jit,STORE_BYTE_INDEXED,record+8u,out) ||
        !neo_text_increment(jit,out)) { return false; }
    static const unsigned char raw[]={'"','\\','\n','\r','\t'},escaped[]={'"','\\','n','r','t'};
    size_t ends[sizeof(raw)];
    for (size_t i=0;i<sizeof(raw);++i) {
        if (!neo_text_compare(jit,byte,raw[i],true,NEO_COMPARE_EQUAL) || !NEO_MACHINE0(jit,BRANCH_ZERO)) { return false; }
        size_t next=jit->branch;
        if (!neo_text_token_byte(jit,record,cursor,byte,'\\') || !neo_text_token_byte(jit,record,cursor,byte,escaped[i]) ||
            !NEO_MACHINE0(jit,JUMP)) { return false; }
        ends[i]=jit->branch; neo_patch_branch(jit,next,jit->length);
    }
    if (!neo_text_token_byte(jit,record,cursor,byte,-1)) { return false; }
    for (size_t i=0;i<sizeof(raw);++i) { neo_patch_branch(jit,ends[i],jit->length); }
    return !jit->code_failed;
}
static const char *neo_sequence_input(neo_jit *jit,size_t form,const neo_binding *scope,size_t self,unsigned depth,uint32_t target,char kind) {
    uint32_t source;
    const char *failure=neo_compile_sequence_source(jit,form,scope,self,depth,kind,&source);
    if (failure) { return failure; }
    if (source) { return neo_emit_text_copy(jit,target,source) ? NULL : "code limit exceeded"; }
    size_t literal=neo_argument_literal(jit,form,scope,self);
    if (kind=='@') {
        const char *name=jit->cells[literal].atom;
        size_t object=*name=='@' ? neo_object(jit,name+1) : 0;
        if (!object || !neo_same_package(jit,jit->scope_object,object)) { return "unavailable object reference"; }
        return NEO_MACHINE(jit,STORE_WORD,target+4u,(uint32_t)object) &&
            NEO_MACHINE(jit,STORE_BYTE,target+NEO_TEXT_TOKEN_OFFSET,0) ? NULL : "code limit exceeded";
    }
    if (kind=='d') {
        const char *token=jit->cells[literal].atom;
        size_t count;
        double values[NEO_VECTOR_LIMIT];
        if (!neo_f64_vector_literal(&token,&count,values) || *token) { return "expected a binary64 vector"; }
        for (size_t i=0; i<count; ++i) {
            uint64_t bits;
            memcpy(&bits,&values[i],sizeof(bits));
            if (!NEO_MACHINE(jit,STORE_WORD,target+8u+(uint32_t)i*8u,(uint32_t)bits) ||
                !NEO_MACHINE(jit,STORE_WORD,target+12u+(uint32_t)i*8u,(uint32_t)(bits>>32))) {
                return "code limit exceeded";
            }
        }
        return NEO_MACHINE(jit,STORE_WORD,target+4u,(uint32_t)count) &&
            NEO_MACHINE(jit,STORE_BYTE,target+NEO_TEXT_TOKEN_OFFSET,0) ? NULL : "code limit exceeded";
    }
    if (jit->cells[literal].atom[0]!=kind) { return kind=='#' ? "expected a byte value" : "expected a text value"; }
    if (kind=='[') {
        const char *token=jit->cells[literal].atom;
        size_t count;
        int32_t values[NEO_VECTOR_LIMIT];
        if (!neo_vector_literal(&token,&count,values) || *token) { return "expected an integer vector"; }

        for (size_t i=0; i<count; ++i) {
            if (!NEO_MACHINE(jit,STORE_WORD,target+8u+(uint32_t)i*4u,(uint32_t)values[i])) {
                return "code limit exceeded";
            }
        }

        return NEO_MACHINE(jit,STORE_WORD,target+4u,(uint32_t)count) &&
            NEO_MACHINE(jit,STORE_BYTE,target+NEO_TEXT_TOKEN_OFFSET,0) ? NULL : "code limit exceeded";
    }
    return neo_emit_byte_literal(jit,target,jit->cells[literal].atom);
}
/* An indexed update returns a fresh value record. No store below addresses the
   source slot: even a later operand which mutates that slot cannot alter the
   captured input. Bounds failures use the normal transactional send failure. */
static const char *neo_compile_sequence_update(neo_jit *jit,size_t form,
    const neo_binding *scope,size_t self,unsigned depth,char kind,uint32_t *offset) {
    if (depth+3>=NEO_DEPTH) { return "sequence update depth exceeded"; }

    size_t op=jit->cells[form].child;
    size_t source=jit->cells[op].next;
    size_t index=jit->cells[source].next;
    size_t value=jit->cells[index].next;
    if (!source || !index || !value || jit->cells[value].next) {
        return "sequence update expects source, index and value";
    }

    uint32_t target=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
    uint32_t saved_index=depth*NEO_FRAME;
    uint32_t saved_value=saved_index+4u;
    const char *failure=neo_sequence_input(jit,source,scope,self,depth+2,target,kind);
    if (failure) { return failure; }

    failure=neo_compile(jit,index,scope,self,depth+2);
    if (failure) { return failure; }
    if (!NEO_MACHINE(jit,STORE_LOCAL,saved_index) ||
        !neo_text_compare(jit,saved_index,0,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,true,13) ||
        !NEO_MACHINE(jit,LOAD_WORD,target+4u) || !NEO_MACHINE(jit,BINARY_LEFT,saved_index) ||
        !NEO_MACHINE(jit,COMPARE,NEO_COMPARE_LESS) || !neo_text_guard(jit,false,13)) {
        return "code limit exceeded";
    }

    failure=neo_compile(jit,value,scope,self,depth+2);
    if (failure) { return failure; }
    if (!NEO_MACHINE(jit,STORE_LOCAL,saved_value)) { return "code limit exceeded"; }

    if (kind=='#' &&
        (!neo_text_compare(jit,saved_value,0,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,true,14) ||
         !neo_text_compare(jit,saved_value,255,true,NEO_COMPARE_GREATER) || !neo_text_guard(jit,true,14))) {
        return "code limit exceeded";
    }

    /* Invalidate the copied spelling. Worker-boundary serialization rebuilds
       it from the updated raw payload after native execution succeeds. */
    if (!NEO_MACHINE(jit,LOAD_LOCAL,saved_value) ||
        !(kind=='#' ? NEO_MACHINE(jit,STORE_BYTE_INDEXED,target+8u,saved_index) :
                      NEO_MACHINE(jit,STORE_WORD_INDEXED,target+8u,saved_index)) ||
        !NEO_MACHINE(jit,STORE_WORD,target,kind=='#' ? 2u : 3u) ||
        !NEO_MACHINE(jit,STORE_BYTE,target+NEO_TEXT_TOKEN_OFFSET,0)) {
        return "code limit exceeded";
    }

    *offset=target;
    return NULL;
}

static const char *neo_compile_sequence_operation(neo_jit *jit,size_t form,const neo_binding *scope,size_t self,unsigned depth,uint32_t *offset) {
    if (depth+5>=NEO_DEPTH) { return "text operation depth exceeded"; }
    size_t op=jit->cells[form].child,a=jit->cells[op].next,b=jit->cells[a].next,c=jit->cells[b].next;
    bool binary=neo_is(jit,op,"bytes-concat") || neo_is(jit,op,"bytes-slice");
    bool vector=neo_is(jit,op,"vector-concat") || neo_is(jit,op,"vector-slice");
    bool raw=binary || vector;
    char kind=vector ? '[' : binary ? '#' : '"';
    bool concat=neo_is(jit,op,"text-concat") || neo_is(jit,op,"bytes-concat") || neo_is(jit,op,"vector-concat");
    bool slice=neo_is(jit,op,"text-slice") || neo_is(jit,op,"bytes-slice") || neo_is(jit,op,"vector-slice");
    bool at=neo_is(jit,op,"text-scalar-at");
    if (!a || (concat || at ? !b || c : slice ? !b || !c || jit->cells[c].next : b!=0)) { return "invalid text operation operands"; }
    uint32_t pos=depth*NEO_FRAME,out=pos+4u,cursor=pos+8u,byte=pos+12u;
    uint32_t scalar=pos+16u,start=pos+20u,take=pos+24u,probe=pos+28u;
    uint32_t target=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
    uint32_t first=neo_text_record(jit,NEO_TEXT_RESULT+2u+depth),second=neo_text_record(jit,NEO_TEXT_RESULT+3u+depth);
    const char *failure=neo_sequence_input(jit,a,scope,self,depth+4,first,kind);
    if (failure) { return failure; }
    if (concat) { failure=neo_sequence_input(jit,b,scope,self,depth+4,second,kind); }
    else if (at || slice) {
        failure=neo_compile(jit,b,scope,self,depth+4);
        if (!failure && !NEO_MACHINE(jit,STORE_LOCAL,start)) { failure="code limit exceeded"; }
        if (!failure && (!neo_text_compare(jit,start,0,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,true,13))) { failure="code limit exceeded"; }
        if (!failure && slice) {
            failure=neo_compile(jit,c,scope,self,depth+4);
            if (!failure && (!NEO_MACHINE(jit,STORE_LOCAL,take) || !neo_text_compare(jit,take,0,true,NEO_COMPARE_LESS) ||
                !neo_text_guard(jit,true,13))) { failure="code limit exceeded"; }
        }
    }
    if (failure) { return failure; }
    if (!neo_text_constant(jit,out,0) || !neo_text_constant(jit,cursor,1) || !neo_text_constant(jit,scalar,UINT32_MAX) ||
        !NEO_MACHINE(jit,STORE_BYTE,target+NEO_TEXT_TOKEN_OFFSET,(unsigned char)kind)) { return "code limit exceeded"; }
    for (unsigned part=0;part<(concat ? 2u : 1u);++part) {
        uint32_t source=part ? second : first;
        if (!neo_text_constant(jit,pos,0)) { return "code limit exceeded"; }
        size_t loop=jit->length;
        if (!NEO_MACHINE(jit,LOAD_WORD,source+4u) || !NEO_MACHINE(jit,BINARY_LEFT,pos) ||
            !NEO_MACHINE(jit,COMPARE,NEO_COMPARE_LESS) || !NEO_MACHINE0(jit,BRANCH_ZERO)) { return "code limit exceeded"; }
        size_t done=jit->branch;
        if (!(vector ? NEO_MACHINE(jit,LOAD_WORD_INDEXED,source+8u,pos) :
              NEO_MACHINE(jit,LOAD_BYTE_INDEXED,source+8u,pos)) ||
            !NEO_MACHINE(jit,STORE_LOCAL,byte)) { return "code limit exceeded"; }
        size_t skips[3],skip_count=0;
        if (!concat && raw) {
            /* Bytes have no Unicode interpretation. Each byte advances the
               slice index, including zero and invalid UTF-8 sequences. */
            if (!neo_text_increment(jit,scalar)) { return "code limit exceeded"; }
        } else if (!concat) {
            if (!NEO_MACHINE(jit,AND_CONSTANT,0xc0) || !NEO_MACHINE(jit,STORE_LOCAL,probe) ||
                !neo_text_compare(jit,probe,0x80,true,NEO_COMPARE_EQUAL) || !NEO_MACHINE0(jit,BRANCH_NONZERO)) { return "code limit exceeded"; }
            size_t continuation=jit->branch;
            if (!neo_text_increment(jit,scalar)) { return "code limit exceeded"; }
            neo_patch_branch(jit,continuation,jit->length);
        }
        if (slice) {
            if (!neo_text_compare(jit,scalar,start,false,NEO_COMPARE_LESS) || !NEO_MACHINE0(jit,BRANCH_NONZERO)) { return "code limit exceeded"; }
            skips[skip_count++]=jit->branch;
            if (!NEO_MACHINE(jit,LOAD_LOCAL,start) || !NEO_MACHINE(jit,BINARY_LEFT,scalar) || !NEO_MACHINE0(jit,SUBTRACT) ||
                !NEO_MACHINE(jit,STORE_LOCAL,probe) || !neo_text_compare(jit,probe,take,false,NEO_COMPARE_LESS) ||
                !NEO_MACHINE0(jit,BRANCH_ZERO)) { return "code limit exceeded"; }
            skips[skip_count++]=jit->branch;
        }
        if (concat || slice) {
            if (raw) {
                /* Leave the token empty. The normal result validator builds
                   canonical hexadecimal text from the returned raw bytes. */
                if (!neo_text_compare(jit,out,vector ? NEO_VECTOR_LIMIT : (NEO_VALUE_CAPACITY-2u)/2u,true,NEO_COMPARE_LESS) ||
                    !neo_text_guard(jit,false,12) || !NEO_MACHINE(jit,LOAD_LOCAL,byte) ||
                    !(vector ? NEO_MACHINE(jit,STORE_WORD_INDEXED,target+8u,out) :
                      NEO_MACHINE(jit,STORE_BYTE_INDEXED,target+8u,out)) ||
                    !neo_text_increment(jit,out)) { return "code limit exceeded"; }
            } else if (!neo_text_append(jit,target,out,cursor,byte)) { return "code limit exceeded"; }
        } else if (at) {
            if (!neo_text_compare(jit,scalar,start,false,NEO_COMPARE_EQUAL) || !NEO_MACHINE0(jit,BRANCH_ZERO)) { return "code limit exceeded"; }
            skips[skip_count++]=jit->branch;
            /* out holds the selected scalar. UTF-8 inputs have already passed
               validation; continuation bytes add six bits to that value. */
            if (!neo_text_compare(jit,probe,0x80,true,NEO_COMPARE_EQUAL) || !NEO_MACHINE0(jit,BRANCH_ZERO)) { return "code limit exceeded"; }
            size_t leading=jit->branch;
            if (!NEO_MACHINE(jit,LOAD_LOCAL,out) || !NEO_MACHINE(jit,SHIFT_LEFT,6) || !NEO_MACHINE(jit,STORE_LOCAL,out) ||
                !NEO_MACHINE(jit,LOAD_LOCAL,byte) || !NEO_MACHINE(jit,AND_CONSTANT,63) || !NEO_MACHINE(jit,BINARY_LEFT,out) ||
                !NEO_MACHINE0(jit,ADD) || !NEO_MACHINE(jit,STORE_LOCAL,out) || !NEO_MACHINE0(jit,JUMP)) { return "code limit exceeded"; }
            skips[skip_count++]=jit->branch;
            neo_patch_branch(jit,leading,jit->length);
            const uint32_t limits[]={128,224,240,256},masks[]={127,31,15,7}; size_t decoded[4];
            for (size_t i=0;i<4;++i) {
                if (!neo_text_compare(jit,byte,limits[i],true,NEO_COMPARE_LESS) || !NEO_MACHINE0(jit,BRANCH_ZERO)) { return "code limit exceeded"; }
                size_t next=jit->branch;
                if (!NEO_MACHINE(jit,LOAD_LOCAL,byte) || !NEO_MACHINE(jit,AND_CONSTANT,masks[i]) || !NEO_MACHINE(jit,STORE_LOCAL,out) ||
                    !NEO_MACHINE0(jit,JUMP)) { return "code limit exceeded"; }
                decoded[i]=jit->branch; neo_patch_branch(jit,next,jit->length);
            }
            for (size_t i=0;i<4;++i) { neo_patch_branch(jit,decoded[i],jit->length); }
        }
        for (size_t i=0;i<skip_count;++i) { neo_patch_branch(jit,skips[i],jit->length); }
        if (!neo_text_increment(jit,pos) || !NEO_MACHINE0(jit,JUMP)) { return "code limit exceeded"; }
        neo_patch_branch(jit,jit->branch,loop); neo_patch_branch(jit,done,jit->length);
    }
    if (!concat) {
        if (!neo_text_increment(jit,scalar)) { return "code limit exceeded"; }
        if (at && (!neo_text_compare(jit,start,scalar,false,NEO_COMPARE_LESS) || !neo_text_guard(jit,false,13))) { return "code limit exceeded"; }
        if (slice) {
            if (!neo_text_compare(jit,scalar,start,false,NEO_COMPARE_LESS) || !neo_text_guard(jit,true,13) ||
                !NEO_MACHINE(jit,LOAD_LOCAL,start) || !NEO_MACHINE(jit,BINARY_LEFT,scalar) || !NEO_MACHINE0(jit,SUBTRACT) ||
                !NEO_MACHINE(jit,STORE_LOCAL,probe) || !neo_text_compare(jit,probe,take,false,NEO_COMPARE_LESS) ||
                !neo_text_guard(jit,true,13)) { return "code limit exceeded"; }
        }
    }
    if (concat || slice) {
        if ((!raw && !neo_text_token_byte(jit,target,cursor,byte,'"')) || !NEO_MACHINE(jit,CONSTANT,0) ||
            !(raw ? NEO_MACHINE(jit,STORE_BYTE,target+NEO_TEXT_TOKEN_OFFSET,0) :
              NEO_MACHINE(jit,STORE_BYTE_INDEXED,target+NEO_TEXT_TOKEN_OFFSET,cursor)) ||
            !NEO_MACHINE(jit,LOAD_LOCAL,out) || !NEO_MACHINE(jit,STORE_VALUE,target+4u) ||
            !NEO_MACHINE(jit,STORE_WORD,target,vector ? 3u : binary ? 2u : 1u)) { return "code limit exceeded"; }
        *offset=target;
    } else if (!NEO_MACHINE(jit,LOAD_LOCAL,at ? out : scalar)) { return "code limit exceeded"; }
    return jit->code_failed ? "invalid native relocation" : NULL;
}

static const char *neo_emit_reference(neo_jit *jit, size_t form,
                                      const neo_binding *scope, size_t self, unsigned depth) {
    uint32_t offset;
    const char *failure=neo_compile_sequence_source(jit,form,scope,self,depth,'@',&offset);
    if (failure) { return failure; }
    if (offset) {
        return NEO_MACHINE(jit,LOAD_WORD,offset+4u) ?
            NULL : "code limit exceeded";
    }
    size_t literal=neo_argument_literal(jit,form,scope,self);
    const char *name=jit->cells[literal].atom;
    size_t object=*name=='@' ? neo_object(jit,name+1) : 0;
    if (!object || !neo_same_package(jit,jit->scope_object,object)) {
        return "expected a reference within the package";
    }
    return NEO_MACHINE(jit,CONSTANT,(uint32_t)object) ?
        NULL : "code limit exceeded";
}

static const char *neo_bind_value(neo_jit *jit, size_t form, const neo_binding *parameter,
                                   size_t self, unsigned depth, size_t index, neo_binding *binding) {
            uint32_t source;
            const char *source_failure=neo_compile_sequence_source(jit,form,parameter,self,depth,'"',&source);
            if (source_failure) { return source_failure; }
            char kind='"';
            if (!source) {
                source_failure=neo_compile_sequence_source(jit,form,parameter,self,depth,'#',&source);
                if (source_failure) { return source_failure; }
                kind='#';
            }
            if (!source) {
                source_failure=neo_compile_sequence_source(jit,form,parameter,self,depth,'[',&source);
                if (source_failure) { return source_failure; }
                kind='[';
            }
            if (!source) {
                source_failure=neo_compile_sequence_source(jit,form,parameter,self,depth,'@',&source);
                if (source_failure) { return source_failure; }
                kind='@';
            }
            size_t argument_op=jit->cells[form].child;
            const neo_binding *bound=neo_find_binding(parameter,jit->cells[form].atom);
            bool floating=!source && ((bound && bound->record_kind=='f') ||
                (jit->cells[binding->literal].atom[0]=='~' && jit->cells[binding->literal].atom[1]!='[') ||
                neo_text_location(jit,form,parameter,self,'f') ||
                neo_is(jit,argument_op,"f64") || neo_is(jit,argument_op,"int-to-f64") ||
                neo_is(jit,argument_op,"call-f64") || neo_is(jit,argument_op,"send-f64") ||
                neo_f64_instruction(jit,argument_op));
            if (!source && !floating) {
                source_failure=neo_compile_sequence_source(jit,form,parameter,self,depth,'d',&source);
                if (source_failure) { return source_failure; }
                kind='d';
            }
            if (source) {
                binding->record_kind=kind;
                uint32_t argument_record=neo_text_record(jit,NEO_CELLS+depth*NEO_MAX_ARGUMENTS+index);
                if (!neo_emit_text_copy(jit,argument_record,source)) { return "code limit exceeded"; }
                binding->text_offset=argument_record;
            } else if (floating) {
                const char *failure=neo_compile_f64(jit,form,parameter,self,depth+1);
                if (failure) { return failure; }
                uint32_t record=neo_text_record(jit,NEO_CELLS+depth*NEO_MAX_ARGUMENTS+index);
                if (!NEO_MACHINE(jit,STORE_F64,record+8u)) {
                    return "code limit exceeded";
                }
                binding->record_kind='f';
                binding->text_offset=record;
            } else if (!binding->literal) {
                const char *failure=neo_compile(jit,form,parameter,self,depth+1);
                if (failure) { return failure; }
                if (!NEO_MACHINE(jit,STORE_LOCAL,binding->offset)) {
                    return "code limit exceeded";
                }
            }
    return NULL;
}

static const char *neo_compile(neo_jit *jit, size_t form, const neo_binding *parameter,
                               size_t self, unsigned depth) {
    if (depth>=NEO_DEPTH || !form) { return "invalid form or compilation depth exceeded"; }
    const neo_cell *cell=&jit->cells[form];
    if (!cell->child) {
        const char *text=cell->atom;
        const neo_binding *binding=neo_find_binding(parameter,text);
        if (binding) {
            if (binding->literal || binding->text_offset) { return "literal value requires a matching operation"; }
            return NEO_MACHINE(jit,LOAD_LOCAL,binding->offset) ?
                NULL : "code limit exceeded";
        }
        int32_t value;
        const char *failure=neo_integer(text,&value);
        if (failure) { return failure; }
        return NEO_MACHINE(jit,CONSTANT,(uint32_t)value) ?
            NULL : "code limit exceeded";
    }
    size_t op=cell->child, a=jit->cells[op].next, b=jit->cells[a].next, c=jit->cells[b].next;
    if (neo_is(jit,op,"argument-count")) {
        if (!self || a) { return "argument-count expects no operands in a handler"; }
        size_t count=!strcmp(neo_package(jit,self),jit->argument_package) ? jit->argument_count : 0;
        return NEO_MACHINE(jit,CONSTANT,(uint32_t)count) ? NULL : "code limit exceeded";
    }
    if (neo_is(jit,op,"text-scalar-length") || neo_is(jit,op,"text-scalar-at")) {
        uint32_t ignored=0;
        return neo_compile_sequence_operation(jit,form,parameter,self,depth,&ignored);
    }
    if (neo_is(jit,op,"text-equal") || neo_is(jit,op,"bytes-equal") || neo_is(jit,op,"vector-equal")) {
        bool vector=neo_is(jit,op,"vector-equal");
        char kind=vector ? '[' : neo_is(jit,op,"text-equal") ? '"' : '#';
        if (!a || !b || c) { return "equality expects two operands"; }
        if (depth+4>=NEO_DEPTH) { return "sequence equality depth exceeded"; }

        /* Literal operands have no live record. Materialize both operands and
           snapshot the first before the second can mutate its source slot. */
        uint32_t first=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
        uint32_t second=neo_text_record(jit,NEO_TEXT_RESULT+2u+depth);
        const char *failure=neo_sequence_input(jit,a,parameter,self,depth+3,first,kind);
        if (failure) { return failure; }
        failure=neo_sequence_input(jit,b,parameter,self,depth+3,second,kind);
        if (failure) { return failure; }
        uint32_t slot=depth*NEO_FRAME;
        uint32_t len_slot=slot+4u, idx_slot=slot+8u;
        if (!NEO_MACHINE(jit,LOAD_WORD,first+4u) || !NEO_MACHINE(jit,STORE_LOCAL,len_slot) ||
            !NEO_MACHINE(jit,LOAD_WORD,second+4u) || !NEO_MACHINE(jit,BINARY_LEFT,len_slot) ||
            !NEO_MACHINE(jit,COMPARE,(uint32_t)NEO_COMPARE_EQUAL) || !NEO_MACHINE0(jit,BRANCH_ZERO)) {
            return "code limit exceeded";
        }
        size_t len_mismatch=jit->branch;
        if (!NEO_MACHINE0(jit,ZERO) || !NEO_MACHINE(jit,STORE_LOCAL,idx_slot)) { return "code limit exceeded"; }
        size_t loop=jit->length;
        if (!NEO_MACHINE(jit,LOAD_LOCAL,idx_slot) || !NEO_MACHINE(jit,BINARY_LEFT,len_slot) ||
            !NEO_MACHINE(jit,COMPARE,(uint32_t)NEO_COMPARE_GREATER) || !NEO_MACHINE0(jit,BRANCH_ZERO)) {
            return "code limit exceeded";
        }
        size_t done_loop=jit->branch;
        /* Vector indices count int32 elements, not bytes. The backend owns
           address scaling; the loop has already checked the element bound. */
        if (!(vector ? NEO_MACHINE(jit,LOAD_WORD_INDEXED,first+8u,idx_slot) :
              NEO_MACHINE(jit,LOAD_BYTE_INDEXED,first+8u,idx_slot)) || !NEO_MACHINE(jit,STORE_LOCAL,slot) ||
            !(vector ? NEO_MACHINE(jit,LOAD_WORD_INDEXED,second+8u,idx_slot) :
              NEO_MACHINE(jit,LOAD_BYTE_INDEXED,second+8u,idx_slot)) || !NEO_MACHINE(jit,BINARY_LEFT,slot) ||
            !NEO_MACHINE(jit,COMPARE,(uint32_t)NEO_COMPARE_EQUAL) || !NEO_MACHINE0(jit,BRANCH_ZERO)) {
            return "code limit exceeded";
        }
        size_t byte_mismatch=jit->branch;
        if (!NEO_MACHINE(jit,CONSTANT,1) || !NEO_MACHINE(jit,BINARY_LEFT,idx_slot) ||
            !NEO_MACHINE0(jit,ADD) || !NEO_MACHINE(jit,STORE_LOCAL,idx_slot) || !NEO_MACHINE0(jit,JUMP)) {
            return "code limit exceeded";
        }
        neo_patch_branch(jit,jit->branch,loop);
        neo_patch_branch(jit,done_loop,jit->length);
        if (!NEO_MACHINE(jit,CONSTANT,1) || !NEO_MACHINE0(jit,JUMP)) { return "code limit exceeded"; }
        size_t done=jit->branch;
        neo_patch_branch(jit,len_mismatch,jit->length);
        neo_patch_branch(jit,byte_mismatch,jit->length);
        if (!NEO_MACHINE0(jit,ZERO)) { return "code limit exceeded"; }
        neo_patch_branch(jit,done,jit->length);
        return NULL;
    }
    bool store_read=neo_is(jit,op,"store-read"), store_write=neo_is(jit,op,"store-write");
    bool store_delete=neo_is(jit,op,"store-delete"), store_list=neo_is(jit,op,"store-list");
    bool store=store_read || store_write || store_delete || store_list;
    bool io_write=store_write || neo_is(jit,op,"io-write");
    if (store || io_write || neo_is(jit,op,"io-read")) {
        size_t target=b, selector=c, expected=0;
        if (store && !store_list) {
            if (!neo_name(&jit->cells[b])) { return "store key must be a bare name"; }
            target=c;
            if (store_write || store_delete) { expected=c; target=jit->cells[c].next; }
            selector=jit->cells[target].next;
        }
        size_t payload=jit->cells[selector].next;
        if (!self || jit->scheduling || !neo_name(&jit->cells[a]) || !neo_is(jit,target,"self") ||
            !neo_name(&jit->cells[selector]) || ((io_write || !store) ? (!payload || jit->cells[payload].next) : payload!=0)) {
            return "invalid I/O request operands";
        }
        if (!jit->checking && !jit->io) { return "I/O service unavailable"; }
        size_t callback=neo_behavior(jit,self,"handler",jit->cells[selector].atom,NULL), count=0;
        size_t label=jit->cells[jit->cells[callback].child].next;
        if (!callback || !neo_signature(jit,jit->cells[label].next,&count) || count!=4) {
            return "I/O completion requires payload, status, length, and request arguments";
        }
        if (!NEO_MACHINE(jit,GUARD_BELOW,NEO_DEFERRED_BASE*4u,NEO_DEFERRED_LIMIT,10,NEO_STACK)) { return "code limit exceeded"; }
        const uint32_t fields[]={(uint32_t)form,(uint32_t)self,0,0};
        for (uint32_t i=0; i<4; ++i) {
            if (!NEO_MACHINE(jit,CONSTANT,fields[i]) || !neo_deferred_store(jit,i)) { return "code limit exceeded"; }
        }
        jit->scheduling=true;
        const char *failure=NULL;
        if (expected) {
            failure=neo_compile(jit,expected,parameter,self,depth+1);
            if (!failure && !neo_deferred_store(jit,5)) { failure="code limit exceeded"; }
        }
        if (failure) { jit->scheduling=false; return failure; }
        if (io_write) {
            uint32_t source=0;
            failure=neo_compile_sequence_source(jit,payload,parameter,self,depth+1,'"',&source);
            char kind='"';
            if (!failure && !source) { kind='#'; failure=neo_compile_sequence_source(jit,payload,parameter,self,depth+1,kind,&source); }
            if (!failure && !source) {
                const char *literal=jit->cells[neo_bound_literal(jit,payload,parameter)].atom;
                kind=*literal=='#' ? '#' : '"'; source=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
                failure=neo_emit_byte_literal(jit,source,literal);
            }
            if (!failure) {
                /* Each request snapshots its payload before later writes can
                   reuse an argument, slot, or compiler temporary record. */
                if (!NEO_MACHINE(jit,COPY_INDEXED,NEO_DEFERRED_BASE*4u,NEO_TEXT_WORDS*4u,
                                 source,neo_text_record(jit,NEO_IO_TEXT),NEO_TEXT_WORDS*4u)) { failure="code limit exceeded"; }
                if (!failure && (!NEO_MACHINE(jit,CONSTANT,(uint32_t)(unsigned char)kind) ||
                    !neo_deferred_store(jit,4))) { failure="code limit exceeded"; }
            }
        } else {
            failure=store ? (NEO_MACHINE(jit,CONSTANT,store_delete ? 0u : NEO_IO_BYTES) ? NULL : "code limit exceeded") :
                neo_compile(jit,payload,parameter,self,depth+1);
            if (!failure && !neo_deferred_store(jit,4)) { failure="code limit exceeded"; }
        }
        jit->scheduling=false;
        if (failure) { return failure; }
        return NEO_MACHINE(jit,INCREMENT_WORD,NEO_DEFERRED_BASE*4u) &&
            NEO_MACHINE(jit,CONSTANT,1) ? NULL : "code limit exceeded";
    }
    bool fill_buffer=neo_is(jit,op,"buffer-fill"), present_buffer=neo_is(jit,op,"buffer-present");
    if (fill_buffer || present_buffer) {
        if (!self || jit->scheduling) { return "buffer operations require a handler"; }
        if (!jit->checking && (!jit->buffer || strcmp(neo_package(jit,self),jit->buffer_package))) {
            return "buffer access denied";
        }
        if (fill_buffer ? !a || !b || !c || jit->cells[c].next : a!=0) { return "invalid buffer operands"; }
        if (!NEO_MACHINE(jit,GUARD_BELOW,NEO_DEFERRED_BASE*4u,NEO_DEFERRED_LIMIT,10,NEO_STACK)) { return "code limit exceeded"; }
        const uint32_t fields[]={(uint32_t)form,(uint32_t)self,0,fill_buffer ? 3u : 0u};
        for (uint32_t i=0; i<4; ++i) {
            if (!NEO_MACHINE(jit,CONSTANT,fields[i]) || !neo_deferred_store(jit,i)) { return "code limit exceeded"; }
        }
        jit->scheduling=true;
        for (uint32_t i=0; i<(fill_buffer ? 3u : 0u); ++i) {
            const char *failure=neo_compile(jit,a,parameter,self,depth+1);
            if (failure) { jit->scheduling=false; return failure; }
            if (!neo_deferred_store(jit,4u+i)) { jit->scheduling=false; return "code limit exceeded"; }
            a=jit->cells[a].next;
        }
        jit->scheduling=false;
        return NEO_MACHINE(jit,INCREMENT_WORD,NEO_DEFERRED_BASE*4u) &&
            NEO_MACHINE(jit,CONSTANT,1) ? NULL : "code limit exceeded";
    }
    bool delayed=neo_is(jit,op,"after");
    if (delayed || neo_is(jit,op,"post")) {
        if (!self || jit->scheduling) { return "scheduling requires a handler and cannot nest inside an argument"; }
        int32_t delay=0;
        size_t target=delayed ? b : a, selector=jit->cells[target].next;
        size_t arguments=jit->cells[selector].next;
        if (delayed && (neo_integer(jit->cells[a].atom,&delay) || delay<0)) {
            return "after expects a nonnegative literal millisecond delay";
        }
        size_t receiver=neo_receiver(jit,target,self), owner;
        size_t handler=neo_behavior(jit,receiver,"handler",jit->cells[selector].atom,&owner);
        if (!receiver || !neo_same_package(jit,self,receiver)) { return "scheduled message crosses package boundary"; }
        if (!handler) { return "unresolved scheduled receiver or method"; }
        size_t label=jit->cells[jit->cells[handler].child].next, expected;
        neo_signature(jit,jit->cells[label].next,&expected);
        size_t count=0;
        for (size_t arg=arguments; arg; arg=jit->cells[arg].next) { ++count; }
        if (count!=expected || count>NEO_MAX_ARGUMENTS) { return "wrong scheduled argument count"; }
        if (!NEO_MACHINE(jit,GUARD_BELOW,NEO_DEFERRED_BASE*4u,NEO_DEFERRED_LIMIT,10,NEO_STACK)) { return "code limit exceeded"; }
        const uint32_t fields[]={(uint32_t)form,(uint32_t)receiver,(uint32_t)delay,(uint32_t)count};
        for (uint32_t i=0; i<4; ++i) {
            if (!NEO_MACHINE(jit,CONSTANT,fields[i]) || !neo_deferred_store(jit,i)) {
                return "code limit exceeded";
            }
        }
        jit->scheduling=true;
        for (uint32_t i=0; i<(uint32_t)count; ++i) {
            const char *failure=neo_compile(jit,arguments,parameter,self,depth+1);
            if (failure) { jit->scheduling=false; return failure; }
            if (!neo_deferred_store(jit,4u+i)) { jit->scheduling=false; return "code limit exceeded"; }
            arguments=jit->cells[arguments].next;
        }
        jit->scheduling=false;
        return NEO_MACHINE(jit,INCREMENT_WORD,NEO_DEFERRED_BASE*4u) &&
            NEO_MACHINE(jit,CONSTANT,1) ? NULL : "code limit exceeded";
    }
    bool clone=neo_is(jit,op,"clone");
    if (clone || neo_is(jit,op,"delete")) {
        if (!self || !neo_receiver(jit,a,self) ||
            !neo_same_package(jit,jit->scope_object,neo_receiver(jit,a,self)) ||
            (clone ? !neo_name(&jit->cells[b]) || c : b!=0)) {
            return "invalid object lifecycle operands";
        }
        if (!NEO_MACHINE(jit,GUARD_EQUAL,NEO_LIFECYCLE*4u,0,9,NEO_STACK) ||
            !NEO_MACHINE(jit,STORE_WORD,NEO_LIFECYCLE*4u,(uint32_t)form) ||
            !NEO_MACHINE(jit,STORE_WORD,(NEO_LIFECYCLE+1u)*4u,(uint32_t)neo_receiver(jit,a,self)) ||
            !NEO_MACHINE(jit,CONSTANT,1)) { return "code limit exceeded"; }
        return NULL;
    }
    if (neo_is(jit,op,"f64-equal") || neo_is(jit,op,"f64-less") || neo_is(jit,op,"f64-greater")) {
        if (!a || !b || c) { return "binary64 comparison expects two operands"; }
        const char *failure=neo_compile_f64(jit,a,parameter,self,depth+1);
        if (failure) { return failure; }
        uint32_t saved=depth*NEO_FRAME;
        if (!NEO_MACHINE(jit,STORE_F64_LOCAL,saved)) { return "code limit exceeded"; }
        failure=neo_compile_f64(jit,b,parameter,self,depth+1);
        if (failure) { return failure; }
        unsigned comparison=neo_is(jit,op,"f64-equal") ? NEO_COMPARE_EQUAL :
            neo_is(jit,op,"f64-less") ? NEO_COMPARE_LESS : NEO_COMPARE_GREATER;
        return NEO_MACHINE(jit,F64_LEFT,saved) && NEO_MACHINE(jit,COMPARE_F64,comparison) ?
            NULL : "code limit exceeded";
    }
    if (neo_is(jit,op,"f64-vector-length")) {
        if (!a || b) { return "f64-vector-length expects one binary64 vector"; }
        uint32_t source=0;
        const char *failure=neo_compile_sequence_source(jit,a,parameter,self,depth,'d',&source);
        if (failure) { return failure; }
        if (source) {
            return NEO_MACHINE(jit,LOAD_WORD,source+4u) ? NULL : "code limit exceeded";
        }
        const char *literal=jit->cells[neo_bound_literal(jit,a,parameter)].atom;
        size_t count;
        if (!a || b || !neo_f64_vector_literal(&literal,&count,NULL) || *literal) {
            return "f64-vector-length expects a binary64 vector";
        }
        return NEO_MACHINE(jit,CONSTANT,(uint32_t)count) ? NULL : "code limit exceeded";
    }
    if (neo_is(jit,op,"f64-to-int")) {
        if (self || !a || b) { return "f64-to-int expects one Knight expression"; }
        const char *failure=neo_compile_f64(jit,a,parameter,self,depth+1);
        if (failure) { return failure; }
        /* Truncate to signed 64 bits, then check that signed 32 bits suffice. */
        if (jit->jumps>=NEO_CELLS ||
            !NEO_MACHINE(jit,F64_TO_INT,)) {
            return "code limit exceeded";
        }
        jit->overflow[jit->jumps++]=jit->branch;
        return NULL;
    }
    bool return_f64=neo_is(jit,op,"return-f64");
    if (return_f64 || neo_is(jit,op,"set-f64")) {
        uint32_t destination;
        size_t operand;
        if (return_f64) {
            destination=jit->text_destination;
            operand=a;
            if (!destination || !a || b) { return "return-f64 expects one expression and a result context"; }
        } else {
            size_t object=neo_bound_receiver(jit,a,parameter,self);
            size_t slot=neo_member(jit,object,"slot",jit->cells[b].atom);
            const char *declared=neo_slot_literal(jit,slot);
            if (!self || !declared || *declared!='~' || declared[1]=='[' || !c || jit->cells[c].next) {
                return "set-f64 requires a binary64 slot and expression";
            }
            destination=neo_text_record(jit,slot);
            operand=c;
        }
        const char *failure=neo_compile_f64(jit,operand,parameter,self,depth+1);
        if (failure) { return failure; }
        if (!NEO_MACHINE(jit,STORE_F64,destination+8u) ||
            !NEO_MACHINE(jit,STORE_WORD,destination,return_f64 ? 5u : 1u) || !NEO_MACHINE0(jit,ZERO)) {
            return "code limit exceeded";
        }
        if (return_f64) {
            if (jit->return_count>=NEO_CELLS || !NEO_MACHINE0(jit,JUMP)) {
                return "code limit exceeded";
            }
            jit->returns[jit->return_count++]=jit->branch;
        }
        return NULL;
    }
    if (neo_is(jit,op,"ref-equal")) {
        if (!self || !b || c) { return "ref-equal expects two object references"; }
        const char *failure=neo_emit_reference(jit,a,parameter,self,depth+1);
        if (failure) { return failure; }
        uint32_t saved=depth*NEO_FRAME;
        if (!NEO_MACHINE(jit,STORE_LOCAL,saved)) { return "code limit exceeded"; }
        failure=neo_emit_reference(jit,b,parameter,self,depth+1);
        if (failure) { return failure; }
        return NEO_MACHINE(jit,EQUAL_LOCAL,saved) ?
            NULL : "code limit exceeded";
    }
    bool set_ref=neo_is(jit,op,"set-ref");
    bool set_bytes=neo_is(jit,op,"set-bytes");
    bool set_f64_vector=neo_is(jit,op,"set-f64-vector");
    bool set_vector=neo_is(jit,op,"set-vector");
    bool return_bytes=neo_is(jit,op,"return-bytes");
    bool return_ref=neo_is(jit,op,"return-ref");
    bool return_f64_vector=neo_is(jit,op,"return-f64-vector");
    bool return_vector=neo_is(jit,op,"return-vector");
    bool return_text=return_f64_vector || return_ref || return_vector || return_bytes || neo_is(jit,op,"return-text");
    if (return_text || set_bytes || set_vector || set_f64_vector || set_ref || neo_is(jit,op,"set-text")) {
        uint32_t offset=jit->text_destination;
        size_t operand=a;
        char kind=set_f64_vector || return_f64_vector ? 'd' : set_ref || return_ref ? '@' : set_vector || return_vector ? '[' :
            set_bytes || return_bytes ? '#' : '"';
        if (return_text) {
            if ((!self && !return_bytes && !return_vector && !return_f64_vector && !neo_is(jit,op,"return-text")) || !offset || !a || b) {
                return "sequence return requires a result context and one operand";
            }
        } else {
            size_t object=neo_bound_receiver(jit,a,parameter,self);
            size_t slot=object ? neo_member(jit,object,"slot",jit->cells[b].atom) : 0;
            operand=c;
            const char *declared=neo_slot_literal(jit,slot);
            if (!self || !declared || (kind=='d' ? declared[0]!='~' || declared[1]!='[' : *declared!=kind ||
                    (kind=='~' && declared[1]=='[')) ||
                !c || jit->cells[c].next) {
                return "write requires a slot of the matching value kind";
            }
            offset=neo_text_record(jit,slot);
        }
        bool binary=set_bytes || return_bytes;
        uint32_t source;
        const char *source_failure=neo_compile_sequence_source(jit,operand,parameter,self,depth,kind,&source);
        if (source_failure) { return source_failure; }
        if (source) {
            if (!neo_emit_text_copy(jit,offset,source)) { return "code limit exceeded"; }
        } else {
            size_t text=neo_argument_literal(jit,operand,parameter,self);
            const char *literal=jit->cells[text].atom;
            size_t length;
            int32_t values[NEO_VECTOR_LIMIT];
            double doubles[NEO_VECTOR_LIMIT];
            size_t reference=kind=='@' && *literal=='@' ? neo_object(jit,literal+1) : 0;
            bool valid;
            if (kind=='@') {
                valid=reference!=0 && neo_same_package(jit,jit->scope_object,reference);
                length=reference;
                literal+=strlen(literal);
            } else {
                valid=kind=='d' ? neo_f64_vector_literal(&literal,&length,doubles) :
                    kind=='[' ? neo_vector_literal(&literal,&length,values) :
                    neo_sequence_literal(&literal,&length,binary);
            }
            if (!valid || *literal) {
                if (kind=='@') { return "expected a graph-local object reference"; }
                if (kind=='d') { return "expected a binary64 vector"; }
                if (kind=='[') { return "expected an integer vector"; }
                return binary ? "expected a byte value" : "expected a text value";
            }
            const char *decoded=jit->cells[text].atom+1;
            if (!NEO_MACHINE(jit,STORE_WORD,offset+4u,(uint32_t)length)) { return "code limit exceeded"; }
            for (uint32_t i=0; kind!='@' && i<length; ++i) {
                if (kind=='d') {
                    uint64_t bits;
                    memcpy(&bits,&doubles[i],sizeof(bits));
                    if (!NEO_MACHINE(jit,STORE_WORD,offset+8u+i*8u,(uint32_t)bits) || !NEO_MACHINE(jit,STORE_WORD,offset+12u+i*8u,(uint32_t)(bits>>32))) {
                        return "code limit exceeded";
                    }
                } else if (kind=='[') {
                    if (!NEO_MACHINE(jit,STORE_WORD,offset+8u+i*4u,(uint32_t)values[i])) { return "code limit exceeded"; }
                } else if (!NEO_MACHINE(jit,STORE_BYTE,offset+8u+i,neo_sequence_byte(&decoded,binary))) {
                    return "code limit exceeded";
                }
            }
            for (uint32_t i=0; i<=strlen(jit->cells[text].atom); ++i) {
                if (!NEO_MACHINE(jit,STORE_BYTE,offset+NEO_TEXT_TOKEN_OFFSET+i,(unsigned char)jit->cells[text].atom[i])) {
                    return "code limit exceeded";
                }
            }
        }
        if (!NEO_MACHINE(jit,STORE_WORD,offset,return_f64_vector ? 7u : return_ref ? 4u : return_vector ? 3u : return_bytes ? 2u : 1u) ||
            !NEO_MACHINE(jit,LOAD_WORD,offset+4u)) {
            return "code limit exceeded";
        }
        if (set_ref && (!NEO_MACHINE(jit,CONSTANT,1))) {
            return "code limit exceeded";
        }
        if (return_text) {
            if (jit->return_count>=NEO_CELLS || !NEO_MACHINE0(jit,JUMP)) {
                return "code limit exceeded";
            }
            jit->returns[jit->return_count++]=jit->branch;
        }
        return NULL;
    }
    bool binary_at=neo_is(jit,op,"bytes-at");
    bool binary=binary_at || neo_is(jit,op,"bytes-length");
    bool vector_at=neo_is(jit,op,"vector-at");
    bool vector=vector_at || neo_is(jit,op,"vector-length");
    bool indexed=binary_at || vector_at || neo_is(jit,op,"text-byte");
    if (binary || vector || indexed || neo_is(jit,op,"text-length")) {
        size_t text=neo_bound_literal(jit,a,parameter);
        const char *literal=jit->cells[text].atom;
        if (!a || (indexed ? !b || c : b!=0)) {
            return "invalid sequence operation operands";
        }
        uint32_t offset;
        const char *source_failure=neo_compile_sequence_source(jit,a,parameter,self,depth,
            vector ? '[' : binary ? '#' : '"',&offset);
        if (source_failure) { return source_failure; }
        if (offset) {
            if (!indexed) {
                return NEO_MACHINE(jit,LOAD_WORD,offset+4u) ?
                    NULL : "code limit exceeded";
            }
            if (depth+3>=NEO_DEPTH) { return "indexed read depth exceeded"; }

            /* Keep both payload and length stable while the index is evaluated.
               Deeper temporaries cannot reuse this snapshot record. */
            uint32_t captured=neo_text_record(jit,NEO_TEXT_RESULT+1u+depth);
            if (!neo_emit_text_copy(jit,captured,offset)) { return "code limit exceeded"; }
            offset=captured;
            const char *failure=neo_compile(jit,b,parameter,self,depth+2);
            if (failure) { return failure; }
            /* A valid vector element may itself be -1. Reject invalid indexes
               explicitly instead of exposing the backend's legacy sentinel.
               Keep the captured length, including when the index mutates its
               original receiver slot. Restore the index after both guards. */
            uint32_t index=depth*NEO_FRAME;
            if (!NEO_MACHINE(jit,STORE_LOCAL,index) ||
                !neo_text_compare(jit,index,0,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,true,13) ||
                !NEO_MACHINE(jit,LOAD_WORD,offset+4u) || !NEO_MACHINE(jit,BINARY_LEFT,index) ||
                !NEO_MACHINE(jit,COMPARE,NEO_COMPARE_LESS) || !neo_text_guard(jit,false,13) ||
                !NEO_MACHINE(jit,LOAD_LOCAL,index)) { return "code limit exceeded"; }
            return NEO_MACHINE(jit,SEQUENCE_AT,offset,(uint32_t)vector) ?
                NULL : "code limit exceeded";
        }
        size_t bytes;
        int32_t values[NEO_VECTOR_LIMIT];
        const char *decoded=literal+1;
        bool valid=vector ? neo_vector_literal(&literal,&bytes,values) :
            neo_sequence_literal(&literal,&bytes,binary);
        if (!valid || *literal) {
            if (vector) { return "expected an integer vector"; }
            return binary ? "expected a hexadecimal byte literal" : "expected a text value";
        }
        if (!indexed) {
            return NEO_MACHINE(jit,CONSTANT,(uint32_t)bytes) ?
                NULL : "code limit exceeded";
        }

        const char *failure=neo_compile(jit,b,parameter,self,depth+1);
        if (failure) { return failure; }
        uint32_t index=depth*NEO_FRAME;
        if (!NEO_MACHINE(jit,STORE_LOCAL,index) ||
            !neo_text_compare(jit,index,0,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,true,13) ||
            !neo_text_compare(jit,index,(uint32_t)bytes,true,NEO_COMPARE_LESS) || !neo_text_guard(jit,false,13) ||
            !NEO_MACHINE(jit,LOAD_LOCAL,index)) { return "code limit exceeded"; }
        /* An unsigned bounds check also rejects negative indices. The jump
           skips the literal bytes, which share the execute/read code page. */
        if (!(vector ? NEO_MACHINE(jit,TABLE_I32,(uint32_t)bytes) :
                         NEO_MACHINE(jit,TABLE_BYTE,(uint32_t)bytes))) { return "code limit exceeded"; }
        size_t skip=jit->branch;
        neo_patch_branch(jit,jit->address,jit->length);
        for (size_t i=0; i<bytes; ++i) {
            if (vector) {
                if (!neo_u32(jit,(uint32_t)values[i])) { return "code limit exceeded"; }
            } else {
                unsigned char byte=neo_sequence_byte(&decoded,binary);
                if (!neo_emit(jit,&byte,1)) { return "code limit exceeded"; }
            }
        }
        neo_patch_branch(jit,skip,jit->length);
        return NULL;
    }
    if (neo_is(jit,op,"return")) {
        if (!self || !a || b) { return "return expects one value in a handler"; }
        const char *failure=neo_compile(jit,a,parameter,self,depth+1);
        if (failure) { return failure; }
        if (jit->return_count>=NEO_CELLS || !NEO_MACHINE0(jit,JUMP)) {
            return "code limit exceeded";
        }
        jit->returns[jit->return_count++]=jit->branch;
        return NULL;
    }
    if (neo_is(jit,op,"let")) {
        if (!neo_name(&jit->cells[a]) || !b || !c || jit->cells[c].next) {
            return "let expects a name, value and body";
        }
        size_t literal=neo_argument_literal(jit,b,parameter,self);
        const char *atom=jit->cells[literal].atom;
        if (*atom=='@' && (!self || !neo_object(jit,atom+1) ||
            !neo_same_package(jit,jit->scope_object,neo_object(jit,atom+1)))) {
            return "unresolved or unavailable object reference";
        }
        neo_binding binding={jit->cells[a].atom,depth*NEO_FRAME,parameter,literal,0,0};
        const char *failure=neo_bind_value(jit,b,parameter,self,depth,0,&binding);
        if (failure) { return failure; }
        return neo_compile(jit,c,&binding,self,depth+1);
    }
    if (neo_is(jit,op,"if")) {
        if (!a || !b || jit->cells[c].next) { return "if expects two or three forms"; }
        const char *failure=neo_compile(jit,a,parameter,self,depth+1);
        if (failure) { return failure; }
        if (!NEO_MACHINE0(jit,BRANCH_ZERO)) { return "code limit exceeded"; }
        size_t otherwise=jit->branch;
        failure=neo_compile(jit,b,parameter,self,depth+1);
        if (failure) { return failure; }
        if (!NEO_MACHINE0(jit,JUMP)) { return "code limit exceeded"; }
        size_t end=jit->branch;
        neo_patch_branch(jit,otherwise,jit->length);
        failure=c ? neo_compile(jit,c,parameter,self,depth+1) :
            (NEO_MACHINE0(jit,ZERO) ? NULL : "code limit exceeded");
        if (failure) { return failure; }
        neo_patch_branch(jit,end,jit->length);
        return NULL;
    }
    if (neo_is(jit,op,"require")) {
        if (!a || !b || c) { return "require expects a predicate and expression"; }

        /* Contracts inspect explicit inputs without acquiring handler effects.
           The protected expression keeps its original execution context. A
           false predicate leaves it unevaluated and aborts the whole send. */
        const char *failure=neo_compile(jit,a,parameter,0,depth+1);
        if (failure) { return failure; }
        if (!NEO_MACHINE0(jit,BRANCH_NONZERO)) { return "code limit exceeded"; }
        size_t accepted=jit->branch;
        if (!NEO_MACHINE(jit,FAIL,15,NEO_STACK)) { return "code limit exceeded"; }
        neo_patch_branch(jit,accepted,jit->length);
        return neo_compile(jit,b,parameter,self,depth+1);
    }
    if (neo_is(jit,op,"while")) {
        if (!self || !a || !b || c) { return "while expects a condition and body in a handler"; }
        size_t start=jit->length;
        const char *failure=neo_compile(jit,a,parameter,self,depth+1);
        if (failure) { return failure; }
        if (!NEO_MACHINE0(jit,BRANCH_ZERO)) { return "code limit exceeded"; }
        size_t done=jit->branch;
        failure=neo_compile(jit,b,parameter,self,depth+1);
        if (failure) { return failure; }
        if (!NEO_MACHINE0(jit,JUMP)) { return "code limit exceeded"; }
        neo_patch_branch(jit,jit->branch,start);
        neo_patch_branch(jit,done,jit->length);
        return NEO_MACHINE0(jit,ZERO) ? NULL : "code limit exceeded";
    }
    if (self && neo_is(jit,op,"do")) {
        if (!a) { return "empty handler body"; }
        for (size_t step=a; step; step=jit->cells[step].next) {
            const char *failure=neo_compile(jit,step,parameter,self,depth+1);
            if (failure) { return failure; }
        }
        return NULL;
    }
    bool read_document=neo_is(jit,op,"read-document");
    bool write_document=neo_is(jit,op,"write-document");
    if (read_document || write_document) {
        if (!self || (read_document ? a!=0 : !a || b)) {
            return "invalid document operation";
        }
        unsigned right=read_document ? NEO_DOCUMENT_READ : NEO_DOCUMENT_WRITE;
        if (!jit->checking && (!(jit->compile_rights & right) ||
            strcmp(neo_package(jit,self),jit->document_package[0] ? jit->document_package : "root"))) { return "document access denied"; }
        if (write_document) {
            const char *failure=neo_compile(jit,a,parameter,self,depth+1);
            if (failure) { return failure; }
            if (!NEO_MACHINE(jit,STORE_WORD,NEO_WRITE_MARK*4u,1)) { return "code limit exceeded"; }
        }
        /* Slot zero is reserved for the broker's per-send staging value. */
        return (read_document ? NEO_MACHINE(jit,LOAD_WORD,0) : NEO_MACHINE(jit,STORE_VALUE,0)) ?
            NULL : "code limit exceeded";
    }
    bool get=neo_is(jit,op,"get"), set=neo_is(jit,op,"set");
    if (get || set) {
        size_t object=neo_bound_receiver(jit,a,parameter,self);
        if (!self || !object || !jit->cells[b].atom[0] ||
            (get ? c!=0 : !c || jit->cells[c].next)) { return "invalid slot operation"; }
        size_t slot=neo_member(jit,object,"slot",jit->cells[b].atom);
        if (!slot) { return "unresolved object or slot"; }
        if (neo_slot_literal(jit,slot)) { return "sequence slot requires a matching operation"; }
        if (set) {
            const char *failure=neo_compile(jit,c,parameter,self,depth+1);
            if (failure) { return failure; }
        }
        if (set && !neo_mark_trace(jit,NEO_TRACE_WRITE,self,object,object,jit->cells[b].atom)) {
            return "trace limit exceeded";
        }
        /* Slot memory belongs to this native call's staging area. */
        return (get ? NEO_MACHINE(jit,LOAD_WORD,(uint32_t)slot*4u) : NEO_MACHINE(jit,STORE_VALUE,(uint32_t)slot*4u)) ? NULL : "code limit exceeded";
    }
    bool send_bytes=neo_is(jit,op,"send-bytes");
    bool import=neo_is(jit,op,"send-import");
    bool send_ref=neo_is(jit,op,"send-ref");
    bool send_f64=neo_is(jit,op,"send-f64"), call_f64=neo_is(jit,op,"call-f64");
    bool send_f64_vector=neo_is(jit,op,"send-f64-vector");
    bool call_f64_vector=neo_is(jit,op,"call-f64-vector");
    bool send_vector=neo_is(jit,op,"send-vector");
    bool call_vector=neo_is(jit,op,"call-vector");
    bool call_text=neo_is(jit,op,"call-text");
    bool call_bytes=neo_is(jit,op,"call-bytes");
    bool send_text=send_f64_vector || send_f64 || send_ref || send_vector || send_bytes || neo_is(jit,op,"send-text");
    unsigned expected_result=send_f64_vector || call_f64_vector ? 7u : send_f64 || call_f64 ? 5u : send_ref ? 4u :
        send_vector || call_vector ? 3u : send_bytes || call_bytes ? 2u : send_text || call_text ? 1u : 0u;
    bool send=import || send_text || neo_is(jit,op,"send"), call=call_text || call_bytes || call_f64_vector || call_f64 || call_vector || neo_is(jit,op,"call");
    if (send || call) {
        uint32_t destination=expected_result ? jit->requested_text : 0;
        jit->requested_text=0;
        if (expected_result && !destination) { return "sequence send requires a matching operand context"; }
        size_t object=neo_bound_receiver(jit,a,parameter,self);
        if (import) {
            size_t member=neo_member(jit,self,"import",jit->cells[a].atom);
            neo_import_grant binding;
            if (!self || !member || !neo_import_binding(jit,self,member,&binding)) {
                return "unresolved package import";
            }
            if (!jit->checking && !neo_import_authorized(jit,&binding)) {
                return "package import access denied";
            }
            object=neo_object(jit,binding.target);
            c=b;
            size_t alias=jit->cells[jit->cells[member].child].next;
            b=jit->cells[jit->cells[alias].next].next;
            if (!neo_member(jit,object,"export",jit->cells[b].atom)) {
                return "package selector is not exported";
            }
        }
        if (!object && (call || (send && self)) && neo_name(&jit->cells[b])) {
            uint32_t reference=neo_text_location(jit,a,parameter,self,'@');
            if (reference) {
                size_t *ends=neo_jit_malloc(jit,NEO_CELLS*sizeof(*ends));
                if (!ends) { return neo_memory_failure(jit); }
                size_t branches=0;
                neo_cell saved=jit->cells[a];
                const char *failure=NULL;
                for (size_t target=jit->objects; target; target=jit->cells[target].next) {
                    /* Pure dispatch never considers handlers. A reference is
                       an identity, not permission to acquire mutable self. */
                    size_t candidate=neo_behavior(jit,target,call ? "knight" : "handler",jit->cells[b].atom,NULL);
                    if (!neo_same_package(jit,jit->scope_object,target) ||
                        !candidate) { continue; }
                    size_t selector=jit->cells[jit->cells[candidate].child].next,expected=0,actual=0;
                    if (!neo_signature(jit,jit->cells[selector].next,&expected)) { continue; }
                    for (size_t arg=c;arg;arg=jit->cells[arg].next) { ++actual; }
                    if (actual!=expected) { continue; }
                    if (!NEO_MACHINE(jit,COMPARE_WORD_CONSTANT,reference+4u,(uint32_t)target) || !NEO_MACHINE0(jit,BRANCH_NOT_EQUAL)) {
                        failure="code limit exceeded";
                        break;
                    }
                    size_t mismatch=jit->branch;
                    char reference_name[64];
                    int written=snprintf(reference_name,sizeof(reference_name),
                                         "@%s",neo_object_name(jit,target));
                    if (written<0 || (size_t)written>=sizeof(reference_name)) {
                        failure="receiver name exceeds reference limit";
                    } else {
                        jit->cells[a].child=0;
                        /* Borrow the stack spelling only while lowering this
                           receiver branch; the owning cell is restored below. */
                        jit->cells[a].atom=reference_name;
                        jit->requested_text=destination;
                        failure=neo_compile(jit,form,parameter,self,depth+1);
                    }
                    jit->cells[a]=saved;
                    if (failure) { break; }
                    if (!NEO_MACHINE0(jit,JUMP)) { failure="code limit exceeded"; break; }
                    ends[branches++]=jit->branch;
                    neo_patch_branch(jit,mismatch,jit->length);
                }
                jit->cells[a]=saved;
                if (!failure &&
                    (!NEO_MACHINE(jit,FAIL,8,NEO_STACK))) {
                    failure="code limit exceeded";
                }
                for (size_t i=0; i<branches; ++i) { neo_patch_branch(jit,ends[i],jit->length); }
                neo_jit_free(ends);
                return failure;
            }
        }
        if ((!self && send) || !object || !jit->cells[b].atom[0]) {
            return "invalid call or message";
        }
        size_t owner;
        size_t member=neo_behavior(jit,object,send ? "handler" : "knight",jit->cells[b].atom,&owner);
        if (!member) { return "unresolved receiver or method"; }
        size_t tag=jit->cells[member].child;
        size_t label=jit->cells[tag].next, name=jit->cells[label].next, count;
        size_t body=neo_signature(jit,name,&count);
        char contract_result;
        size_t contract=neo_contract_inputs(jit,owner,member,&contract_result);
        if (contract_result!='*' && contract_result!=neo_result_kind(expected_result)) {
            return "contract result kind mismatch";
        }
        if (!send && !import && neo_knight_is_recursive(jit,member,object)) {
            neo_binding inputs[NEO_MAX_ARGUMENTS];
            char kinds[NEO_MAX_ARGUMENTS]={0};
            size_t arg=c;
            for (size_t i=0; i<count; ++i) {
                if (!arg) { return "wrong argument count"; }
                size_t literal=neo_argument_literal(jit,arg,parameter,self);
                const char *atom=jit->cells[literal].atom;
                if (*atom=='@' && !neo_same_package(jit,jit->scope_object,neo_object(jit,atom+1))) {
                    return "unresolved or unavailable object reference";
                }
                inputs[i]=(neo_binding){jit->cells[name].atom,depth*NEO_FRAME+(uint32_t)i*4u,
                    i ? &inputs[i-1] : NULL,literal,0,0};
                const char *failure=neo_bind_value(jit,arg,parameter,self,depth,i,&inputs[i]);
                if (failure) { return failure; }
                kinds[i]=inputs[i].record_kind;
                if (!kinds[i] && literal) {
                    kinds[i]=*atom=='~' ? 'd' : *atom;
                    uint32_t record=neo_text_record(jit,NEO_CELLS+depth*NEO_MAX_ARGUMENTS+i);
                    failure=neo_sequence_input(jit,arg,parameter,self,depth+1,record,kinds[i]);
                    if (failure) { return failure; }
                    inputs[i].text_offset=record;
                }
                if (!neo_contract_accepts(jit,contract,kinds[i])) { return "contract argument kind mismatch"; }
                if (contract) { contract=jit->cells[contract].next; }
                arg=jit->cells[arg].next;
                name=jit->cells[name].next;
            }
            if (arg) { return "wrong argument count"; }
            /* Finish evaluating every operand before touching shared mailboxes.
               Nested recursive operands preserve these captured rich records
               through their own activation save/restore. */
            for (size_t i=0; i<count; ++i) {
                if (kinds[i]) {
                    if (!neo_emit_text_copy(jit,(NEO_RECURSION_RICH+(uint32_t)i*NEO_TEXT_WORDS)*4u,
                                            inputs[i].text_offset)) { return "code limit exceeded"; }
                } else if (!NEO_MACHINE(jit,LOAD_LOCAL,inputs[i].offset) ||
                    !NEO_MACHINE(jit,STORE_VALUE,(NEO_RECURSION_ARGUMENT+(uint32_t)i)*4u)) {
                    return "code limit exceeded";
                }
            }
            size_t sub_idx=neo_register_subroutine(jit,member,object,owner,kinds,expected_result);
            if (sub_idx>=NEO_DEPTH || jit->sub_reloc_count>=NEO_CELLS) {
                return "code limit exceeded";
            }
            if (!neo_mark_trace(jit,NEO_TRACE_KNIGHT,self,object,owner,jit->cells[b].atom)) {
                return "trace limit exceeded";
            }
            if (!NEO_MACHINE0(jit,CALL)) { return "code limit exceeded"; }
            jit->sub_relocs[jit->sub_reloc_count]=jit->branch;
            jit->sub_reloc_targets[jit->sub_reloc_count]=sub_idx;
            ++jit->sub_reloc_count;
            if (destination && (!NEO_MACHINE(jit,GUARD_EQUAL,NEO_RECURSION_RESULT*4u,expected_result,expected_result,NEO_STACK) ||
                !neo_emit_text_copy(jit,destination,NEO_RECURSION_RESULT*4u))) { return "code limit exceeded"; }
            return NULL;
        }
        neo_binding bindings[NEO_MAX_ARGUMENTS];
        for (size_t i=0; i<count; ++i) {
            if (!c) { return "wrong argument count"; }
            size_t text=neo_argument_literal(jit,c,parameter,self);
            const char *atom=jit->cells[text].atom;
            if (*atom=='@' && !neo_same_package(jit,jit->scope_object,neo_object(jit,atom+1))) {
                return "unresolved or unavailable object reference";
            }
            bindings[i]=(neo_binding){jit->cells[name].atom,depth*NEO_FRAME+(uint32_t)i*4u,
                                      i ? &bindings[i-1] : NULL,text,0,0};
            if (import) {
                if (!neo_contract_accepts(jit,contract,'i')) { return "contract argument kind mismatch"; }
                if (contract) { contract=jit->cells[contract].next; }
                const char *failure=neo_compile(jit,c,parameter,self,depth+1);
                if (failure) { return failure; }
                if (!NEO_MACHINE(jit,STORE_LOCAL,bindings[i].offset)) {
                    return "code limit exceeded";
                }
                name=jit->cells[name].next;
                c=jit->cells[c].next;
                continue;
            }
            const char *failure=neo_bind_value(jit,c,parameter,self,depth,i,&bindings[i]);
            if (failure) { return failure; }
            char actual=bindings[i].record_kind;
            if (!actual && bindings[i].literal) {
                actual=jit->cells[bindings[i].literal].atom[0];
                if (actual=='~') { actual='d'; }
            }
            if (!neo_contract_accepts(jit,contract,actual)) { return "contract argument kind mismatch"; }
            if (contract) { contract=jit->cells[contract].next; }
            name=jit->cells[name].next;
            c=jit->cells[c].next;
        }
        if (c) { return "wrong argument count"; }
        if (!neo_mark_trace(jit,send ? NEO_TRACE_SEND : NEO_TRACE_KNIGHT,self,object,owner,
                            jit->cells[b].atom)) { return "trace limit exceeded"; }
        size_t first_return=jit->return_count;
        uint32_t previous_destination=jit->text_destination;
        size_t previous_scope=jit->scope_object;
        jit->scope_object=object;
        jit->text_destination=destination;
        if (destination &&
            (!NEO_MACHINE(jit,STORE_WORD,destination,0))) {
            return "code limit exceeded";
        }
        const char *failure=neo_compile(jit,body,count ? &bindings[count-1] : NULL,
                                        send ? object : 0,depth+1);
        jit->text_destination=previous_destination;
        jit->scope_object=previous_scope;
        neo_finish_returns(jit,first_return);
        if (failure || !destination) { return failure; }
        /* Missing text aborts the entire send through the native failure result. */
        if (!NEO_MACHINE(jit,GUARD_EQUAL,destination,expected_result,expected_result,NEO_STACK)) { return "code limit exceeded"; }
        return NULL;
    }
    bool add=neo_is(jit,op,"+"), subtract=neo_is(jit,op,"-");
    bool divide=neo_is(jit,op,"/"), modulo=neo_is(jit,op,"%");
    bool equal=neo_is(jit,op,"="), less=neo_is(jit,op,"<"), greater=neo_is(jit,op,">");
    bool comparison=equal || less || greater;
    if (comparison && (!a || !b || c)) { return "comparison expects two forms"; }
    if (!comparison && (self || !a || !b || c ||
                        (!add && !subtract && !divide && !modulo && !neo_is(jit,op,"*")))) {
        return "invalid Knight expression";
    }
    const char *failure=neo_compile(jit,a,parameter,self,depth+1);
    if (failure) { return failure; }
    uint32_t slot=depth*NEO_FRAME;
    if (!NEO_MACHINE(jit,STORE_LOCAL,slot)) { return "code limit exceeded"; }
    failure=neo_compile(jit,b,parameter,self,depth+1);
    if (failure) { return failure; }
    if (!NEO_MACHINE(jit,BINARY_LEFT,slot)) {
        return "code limit exceeded";
    }
    if (comparison) {
        /* Signed comparison produces an integer Boolean. */
        neo_machine_comparison predicate=equal ? NEO_COMPARE_EQUAL : less ? NEO_COMPARE_LESS : NEO_COMPARE_GREATER;
        return NEO_MACHINE(jit,COMPARE,(uint32_t)predicate) ?
            NULL : "code limit exceeded";
    }
    bool emitted=add ? NEO_MACHINE0(jit,ADD) :
        subtract ? NEO_MACHINE0(jit,SUBTRACT) :
        divide ? NEO_MACHINE0(jit,DIVIDE) :
        modulo ? NEO_MACHINE0(jit,MODULO) : NEO_MACHINE0(jit,MULTIPLY);
    if (!emitted || jit->jumps>=NEO_CELLS || !NEO_MACHINE0(jit,BRANCH_OVERFLOW)) {
        return "code limit exceeded";
    }
    jit->overflow[jit->jumps++]=jit->branch;
    return NULL;
}

static const char *neo_prepare(neo_jit *jit, size_t body, size_t receiver, unsigned rights, size_t parameters, size_t count) {
    jit->prepared_valid=false;
    if (jit->compile_attempts<UINT64_MAX) { ++jit->compile_attempts; }
    jit->scope_object=receiver ? receiver : jit->receiver;
    jit->length=0;
    jit->branch=0;
    jit->address=0;
    jit->code_failed=false;
    jit->records_locked=false;
    jit->record_count=0; memset(jit->records,0,sizeof(jit->records));
    for (size_t slot=1;slot<=jit->count;++slot) {
        if (neo_live_text(jit,slot)[0]) { neo_text_record(jit,slot); }
    }
    for (size_t i=0;i<jit->argument_count;++i) { neo_text_record(jit,NEO_ARG_TEXT+i); }
    jit->persistent_records=jit->record_count;
    jit->activation_words=0;
    jit->activation_depth=NEO_RECURSION_LIMIT;
    jit->jumps=0;
    jit->return_count=0;
    jit->sub_count=0;
    jit->sub_reloc_count=0;
    jit->requested_text=0;
    jit->text_destination=neo_text_record(jit,NEO_TEXT_RESULT);
    jit->trace_count=0;
    jit->scheduling=false;
    jit->compile_rights=rights;
    if (!NEO_MACHINE(jit,ENTER,NEO_STACK)) { return "code limit exceeded"; }
    neo_binding bindings[NEO_MAX_ARGUMENTS];
    for (size_t i=0; i<count; ++i) {
        bindings[i]=(neo_binding){jit->cells[parameters].atom,(uint32_t)i*4u,
                                  i ? &bindings[i-1] : NULL,0,0,0};
        if (i==0 && jit->text_argument) {
            bindings[i].literal=jit->text_argument;
        } else if (!NEO_MACHINE(jit,LOAD_WORD,(NEO_ARGUMENT+(uint32_t)i)*4u) ||
            !NEO_MACHINE(jit,STORE_LOCAL,bindings[i].offset)) {
            return "code limit exceeded";
        }
        parameters=jit->cells[parameters].next;
    }
    const char *failure=neo_compile(jit,body,count ? &bindings[count-1] : NULL,
                                    receiver,count ? 1u : 0u);
    if (failure) { return failure; }
    neo_finish_returns(jit,0);
    if (!NEO_MACHINE(jit,RETURN,NEO_STACK)) { return "code limit exceeded"; }
    for (size_t s_idx=0; s_idx<jit->sub_count; ++s_idx) {
        size_t sub_member=jit->sub_members[s_idx];
        size_t sub_object=jit->sub_objects[s_idx];
        size_t sub_tag=jit->cells[sub_member].child;
        size_t sub_label=jit->cells[sub_tag].next, sub_name=jit->cells[sub_label].next, sub_argc=0;
        size_t sub_body=neo_signature(jit,sub_name,&sub_argc);
        jit->sub_offsets[s_idx]=jit->length;
        uint32_t rec_base=NEO_RECURSION_CONTROL*4u;
        if (!NEO_MACHINE(jit,LOAD_WORD,rec_base) ||
            !NEO_MACHINE(jit,COMPARE_WORD,rec_base+16u) ||
            !NEO_MACHINE0(jit,BRANCH_BELOW)) {
            return "code limit exceeded";
        }
        size_t rec_ok=jit->branch;
        if (!NEO_MACHINE(jit,FAIL,17,NEO_STACK)) { return "code limit exceeded"; }
        neo_patch_branch(jit,rec_ok,jit->length);
        if (!NEO_MACHINE(jit,SAVE_ACTIVATION,rec_base) ||
            !NEO_MACHINE(jit,SUB_ENTER,NEO_STACK) ||
            !NEO_MACHINE(jit,LOAD_WORD,rec_base) ||
            !NEO_MACHINE(jit,STORE_LOCAL,NEO_MAX_ARGUMENTS*4u) ||
            !NEO_MACHINE(jit,INCREMENT_WORD,rec_base)) {
            return "code limit exceeded";
        }
        neo_binding sub_bindings[NEO_MAX_ARGUMENTS];
        for (size_t i=0; i<sub_argc; ++i) {
            sub_bindings[i]=(neo_binding){jit->cells[sub_name].atom,(uint32_t)i*4u,
                                          i ? &sub_bindings[i-1] : NULL,0,0,0};
            char kind=jit->sub_kinds[s_idx][i];
            if (kind) {
                uint32_t record=neo_text_record(jit,NEO_CELLS+i);
                if (!neo_emit_text_copy(jit,record,(NEO_RECURSION_RICH+(uint32_t)i*NEO_TEXT_WORDS)*4u)) {
                    return "code limit exceeded";
                }
                sub_bindings[i].record_kind=kind;
                sub_bindings[i].text_offset=record;
            } else if (!NEO_MACHINE(jit,LOAD_WORD,(NEO_RECURSION_ARGUMENT+(uint32_t)i)*4u) ||
                       !NEO_MACHINE(jit,STORE_LOCAL,sub_bindings[i].offset)) {
                return "code limit exceeded";
            }
            sub_name=jit->cells[sub_name].next;
        }
        size_t prev_scope=jit->scope_object;
        uint32_t previous_destination=jit->text_destination;
        unsigned result_kind=jit->sub_results[s_idx];
        uint32_t result_record=neo_text_record(jit,NEO_TEXT_RESULT);
        jit->scope_object=sub_object;
        jit->text_destination=result_kind ? result_record : 0;
        if (result_kind && !NEO_MACHINE(jit,STORE_WORD,result_record,0)) { return "code limit exceeded"; }
        size_t first_return=jit->return_count;
        const char *sub_failure=neo_compile(jit,sub_body,sub_argc ? &sub_bindings[sub_argc-1] : NULL,0,2u);
        jit->scope_object=prev_scope;
        jit->text_destination=previous_destination;
        if (sub_failure) { return sub_failure; }
        neo_finish_returns(jit,first_return);
        if (result_kind && (!NEO_MACHINE(jit,GUARD_EQUAL,result_record,result_kind,result_kind,NEO_STACK) ||
            !neo_emit_text_copy(jit,NEO_RECURSION_RESULT*4u,result_record))) { return "code limit exceeded"; }
        if (!NEO_MACHINE(jit,STORE_LOCAL,NEO_MAX_ARGUMENTS*4u+4u) ||
            !NEO_MACHINE(jit,LOAD_LOCAL,NEO_MAX_ARGUMENTS*4u) ||
            !NEO_MACHINE(jit,STORE_VALUE,rec_base) ||
            !NEO_MACHINE(jit,RESTORE_ACTIVATION,rec_base) ||
            !NEO_MACHINE(jit,LOAD_LOCAL,NEO_MAX_ARGUMENTS*4u+4u) ||
            !NEO_MACHINE(jit,SUB_RETURN,NEO_STACK)) {
            return "code limit exceeded";
        }
    }
    size_t overflow=jit->length;
    if (!NEO_MACHINE(jit,FAIL,0,NEO_STACK)) { return "code limit exceeded"; }
    for (size_t i=0; i<jit->jumps; ++i) {
        neo_patch_branch(jit,jit->overflow[i],overflow);
    }
    for (size_t i=0; i<jit->sub_reloc_count; ++i) {
        neo_patch_branch(jit,jit->sub_relocs[i],jit->sub_offsets[jit->sub_reloc_targets[i]]);
    }
    if (jit->sub_count) {
        size_t words=(jit->record_count-jit->persistent_records)*NEO_TEXT_WORDS;
        if (words) {
            size_t capacity=(NEO_ACTIVATION_BYTES/sizeof(int32_t))/words;
            if (!capacity) { return "recursive activation exceeds capacity"; }
            jit->activation_depth=capacity<NEO_RECURSION_LIMIT ? capacity : NEO_RECURSION_LIMIT;
            jit->activation_words=words*jit->activation_depth;
        }
    }
    jit->records_locked=true;
    return jit->code_failed ? "invalid native relocation or value map" : NULL;
}

typedef struct {
    neo_trace_sink *sink;
    void *context;
    neo_trace_event root;
} neo_trace_request;
static bool neo_format_f64_vector(const int32_t *record, char output[NEO_VALUE_CAPACITY]) {
    if (record[1]<0 || record[1]>NEO_VECTOR_LIMIT) { return false; }
    size_t length=2;
    memcpy(output,"~[",3);
    for (int32_t i=0; i<record[1]; ++i) {
        double value;
        memcpy(&value,record+2+(size_t)i*2,sizeof(value));
        if (!isfinite(value)) { return false; }
        int written=snprintf(output+length,NEO_VALUE_CAPACITY-length,"%s%.17g",i ? ", " : "",value);
        if (written<0 || (size_t)written>=NEO_VALUE_CAPACITY-length) { return false; }
        length+=(size_t)written;
    }
    if (length+1>=NEO_VALUE_CAPACITY) { return false; }
    output[length++]=']';
    output[length]=0;
    return true;
}

/* Native constructors produce raw values. At the worker boundary we encode
   those values for snapshots, source views and the public message interface.
   This is serialization only: no graph expression is evaluated here. Bounds
   are checked before reading any element supplied by the worker. */
static bool neo_format_constructed_value(int32_t *record,int32_t kind) {
    char *token=(char *)record+NEO_TEXT_TOKEN_OFFSET;

    if (*token || (kind!=2 && kind!=3)) { return true; }

    bool binary=kind==2;
    int32_t limit=binary ? (NEO_VALUE_CAPACITY-2)/2 : NEO_VECTOR_LIMIT;
    if (record[1]<0 || record[1]>limit) { return false; }

    size_t used=1;
    token[0]=binary ? '#' : '[';

    for (int32_t i=0; i<record[1]; ++i) {
        int written;
        if (binary) {
            const unsigned char *bytes=(const unsigned char *)(record+2);
            written=snprintf(token+used,NEO_VALUE_CAPACITY-used,"%02x",bytes[i]);
        } else {
            written=snprintf(token+used,NEO_VALUE_CAPACITY-used,"%s%" PRId32,
                             i ? ", " : "",record[2+i]);
        }

        if (written<0 || (size_t)written>=NEO_VALUE_CAPACITY-used) { return false; }
        used+=(size_t)written;
    }

    if (!binary) {
        /* snprintf leaves a terminator, but a vector still needs its closing
           bracket as well. Do not consume the final byte and write past it. */
        if (used+1u>=NEO_VALUE_CAPACITY) { return false; }
        token[used++]=']';
    }
    token[used]=0;
    return true;
}

static bool neo_valid_text_record(const neo_jit *jit, const int32_t *record, char kind, int32_t marker) {
    const char *literal=(const char *)record+NEO_TEXT_TOKEN_OFFSET;
    if (kind=='d') {
        char formatted[NEO_VALUE_CAPACITY];
        return record[0]==marker && neo_format_f64_vector(record,formatted);
    }
    if (kind=='~' && literal[1]!='[') {
        double value;
        memcpy(&value,record+2,sizeof(value));
        return record[0]==marker && isfinite(value);
    }
    if (kind=='@') {
        return record[0]==marker && *literal=='@' && memchr(literal,0,64) &&
            record[1]>0 && (size_t)record[1]==neo_object(jit,literal+1);
    }
    size_t bytes;
    return record[0]==marker && memchr(literal,0,NEO_TEXT_RESULT_CAPACITY) &&
        (kind=='d' || kind=='~' ? neo_f64_vector_literal(&literal,&bytes,NULL) :
         kind=='[' ? neo_vector_literal(&literal,&bytes,NULL) :
         neo_sequence_literal(&literal,&bytes,kind=='#')) && !*literal &&
        (int32_t)bytes==record[1];
}
typedef struct {
    char *values[NEO_CELLS];
    size_t lengths[NEO_CELLS],bytes;
} neo_value_plan;

static const char *neo_pending_value(const neo_jit *jit,size_t slot,const int32_t *record,
                                     char formatted[NEO_VALUE_CAPACITY]) {
    const char *kind=neo_live_text(jit,slot);
    if (kind[0]=='~' && kind[1]=='[') {
        neo_format_f64_vector(record,formatted);
        return formatted;
    }
    if (kind[0]=='~') {
        double number;
        memcpy(&number,record+2,sizeof(number));
        snprintf(formatted,NEO_VALUE_CAPACITY,"~%.17g",number);
        return formatted;
    }
    return (const char *)record+NEO_TEXT_TOKEN_OFFSET;
}

/* Compute the entire final charge before allocating, so a growing slot can
   share a transaction with a shrinking one regardless of source order. Nothing
   is published until every replacement has been allocated successfully. */
static const char *neo_plan_values(neo_jit *jit,const int32_t *pending,neo_value_plan *plan) {
    plan->bytes=jit->live_value_bytes;
    for (size_t slot=1; slot<=jit->count; ++slot) {
        if (!neo_live_text(jit,slot)[0]) { continue; }
        const int32_t *record=pending+neo_text_record(jit,slot)/4u;
        if (!record[0]) { continue; }
        char formatted[NEO_VALUE_CAPACITY];
        const char *value=neo_pending_value(jit,slot,record,formatted);
        plan->lengths[slot]=strlen(value)+1u;
        plan->bytes-=strlen(jit->text_slots[slot])+1u;
        plan->bytes+=plan->lengths[slot];
    }
    if (plan->bytes>jit->live_value_limit) { return "live value memory limit exceeded"; }

    for (size_t slot=1; slot<=jit->count; ++slot) {
        if (!plan->lengths[slot]) { continue; }
        char formatted[NEO_VALUE_CAPACITY];
        const int32_t *record=pending+neo_text_record(jit,slot)/4u;
        const char *value=neo_pending_value(jit,slot,record,formatted);
        plan->values[slot]=neo_jit_malloc(jit,plan->lengths[slot]);
        if (!plan->values[slot]) { return neo_memory_failure(jit); }
        memcpy(plan->values[slot],value,plan->lengths[slot]);
    }
    return NULL;
}

static void neo_commit_values(neo_jit *jit,const int32_t *pending,neo_value_plan *plan) {
    for (size_t slot=1; slot<=jit->count; ++slot) {
        if (!plan->values[slot]) { continue; }
        neo_jit_free(jit->text_slots[slot]);
        jit->text_slots[slot]=plan->values[slot];
        plan->values[slot]=NULL;
    }
    jit->live_value_bytes=plan->bytes;
    memcpy(jit->slots,pending,sizeof(jit->slots));
    jit->slots[0]=0;
}
static const char *neo_execute_frame(neo_jit *jit, size_t body, size_t receiver,
                               const neo_code_platform *platform, int32_t *result,
                               size_t parameters, const int32_t *arguments, size_t count,
                               const neo_trace_request *trace, int32_t *pending,neo_value_plan *value_plan) {
    (void)body; (void)receiver; (void)parameters;
    const char *failure=NULL;
    memcpy(pending,jit->slots,sizeof(jit->slots));
    for (size_t slot=1; slot<=jit->count; ++slot) {
        if (!neo_live_text(jit,slot)[0]) { continue; }
        int32_t *record=pending+neo_text_record(jit,slot)/4u;
        const char *literal=neo_live_text(jit,slot);
        const char *decoded=literal+1;
        size_t length;
        bool binary=*literal=='#';
        if (literal[0]=='~' && literal[1]=='[') {
            double values[NEO_VECTOR_LIMIT];
            if (!neo_f64_vector_literal(&literal,&length,values) || *literal) {
                return "invalid live binary64 vector";
            }
            memcpy(record+2,values,length*sizeof(*values));
        } else if (*literal=='~') {
            double number;
            if (!neo_f64_literal(&literal,&number) || *literal) { return "invalid live binary64"; }
            memcpy(record+2,&number,sizeof(number));
            length=0;
        } else if (*literal=='@') {
            length=neo_object(jit,literal+1);
            if (!length) { return "invalid live reference"; }
        } else if (*literal=='[') {
            if (!neo_vector_literal(&literal,&length,record+2)) { return "invalid live vector"; }
        } else {
            if (!neo_sequence_literal(&literal,&length,binary)) { return "invalid live sequence"; }
            unsigned char *bytes=(unsigned char *)(record+2);
            for (size_t i=0; i<length; ++i) { bytes[i]=neo_sequence_byte(&decoded,binary); }
        }
        record[1]=(int32_t)length;
        strcpy((char *)record+NEO_TEXT_TOKEN_OFFSET,neo_live_text(jit,slot));
    }
    pending[0]=jit->document && (jit->document_rights & NEO_DOCUMENT_READ) ? *jit->document : 0;
    for (size_t i=0; i<jit->argument_count; ++i) {
        int32_t *record=pending+neo_text_record(jit,NEO_ARG_TEXT+i)/4u;
        const char *literal=jit->arguments[i], *end=literal; size_t length=0;
        if (!neo_text_literal(&end,&length) || *end) { return "invalid granted argument"; }
        record[0]=1; record[1]=(int32_t)length;
        const char *decoded=literal+1;
        for (size_t byte=0; byte<length; ++byte) { ((unsigned char *)(record+2))[byte]=neo_text_byte(&decoded); }
        strcpy((char *)record+NEO_TEXT_TOKEN_OFFSET,literal);
    }
    pending[NEO_WRITE_MARK]=0;
    /* Descriptors are host-generated, never image pointers or writable slots.
       Native prologues check depth before indexing the budgeted activation tail. */
    pending[NEO_RECURSION_CONTROL+1]=(int32_t)((NEO_TEXT_BASE+jit->persistent_records*NEO_TEXT_WORDS)*4u);
    pending[NEO_RECURSION_CONTROL+2]=(int32_t)((jit->record_count-jit->persistent_records)*NEO_TEXT_WORDS*4u);
    pending[NEO_RECURSION_CONTROL+3]=(int32_t)((NEO_TEXT_BASE+jit->record_count*NEO_TEXT_WORDS)*4u);
    pending[NEO_RECURSION_CONTROL+4]=(int32_t)jit->activation_depth;
    if (count) { memcpy(pending+NEO_ARGUMENT,arguments,count*sizeof(*arguments)); }
    int64_t value;
    if (jit->code_failed) { return "invalid value record map"; }
    failure=platform->execute(jit->code,jit->length,pending,neo_frame_words(jit),&value);
    if (failure) { return failure; }
    if (value==INT64_MIN+1) { return "nested handler did not return text"; }
    if (value==INT64_MIN+2) { return "nested handler did not return bytes"; }
    if (value==INT64_MIN+3) { return "nested call did not return a vector"; }
    if (value==INT64_MIN+4) { return "nested call did not return a reference"; }
    if (value==INT64_MIN+5) { return "nested call did not return binary64"; }
    if (value==INT64_MIN+6) { return "binary64 vector index out of bounds"; }
    if (value==INT64_MIN+7) { return "nested call did not return a binary64 vector"; }
    if (value==INT64_MIN+8) { return "runtime receiver does not implement the message"; }
    if (value==INT64_MIN+9) { return "one lifecycle operation is supported per send"; }
    if (value==INT64_MIN+10) { return "scheduled message batch limit exceeded"; }
    if (value==INT64_MIN+11) { return "program argument index out of bounds"; }
    if (value==INT64_MIN+12) { return "sequence value capacity exceeded"; }
    if (value==INT64_MIN+13) { return "sequence index out of bounds"; }
    if (value==INT64_MIN+14) { return "byte value out of bounds"; }
    if (value==INT64_MIN+15) { return "contract predicate failed"; }
    if (value==INT64_MIN+16) { return "non-finite binary64 result"; }
    if (value==INT64_MIN+17) { return "recursion depth limit exceeded"; }
    bool overflow=value==INT64_MIN;
    /* Do not publish writes, I/O or callbacks until every constructed value
       has a bounded, canonical external representation. A failed conversion
       leaves the live session untouched along with other send failures. */
    for (size_t i=0; i<jit->record_count; ++i) {
        int32_t *record=pending+NEO_TEXT_BASE+i*NEO_TEXT_WORDS;
        if (!neo_format_constructed_value(record,record[0])) {
            return "invalid constructed value";
        }
    }

    /* Slot writes use marker 1 for every rich kind. Their declared live kind
       supplies the serialization shape; it never comes from worker pointers. */
    for (size_t slot=1; slot<=jit->count; ++slot) {
        char kind=neo_live_text(jit,slot)[0];
        if (kind!='#' && kind!='[') { continue; }

        int32_t *record=pending+neo_text_record(jit,slot)/4u;
        if (record[0]==1 && !neo_format_constructed_value(record,kind=='#' ? 2 : 3)) {
            return "invalid constructed slot value";
        }
    }

    if (!overflow && (value<INT32_MIN || value>INT32_MAX ||
        (pending[NEO_WRITE_MARK]!=0 && pending[NEO_WRITE_MARK]!=1))) {
        return "invalid native result";
    }
    const int32_t *text_result=pending+neo_text_record(jit,NEO_TEXT_RESULT)/4u;
    double floating_result=0;
    if (!overflow) {
        int32_t marker=text_result[0];
        char kind=marker==7 ? 'd' : marker==5 ? 'f' : marker==4 ? '@' : marker==3 ? '[' :
            marker==2 ? '#' : marker==1 ? '"' : 0;
        if (kind=='f') {
            memcpy(&floating_result,text_result+2,sizeof(floating_result));
        } else if (marker && (!kind || !neo_valid_text_record(jit,text_result,kind,marker))) {
            return "invalid native sequence result";
        }
        if (kind && !jit->text_result) {
            if (kind=='d') { return "handler returned a binary64 vector; use receive-f64-vector"; }
            if (kind=='f') { return "handler returned binary64; use receive-f64"; }
            if (kind=='[') { return "handler returned a vector; use receive-vector"; }
            if (kind=='@') { return "handler returned a reference; use receive-ref"; }
            return kind=='#' ? "handler returned bytes; use receive-bytes" :
                "handler returned text; use receive-text";
        }
        if (jit->text_result && kind!=jit->receive_kind) {
            if (jit->receive_kind=='d') { return "handler did not return a binary64 vector"; }
            if (jit->receive_kind=='f') { return "handler did not return binary64"; }
            if (jit->receive_kind=='[') { return "handler did not return a vector"; }
            if (jit->receive_kind=='@') { return "handler did not return a reference"; }
            return jit->receive_kind=='#' ? "handler did not return bytes" : "handler did not return text";
        }
        for (size_t slot=1; slot<=jit->count; ++slot) {
            if (!neo_live_text(jit,slot)[0]) { continue; }
            const int32_t *record=pending+neo_text_record(jit,slot)/4u;
            if (!record[0]) { continue; }
            if (neo_live_text(jit,slot)[0]=='@' && record[0]) {
                const char *reference=(const char *)record+NEO_TEXT_TOKEN_OFFSET;
                size_t owner=0;
                for (size_t object=jit->objects; object; object=jit->cells[object].next) {
                    size_t label=jit->cells[jit->cells[object].child].next;
                    for (size_t item=jit->cells[label].next; item; item=jit->cells[item].next) {
                        if (item==slot) { owner=object; break; }
                    }
                    if (owner) { break; }
                }
                if (!memchr(reference,0,64) || !neo_same_package(jit,owner,neo_object(jit,reference+1))) {
                    return "reference write crosses package boundary";
                }
            }
            if (!neo_valid_text_record(jit,record,
                neo_live_text(jit,slot)[0]=='~' && neo_live_text(jit,slot)[1]=='[' ?
                'd' : neo_live_text(jit,slot)[0],1)) {
                return "invalid native sequence write";
            }
        }
    }
    if (!overflow) {
        failure=neo_plan_values(jit,pending,value_plan);
        if (failure) { return failure; }
    }
    neo_jit *replacement=NULL;
    int32_t request=pending[NEO_LIFECYCLE];
    if (!overflow && request) {
        if (jit->text_argument) { return "lifecycle operations require an integer-argument send"; }
        if (request<1 || (size_t)request>jit->count) { return "invalid lifecycle request"; }
        size_t op=jit->cells[request].child, target=jit->cells[op].next;
        size_t name=jit->cells[target].next;
        bool clone=neo_is(jit,op,"clone");
        if (!clone && !neo_is(jit,op,"delete")) { return "invalid lifecycle request"; }
        int32_t target_id=pending[NEO_LIFECYCLE+1];
        if (target_id<1 || (size_t)target_id>jit->count) { return "invalid lifecycle target"; }
        const char *target_name=neo_object_name(jit,(size_t)target_id);
        if (neo_object(jit,target_name)!=(size_t)target_id) { return "invalid lifecycle target"; }
        replacement=neo_session_duplicate(jit);
        if (!replacement) { return neo_memory_failure(jit); }

        neo_commit_values(replacement,pending,value_plan);
        failure=clone ? neo_session_clone(&replacement,jit->revision,target_name,jit->cells[name].atom) :
            neo_session_delete(&replacement,jit->revision,target_name);
        if (failure) { neo_session_release(replacement); return failure; }
    }
    int32_t deferred_count=pending[NEO_DEFERRED_BASE];
    if (deferred_count<0 || deferred_count>NEO_DEFERRED_LIMIT) { neo_session_release(replacement); return "invalid scheduled batch"; }
    bool durable_write=!overflow && jit->document && jit->document_sink && pending[NEO_WRITE_MARK];
    if (durable_write && (deferred_count || replacement)) {
        neo_session_release(replacement);
        return "durable writes and other external effects require separate sends";
    }
    if (durable_write) {
        failure=jit->document_sink(jit->document_context,pending[0]);
        if (failure) { return failure; }
    }
    if (trace) {
        int32_t count_events=pending[NEO_TRACE_COUNT];
        if (count_events<0 || count_events>NEO_TRACE_LIMIT) { neo_session_release(replacement); return "invalid native trace"; }
        for (int32_t i=0; i<count_events; ++i) {
            int32_t site=pending[NEO_TRACE_BASE+2u*(size_t)i];
            if (site<1 || (size_t)site>jit->trace_count) { neo_session_release(replacement); return "invalid native trace"; }
        }
    }
    if (!overflow && deferred_count) {
        if (replacement) { neo_session_release(replacement); return "scheduling and lifecycle changes require separate sends"; }
        neo_deferred requests[NEO_DEFERRED_LIMIT];
        neo_buffer_command buffer[NEO_DEFERRED_LIMIT];
        neo_io_message io[NEO_DEFERRED_LIMIT];
        size_t messages=0, commands=0, operations=0;
        for (int32_t i=0; i<deferred_count; ++i) {
            const int32_t *record=pending+NEO_DEFERRED_BASE+1u+(size_t)i*8u;
            if (record[0]<1 || (size_t)record[0]>jit->count || record[1]<1 ||
                (size_t)record[1]>jit->count || record[2]<0 || record[3]<0 || record[3]>NEO_MAX_ARGUMENTS) {
                return "invalid scheduled message";
            }
            size_t operation=jit->cells[record[0]].child;
            bool store_read=neo_is(jit,operation,"store-read"), store_write=neo_is(jit,operation,"store-write");
            bool store_delete=neo_is(jit,operation,"store-delete"), store_list=neo_is(jit,operation,"store-list");
            bool store=store_read || store_write || store_delete || store_list;
            bool write=store_write || store_delete || neo_is(jit,operation,"io-write");
            if (store || write || neo_is(jit,operation,"io-read")) {
                if (!jit->io) { return "I/O service unavailable"; }
                size_t channel=jit->cells[operation].next;
                size_t target=jit->cells[channel].next, selector=jit->cells[target].next;
                size_t key=0;
                if (store && !store_list) {
                    key=target; target=jit->cells[key].next;
                    if (store_write || store_delete) { target=jit->cells[target].next; }
                    selector=jit->cells[target].next;
                }
                const char *package=neo_package(jit,(size_t)record[1]);
                neo_io_message *message=&io[operations++];
                *message=(neo_io_message){.package=package,.channel=jit->cells[channel].atom,
                    .object=neo_object_name(jit,(size_t)record[1]),.selector=jit->cells[selector].atom,.write=write,
                    .store=store_read ? NEO_STORE_READ : store_write ? NEO_STORE_REPLACE : store_delete ? NEO_STORE_DELETE : store_list ? NEO_STORE_LIST : NEO_STORE_NONE,
                    .key=key ? jit->cells[key].atom : NULL};
                if (store_write || store_delete) {
                    if (record[5]<0) { return "negative store revision"; }
                    message->expected=(uint64_t)record[5];
                }
                if (store_delete) { message->length=0; }
                else if (!write) {
                    if (record[4]<0 || record[4]>NEO_IO_BYTES) { return "I/O read exceeds current byte-value limit"; }
                    message->length=(size_t)record[4];
                } else {
                    const int32_t *payload=pending+neo_text_record(jit,NEO_IO_TEXT+(size_t)i)/4u;
                    const char *literal=(const char *)payload+NEO_TEXT_TOKEN_OFFSET, *end=literal;
                    bool binary=record[4]=='#'; size_t length=0;
                    if ((record[4]!='"' && !binary) || !memchr(literal,0,NEO_VALUE_CAPACITY) ||
                        !neo_sequence_literal(&end,&length,binary) || *end || length>sizeof(message->bytes) ||
                        payload[1]!=(int32_t)length) { return "invalid staged I/O payload"; }
                    message->length=length; const char *decoded=literal+1;
                    for (size_t byte=0; byte<length; ++byte) { message->bytes[byte]=neo_sequence_byte(&decoded,binary); }
                }
                continue;
            }
            bool fill=neo_is(jit,operation,"buffer-fill"), present=neo_is(jit,operation,"buffer-present");
            if (fill || present) {
                if (!jit->buffer || strcmp(neo_package(jit,(size_t)record[1]),jit->buffer_package)) { return "buffer access denied"; }
                if (record[3]!=(fill ? 3 : 0)) { return "invalid buffer command"; }
                buffer[commands++]=(neo_buffer_command){present,record[4],record[5],record[6]};
                continue;
            }
            bool after=neo_is(jit,operation,"after");
            if (!after && !neo_is(jit,operation,"post")) { return "invalid scheduled operation"; }
            size_t target=jit->cells[operation].next;
            if (after) { target=jit->cells[target].next; }
            size_t selector=jit->cells[target].next;
            requests[messages]=(neo_deferred){neo_object_name(jit,(size_t)record[1]),jit->cells[selector].atom,
                                      (uint32_t)record[2],{0},(size_t)record[3]};
            if (neo_object(jit,requests[messages].object)!=(size_t)record[1]) { return "invalid scheduled target"; }
            memcpy(requests[messages].arguments,record+4,requests[messages].count*sizeof(int32_t));
            ++messages;
        }
        if (messages && commands) { return "buffer publication and message scheduling require separate sends"; }
        if (operations && (messages || commands)) { return "I/O and other external effects require separate sends"; }
        if (messages && !jit->schedule) { return "scheduling service unavailable"; }
        failure=operations ? jit->io(jit->io_context,jit->revision,io,operations) :
            commands ? jit->buffer(jit->buffer_context,buffer,commands) :
            jit->schedule(jit->schedule_context,jit->revision,requests,messages);
        if (failure) { return failure; }
    }
    if (trace) {
        trace->sink(&trace->root,trace->context);
        int32_t count_events=pending[NEO_TRACE_COUNT];
        if (count_events<0 || count_events>NEO_TRACE_LIMIT) { neo_session_release(replacement); return "invalid native trace"; }
        for (int32_t i=0; i<count_events; ++i) {
            size_t offset=NEO_TRACE_BASE+2u*(size_t)i;
            int32_t site=pending[offset];
            if (site<1 || (size_t)site>jit->trace_count) { neo_session_release(replacement); return "invalid native trace"; }
        }
        for (int32_t i=0; i<count_events; ++i) {
            size_t offset=NEO_TRACE_BASE+2u*(size_t)i;
            neo_trace_event event=jit->trace[(size_t)pending[offset]-1u];
            event.value=pending[offset+1];
            event.committed=!overflow;
            trace->sink(&event,trace->context);
        }
        if (count_events==NEO_TRACE_LIMIT) {
            neo_trace_event limit={.kind=NEO_TRACE_LIMIT_REACHED};
            trace->sink(&limit,trace->context);
        }
    }
    if (overflow) { return "integer overflow"; }
    if (!replacement) { neo_commit_values(jit,pending,value_plan); }
    if (jit->document && (jit->document_rights & NEO_DOCUMENT_WRITE) && pending[NEO_WRITE_MARK]) {
        *jit->document=pending[0];
    }
    pending[0]=0;
    memcpy(jit->slots,pending,sizeof(jit->slots));
    if (jit->text_result) {
        if (jit->receive_kind=='f') {
            snprintf(jit->text_result,NEO_TEXT_RESULT_CAPACITY,"%.17g",floating_result);
        } else if (jit->receive_kind=='d') {
            neo_format_f64_vector(text_result,jit->text_result);
        } else {
            strcpy(jit->text_result,(const char *)text_result+NEO_TEXT_TOKEN_OFFSET);
        }
    }
    if (replacement) {
        replacement->text_result=jit->text_result;
        replacement->text_argument=jit->text_argument;
        replacement->receive_kind=jit->receive_kind;
        neo_session_adopt(jit,replacement);
    }
    *result=(int32_t)value;
    return NULL;
}

static const char *neo_execute_body(neo_jit *jit, size_t body, size_t receiver,
                               const neo_code_platform *platform, int32_t *result,
                               size_t parameters, const int32_t *arguments, size_t count,
                               const neo_trace_request *trace) {
    /* Current slot writes preserve declared kinds. If kind-changing writes are
       added, their type dependencies must invalidate this prepared body too.
       Temporary literal arguments are deliberately never reused. */
    neo_compile_key key={jit->revision,body,receiver,parameters,count,jit->document_rights,
                         jit->receive_kind,trace!=NULL};
    bool reusable=!jit->text_argument && !jit->checking;
    bool hit=reusable && ((jit->prepared_valid && !jit->code_failed &&
        neo_compile_key_equal(&jit->prepared_key,&key)) || neo_prepared_restore(jit,&key));

    const char *failure=NULL;
    if (hit) {
        if (jit->cache_hits<UINT64_MAX) { ++jit->cache_hits; }
    } else {
        jit->tracing=trace!=NULL;
        failure=neo_prepare(jit,body,receiver,jit->document_rights,parameters,count);
        if (!failure && !jit->text_argument && !jit->checking) {
            jit->prepared_key=key;
            jit->prepared_valid=true;
            neo_prepared_remember(jit,&key);
        }
    }
    jit->tracing=false;
    if (failure) { return failure; }
    size_t words=neo_frame_words(jit);
    int32_t *pending=neo_jit_calloc(jit,words,sizeof(*pending));
    neo_value_plan *values=pending ? neo_jit_calloc(jit,1,sizeof(*values)) : NULL;
    if (!pending || !values) {
        neo_jit_free(pending);
        neo_jit_free(values);
        return neo_memory_failure(jit);
    }
    failure=neo_execute_frame(jit,body,receiver,platform,result,parameters,arguments,count,trace,pending,values);
    /* Every early failure comes back here, including denied external effects
       and partially allocated plans. Committed pointers have been consumed. */
    for (size_t slot=0; slot<NEO_CELLS; ++slot) { neo_jit_free(values->values[slot]); }
    neo_jit_free(values);
    neo_jit_free(pending);
    return failure;
}

/* Pin the live graph and policy for the whole send, including preparation and
   effect callbacks. Internal detached candidates are independently inactive.
   This enforces serialized activations; it is not a cross-thread mutex. */
static const char *neo_execute(neo_jit *jit,size_t body,size_t receiver,
                               const neo_code_platform *platform,int32_t *result,
                               size_t parameters,const int32_t *arguments,size_t count,
                               const neo_trace_request *trace) {
    if (jit->executing) { return "session is executing"; }
    jit->executing=true;
    const char *failure=neo_execute_body(jit,body,receiver,platform,result,parameters,arguments,count,trace);
    jit->executing=false;
    return failure;
}

static const char *neo_load_graph(neo_jit *jit, const char *source, size_t *root_id, size_t *body) {
    jit->cursor=source;
    jit->parse_failure=NULL;
    size_t root=neo_parse(jit,0);
    if (jit->parse_failure) { return jit->parse_failure; }
    neo_skip(jit);
    size_t tag=jit->cells[root].child, version=jit->cells[tag].next;
    size_t entry=jit->cells[version].next, kind=jit->cells[entry].child;
    size_t receiver=jit->cells[kind].next, selector=jit->cells[receiver].next;
    jit->objects=jit->cells[entry].next;
    if (!root || *jit->cursor || !neo_is(jit,tag,"warp") || !neo_is(jit,version,"1") ||
        !neo_is(jit,kind,"entry") || !receiver || !selector || jit->cells[selector].next ||
        !neo_validate(jit)) { return "invalid Warp image"; }
    size_t object=neo_object(jit,jit->cells[receiver].atom);
    jit->receiver=object;
    size_t handler=neo_behavior(jit,object,"handler",jit->cells[selector].atom,NULL);
    if (!handler) { return "unresolved entry"; }
    size_t label=jit->cells[jit->cells[handler].child].next;
    for (size_t id=jit->objects; id; id=jit->cells[id].next) {
        size_t name=jit->cells[jit->cells[id].child].next;
        for (size_t slot=jit->cells[name].next; slot; slot=jit->cells[slot].next) {
            size_t slot_tag=jit->cells[slot].child;
            if (!neo_is(jit,slot_tag,"slot")) { continue; }
            size_t value=jit->cells[jit->cells[slot_tag].next].next;
            const char *literal=neo_slot_literal(jit,slot);
            if (literal) {
                if (*literal=='@' && (!neo_object(jit,literal+1) ||
                    !neo_same_package(jit,id,neo_object(jit,literal+1)))) {
                    return "unresolved reference slot initializer";
                }
                const char *failure=neo_store_owned_value(jit,slot,literal);
                if (failure) { return failure; }
                continue;
            }
            const char *failure=neo_integer(jit->cells[value].atom,&jit->slots[slot]);
            if (failure) { return failure; }
        }
    }
    jit->cursor=NULL;
    if (jit->cells[jit->cells[label].next].next) { return "entry must take no arguments"; }
    *root_id=root;
    *body=jit->cells[label].next;
    return NULL;
}

static bool neo_serialize_cell(const neo_jit *jit, size_t id, char *text, size_t capacity,
                               size_t *length, int live_depth) {
    const neo_cell *cell=&jit->cells[id];
    if (!cell->child) {
        size_t bytes=strlen(cell->atom);
        if (bytes>=capacity-*length) { return false; }
        memcpy(text+*length,cell->atom,bytes);
        *length+=bytes;
        return true;
    }
    if (*length+1>=capacity) { return false; }
    text[(*length)++]='(';
    size_t tag=cell->child;
    size_t slot_value=live_depth==0 && neo_is(jit,tag,"slot") ?
        jit->cells[jit->cells[tag].next].next : 0;
    for (size_t child=cell->child; child; child=jit->cells[child].next) {
        if (child!=cell->child) {
            if (*length+1>=capacity) { return false; }
            text[(*length)++]=' ';
        }
        if (child==slot_value) {
            int written=neo_live_text(jit,id)[0] ?
                snprintf(text+*length,capacity-*length,"%s",neo_live_text(jit,id)) :
                snprintf(text+*length,capacity-*length,"%" PRId32,jit->slots[id]);
            if (written<0 || (size_t)written>=capacity-*length) { return false; }
            *length+=(size_t)written;
        } else if (!neo_serialize_cell(jit,child,text,capacity,length,live_depth-1)) { return false; }
    }
    if (*length+1>=capacity) { return false; }
    text[(*length)++]=')';
    return true;
}

static bool neo_same_graph(const neo_jit *first, const neo_jit *second) {
    if (first->count!=second->count || first->objects!=second->objects) { return false; }
    for (size_t i=1; i<=first->count; ++i) {
        const neo_cell *a=&first->cells[i], *b=&second->cells[i];
        if (a->child!=b->child || a->next!=b->next || strcmp(a->atom,b->atom)) { return false; }
    }
    return true;
}

const char *neo_run(const char *source, const neo_code_platform *platform, int32_t *result) {
    neo_jit *jit=neo_session_create(NULL);
    if (!jit) { return "out of memory"; }
    size_t root,body;
    const char *failure=neo_load_graph(jit,source,&root,&body);
    if (!failure) { failure=neo_execute(jit,body,jit->receiver,platform,result,0,NULL,0,NULL); }
    neo_session_release(jit);
    return failure;
}

const char *neo_roundtrip(const char *source, const neo_code_platform *platform, int32_t *result) {
    neo_jit *before=neo_session_create(NULL);
    neo_jit *after=before ? neo_session_create(before->memory) : NULL;
    char *serialized=after ? neo_jit_malloc(before,NEO_BYTES) : NULL;
    const char *failure="out of memory";
    if (before && after && serialized) {
        size_t root,body,length=0;
        failure=neo_load_graph(before,source,&root,&body);
        if (!failure && !neo_serialize_cell(before,root,serialized,NEO_BYTES,&length,-1)) {
            failure="serialized Warp image exceeds limit";
        }
        if (!failure) {
            serialized[length]=0;
            failure=neo_load_graph(after,serialized,&root,&body);
        }
        if (!failure && !neo_same_graph(before,after)) { failure="Warp round trip changed the graph"; }
        if (!failure) { failure=neo_execute(after,body,after->receiver,platform,result,0,NULL,0,NULL); }
    }
    neo_jit_free(serialized);
    neo_session_release(after);
    neo_session_release(before);
    return failure;
}

static const char *neo_session_open_limited(const char *source,neo_session **session,size_t limit,size_t source_limit,
                                           neo_memory_budget *memory) {
    neo_jit *jit=neo_session_create(memory);
    if (!jit) { return memory && memory->failure ? memory->failure : "out of memory"; }
    jit->live_value_limit=limit;
    jit->source_atom_limit=source_limit;
    const char *failure=neo_load_graph(jit,source,&jit->root,&jit->entry);
        if (!failure) {
        jit->checking=true;
        failure=neo_prepare(jit,jit->entry,jit->receiver,NEO_DOCUMENT_READ|NEO_DOCUMENT_WRITE,0,0);
        jit->checking=false;
    }
    if (failure) { neo_session_release(jit); return failure; }
    jit->revision=1;
    *session=jit;
    return NULL;
}
const char *neo_session_open(const char *source,neo_session **session) {
    return neo_session_open_limited(source,session,NEO_CELLS*NEO_VALUE_CAPACITY,NEO_CELLS*NEO_VALUE_CAPACITY,NULL);
}

const char *neo_session_source_limit(neo_session *session,size_t bytes) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    if (bytes>NEO_CELLS*NEO_VALUE_CAPACITY) { return "source atom limit exceeds VM capacity"; }
    if (bytes<session->source_atom_bytes) { return "source atom limit below current usage"; }
    session->source_atom_limit=bytes;
    return NULL;
}

const char *neo_session_value_limit(neo_session *session,size_t bytes) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    if (bytes>NEO_CELLS*NEO_VALUE_CAPACITY) { return "live value limit exceeds VM capacity"; }
    if (bytes<session->live_value_bytes) { return "live value limit below current usage"; }
    session->live_value_limit=bytes;
    return NULL;
}

void neo_session_compilation_info(const neo_session *session,neo_compilation_info *info) {
    *info=(neo_compilation_info){session->count,session->record_count,
        neo_frame_words(session),session->length,
        session->live_value_bytes,session->live_value_limit,
        session->source_atom_bytes,session->source_atom_limit,
        session->compile_attempts,session->cache_hits,
        session->memory->used,session->memory->peak,session->memory->limit,
        session->activation_words,session->activation_words ? session->activation_depth : 0};
}

const char *neo_session_memory_limit(neo_session *session,size_t bytes) {
    if (session->executing) { return "session is executing"; }
    /* Unlike a graph policy edit, this is shared host accounting. Validate
       before evicting templates so a rejected request leaves usage intact. */
    if (bytes>NEO_MEMORY_MAX) { return "runtime memory limit exceeds VM capacity"; }
    if (bytes<session->memory->used) { return "runtime memory limit below current usage"; }
    neo_prepared_clear(session);
    session->memory->limit=bytes;
    return NULL;
}

const char *neo_session_close(neo_session *session) {
    if (session && session->executing) { return "session is executing"; }
    neo_session_release(session);
    return NULL;
}
const char *neo_session_schedule(neo_session *session, neo_deferred_sink *sink, void *context) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    session->schedule=sink;
    session->schedule_context=context;
    return NULL;
}
const char *neo_session_io(neo_session *session, neo_io_sink *sink, void *context) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    session->io=sink; session->io_context=context;
    return NULL;
}
const char *neo_session_arguments(neo_session *session, const char *package, const char *const *arguments, size_t count) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    if (!package || !*package || strlen(package)>=64 || count>NEO_PROGRAM_ARGUMENTS || (count && !arguments)) {
        return "invalid program argument grant";
    }
    for (size_t i=0; i<count; ++i) {
        if (!arguments[i] || strlen(arguments[i])>=NEO_VALUE_CAPACITY) { return "program argument exceeds current text limit"; }
        const char *end=arguments[i]; size_t bytes=0;
        if (!neo_text_literal(&end,&bytes) || *end) { return "expected quoted program arguments"; }
    }
    memset(session->arguments,0,sizeof(session->arguments));
    for (size_t i=0; i<count; ++i) { strcpy(session->arguments[i],arguments[i]); }
    strcpy(session->argument_package,package); session->argument_count=count;
    return NULL;
}
const char *neo_session_grant_buffer(neo_session *session, const char *package, neo_buffer_sink *sink, void *context) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    if (!package || !*package || strlen(package)>=sizeof(session->buffer_package)) { return "invalid buffer package"; }
    strcpy(session->buffer_package,package);
    session->buffer=sink; session->buffer_context=context; return NULL;
}
const char *neo_session_object_package(const neo_session *session, const char *name, char package[64]) {
    size_t object=neo_object(session,name);
    if (!object) { return "unknown object"; }
    strcpy(package,neo_package(session,object)); return NULL;
}

static const char *neo_program_word(const neo_session *session, size_t object, const char *name,
                                    const char *fallback, char output[64]) {
    size_t slot=neo_member(session,object,"slot",name);
    if (!slot) {
        if (!fallback) { return "program has no entry-selector metadata"; }
        strcpy(output,fallback); return NULL;
    }
    const char *literal=neo_live_text(session,slot);
    size_t length=strlen(literal);
    if (length<3 || literal[0]!='"' || literal[length-1]!='"') { return "program metadata must be a text name"; }
    if (length-2>=64) { return "program metadata name exceeds limit"; }
    for (size_t i=1; i+1<length; ++i) {
        unsigned char byte=(unsigned char)literal[i];
        if (byte<=32 || byte>=127 || strchr("\\\"()/",byte)) { return "invalid program metadata name"; }
    }
    memcpy(output,literal+1,length-2); output[length-2]=0;
    return NULL;
}
void neo_session_entry(const neo_session *session, char object[64], char selector[64]) {
    size_t version=session->cells[session->cells[session->root].child].next;
    size_t entry=session->cells[version].next;
    size_t receiver=session->cells[session->cells[entry].child].next;
    strcpy(object,session->cells[receiver].atom);
    strcpy(selector,session->cells[session->cells[receiver].next].atom);
}
const char *neo_session_program_config(const neo_session *session, const char *name, neo_program_config *output) {
    if (!output) { return "missing program configuration output"; }
    *output=(neo_program_config){0};
    size_t object=neo_object(session,name);
    if (!object) { return "unknown program object"; }
    neo_program_config config={0}; char presentation[64], instances[64];
    const char *failure=neo_program_word(session,object,"entry-selector",NULL,config.selector);
    if (!failure) { failure=neo_program_word(session,object,"presentation","internal",presentation); }
    if (!failure) { failure=neo_program_word(session,object,"instances","single",instances); }
    if (failure) { return failure; }
    size_t handler=neo_behavior(session,object,"handler",config.selector,NULL), count=0;
    if (!handler) { return "unresolved program entry"; }
    size_t label=session->cells[session->cells[handler].child].next;
    if (!neo_signature(session,session->cells[label].next,&count) || count) { return "program entry must take no arguments"; }
    if (!strcmp(presentation,"internal")) { config.presentation=NEO_PRESENT_INTERNAL; }
    else if (!strcmp(presentation,"host")) { config.presentation=NEO_PRESENT_HOST; }
    else if (!strcmp(presentation,"headless")) { config.presentation=NEO_PRESENT_HEADLESS; }
    else { return "unknown program presentation"; }
    if (!strcmp(instances,"optional")) { config.multiple_instances=true; }
    else if (strcmp(instances,"single")) { return "unknown program instance policy"; }
    strcpy(config.object,name); strcpy(config.package,neo_package(session,object));
    if (!strcmp(config.package,"root")) { return "program requires an explicit package"; }
    *output=config; return NULL;
}

const char *neo_session_package_image(const neo_session *session, const char *object, char *output, size_t capacity) {
    if (!output || !capacity) { return "missing package output buffer"; }
    output[0]=0;
    neo_program_config config;
    const char *failure=neo_session_program_config(session,object,&config);
    if (failure) { return failure; }
    bool selected[NEO_CELLS]={false}, changed=true;
    for (size_t id=session->objects; id; id=session->cells[id].next) {
        selected[id]=!strcmp(neo_package(session,id),config.package);
    }
    while (changed) {
        changed=false;
        for (size_t id=session->objects; id; id=session->cells[id].next) {
            if (!selected[id]) { continue; }
            size_t label=session->cells[session->cells[id].child].next;
            for (size_t item=session->cells[label].next; item; item=session->cells[item].next) {
                size_t tag=session->cells[item].child;
                if (!neo_is(session,tag,"import")) { continue; }
                neo_import_grant dependency;
                if (!neo_import_binding(session,id,item,&dependency)) { return "invalid package dependency"; }
                size_t target=neo_object(session,dependency.target);
                const char *package=neo_package(session,target);
                /* Unpackaged root objects are not an implicit dependency on
                   the rest of the world. Final validation rejects that export. */
                if (!strcmp(package,"root")) { continue; }
                for (size_t candidate=session->objects; candidate; candidate=session->cells[candidate].next) {
                    if (!selected[candidate] && !strcmp(neo_package(session,candidate),package)) {
                        selected[candidate]=true; changed=true;
                    }
                }
            }
        }
    }
    int written=snprintf(output,capacity,"(warp 1 (entry %s %s)",config.object,config.selector);
    if (written<0 || (size_t)written>=capacity) { output[0]=0; return "package image exceeds limit"; }
    size_t length=(size_t)written;
    for (size_t id=session->objects; id; id=session->cells[id].next) {
        if (!selected[id]) { continue; }
        if (length+1>=capacity) { output[0]=0; return "package image exceeds limit"; }
        output[length++]=' ';
        if (!neo_serialize_cell(session,id,output,capacity,&length,1)) {
            output[0]=0; return "package image exceeds limit";
        }
    }
    if (length+2>capacity) { output[0]=0; return "package image exceeds limit"; }
    output[length++]=')'; output[length]=0;
    neo_session *probe=NULL;
    failure=neo_session_open(output,&probe);
    neo_session_close(probe);
    if (failure) { output[0]=0; return failure; }
    return NULL;
}

const char *neo_session_authorize_import(neo_session *session, const char *object,
                                          const char *alias, bool allow) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    size_t receiver=neo_object(session,object);
    size_t member=neo_member(session,receiver,"import",alias);
    neo_import_grant binding;
    if (!member || !neo_import_binding(session,receiver,member,&binding)) {
        return "unknown package import";
    }
    size_t empty=NEO_IMPORT_GRANTS;
    for (size_t i=0; i<NEO_IMPORT_GRANTS; ++i) {
        neo_import_grant *grant=&session->imports[i];
        if (grant->active && !strcmp(grant->receiver,object) && !strcmp(grant->alias,alias)) {
            if (allow) { *grant=binding; }
            else { grant->active=false; }
            return NULL;
        }
        if (!grant->active) { empty=i; }
    }
    if (!allow) { return NULL; }
    if (empty==NEO_IMPORT_GRANTS) { return "import grant limit exceeded"; }
    session->imports[empty]=binding;
    return NULL;
}

const char *neo_session_grant_package_document(neo_session *session, const char *package,
                                               int32_t *document, unsigned rights) {
    if (session->executing) { return "session is executing"; }
    if (!*package || strlen(package)>=sizeof(session->document_package)) {
        return "invalid package name";
    }
    neo_session_grant_document(session,document,rights);
    strcpy(session->document_package,package);
    return NULL;
}
const char *neo_session_grant_document(neo_session *session, int32_t *document, unsigned rights) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    session->document_sink=NULL;
    session->document_context=NULL;
    strcpy(session->document_package,"root");
    session->document=document;
    session->document_rights=document ? rights & (NEO_DOCUMENT_READ|NEO_DOCUMENT_WRITE) : 0;
    return NULL;
}
const char *neo_session_document_sink(neo_session *session, neo_document_sink *sink, void *context) {
    if (session->executing) { return "session is executing"; }
    neo_prepared_clear(session);
    session->document_sink=sink;
    session->document_context=context;
    return NULL;
}
uint64_t neo_session_revision(const neo_session *session) {
    return session->revision;
}

static const char *neo_send(neo_session *session, const char *object, const char *selector,
                            const int32_t *arguments, size_t count, const neo_code_platform *platform,
                            int32_t *result, neo_trace_sink *sink, void *context) {
    if (session->executing) { return "session is executing"; }
    size_t receiver=neo_object(session,object);
    size_t owner;
    size_t handler=neo_behavior(session,receiver,"handler",selector,&owner);
    if (!handler) { return "unresolved receiver or method"; }
    size_t label=session->cells[session->cells[handler].child].next;
    size_t first=session->cells[label].next;
    size_t expected;
    size_t body=neo_signature(session,first,&expected);
    if (count!=expected) { return "wrong argument count"; }
    if (count && !arguments) { return "missing argument values"; }
    char contract_result;
    size_t contract=neo_contract_inputs(session,owner,handler,&contract_result);
    char requested=session->receive_kind ? session->receive_kind : 'i';
    if (contract_result!='*' && contract_result!=requested) { return "contract result kind mismatch"; }
    for (size_t i=0;i<count && contract;++i) {
        char actual=i==0 && session->text_argument ? session->cells[session->text_argument].atom[0] : 'i';
        if (!neo_contract_accepts(session,contract,actual)) { return "contract argument kind mismatch"; }
        contract=session->cells[contract].next;
    }
    neo_trace_request trace={sink,context,
        {NEO_TRACE_SEND,NULL,neo_object_name(session,receiver),selector,
         neo_object_name(session,owner),0,false}};
    return neo_execute(session,body,receiver,platform,result,first,arguments,count,
                       sink ? &trace : NULL);
}

const char *neo_session_send(neo_session *session, const char *object, const char *selector,
                             const neo_code_platform *platform, int32_t *result) {
    return neo_send(session,object,selector,NULL,0,platform,result,NULL,NULL);
}

const char *neo_session_send_value(neo_session *session, const char *object, const char *selector,
                                   int32_t argument, const neo_code_platform *platform,
                                   int32_t *result) {
    return neo_send(session,object,selector,&argument,1,platform,result,NULL,NULL);
}
const char *neo_session_send_args(neo_session *session, const char *object, const char *selector,
                                  const int32_t *arguments, size_t count,
                                  const neo_code_platform *platform, int32_t *result) {
    return neo_send(session,object,selector,arguments,count,platform,result,NULL,NULL);
}
const char *neo_session_trace(neo_session *session, const char *object, const char *selector,
                              const int32_t *arguments, size_t count, const neo_code_platform *platform,
                              int32_t *result, neo_trace_sink *sink, void *context) {
    return neo_send(session,object,selector,arguments,count,platform,result,sink,context);
}
const char *neo_session_reload(neo_session **session, uint64_t expected, const char *source) {
    neo_jit *current=*session;
    if (current->executing) { return "session is executing"; }
    if (current->revision!=expected) { return "stale graph revision"; }
    if (expected==UINT64_MAX) { return "graph revision limit exceeded"; }
    neo_jit *next;
    const char *failure=neo_session_open_limited(source,&next,current->live_value_limit,current->source_atom_limit,current->memory);
    if (failure) { return failure; }
    for (size_t object=next->objects; object; object=next->cells[object].next) {
        size_t name=next->cells[next->cells[object].child].next;
        size_t old=neo_object(current,next->cells[name].atom);
        if (!old) { continue; }
        for (size_t item=next->cells[name].next; item; item=next->cells[item].next) {
            size_t tag=next->cells[item].child;
            if (!neo_is(next,tag,"slot")) { continue; }
            size_t label=next->cells[tag].next;
            size_t previous=neo_member(current,old,"slot",next->cells[label].atom);
            if (previous && !neo_slot_literal(current,previous) && !neo_slot_literal(next,item)) {
                next->slots[item]=current->slots[previous];
            } else if (previous && neo_live_text(next,item)[0] &&
                       neo_live_text(current,previous)[0]==neo_live_text(next,item)[0] &&
                       (neo_live_text(next,item)[0]!='~' ||
                        (neo_live_text(current,previous)[1]=='[')==(neo_live_text(next,item)[1]=='['))) {
                const char *value=neo_live_text(current,previous);
                if (*value!='@' || neo_object(next,value+1)) {
                    if (*value=='@' && !neo_same_package(next,object,neo_object(next,value+1))) {
                        neo_session_close(next);
                        return "live reference would cross package boundary";
                    }
                    failure=neo_store_owned_value(next,item,value);
                    if (failure) { neo_session_close(next); return failure; }
                }
            }
        }
    }
    next->revision=expected+1;
    next->document=current->document;
    next->document_sink=current->document_sink;
    next->document_context=current->document_context;
    next->schedule=current->schedule;
    next->schedule_context=current->schedule_context;
    next->io=current->io; next->io_context=current->io_context;
    strcpy(next->argument_package,current->argument_package);
    memcpy(next->arguments,current->arguments,sizeof(next->arguments));
    next->argument_count=current->argument_count;
    next->buffer=current->buffer;
    next->buffer_context=current->buffer_context;
    strcpy(next->buffer_package,current->buffer_package);
    next->document_rights=current->document_rights;
    memcpy(next->imports,current->imports,sizeof(next->imports));
    strcpy(next->document_package,current->document_package);
    *session=next;
    neo_session_close(current);
    return NULL;
}

const char *neo_session_clone(neo_session **session, uint64_t revision,
                               const char *prototype, const char *name) {
    neo_jit *current=*session;
    if (current->executing) { return "session is executing"; }
    if (revision!=current->revision) { return "stale graph revision"; }
    if (!*name || strlen(name)>62 || strchr("\"#[@~",*name)) { return "invalid clone name"; }
    for (const unsigned char *p=(const unsigned char *)name; *p; ++p) {
        if (*p<=32 || *p>=127 || strchr("()\"/",*p)) { return "invalid clone name"; }
    }
    size_t source=neo_object(current,prototype);
    if (!source) { return "unknown prototype"; }
    if (neo_object(current,name)) { return "object name already exists"; }
    char *warp=neo_jit_malloc(current,NEO_BYTES+1u);
    if (!warp) { return neo_memory_failure(current); }
    size_t length=0;
    const char *failure="cloned image exceeds limit";
    if (neo_serialize_cell(current,current->root,warp,NEO_BYTES+1u,&length,-1)) {
        --length;
        int written=snprintf(warp+length,NEO_BYTES+1u-length,
                             " (object %s (delegate @%s)",name,prototype);
        if (written>0 && (size_t)written<NEO_BYTES+1u-length) {
            length+=(size_t)written;
            bool valid=true;
            size_t label=current->cells[current->cells[source].child].next;
            for (size_t member=current->cells[label].next; member; member=current->cells[member].next) {
                size_t tag=current->cells[member].child;
                if (!neo_is(current,tag,"slot") && !neo_is(current,tag,"link") &&
                    !neo_is(current,tag,"package") && !neo_is(current,tag,"import")) { continue; }
                if (length>=NEO_BYTES) { valid=false; break; }
                warp[length++]=' ';
                if (!neo_serialize_cell(current,member,warp,NEO_BYTES+1u,&length,0)) {
                    valid=false;
                    break;
                }
            }
            if (valid && length+2<=NEO_BYTES) {
                memcpy(warp+length,"))",3);
                failure=neo_session_reload(session,revision,warp);
            }
        }
    }
    neo_jit_free(warp);
    return failure;
}

static bool neo_mentions_reference(const neo_jit *jit, size_t id, const char *name) {
    const neo_cell *cell=&jit->cells[id];
    if (!cell->child) {
        return cell->atom[0]=='@' && !strcmp(cell->atom+1,name);
    }
    if (neo_is(jit,cell->child,"slot") && neo_live_text(jit,id)[0]=='@') {
        return !strcmp(neo_live_text(jit,id)+1,name);
    }
    for (size_t child=cell->child; child; child=jit->cells[child].next) {
        if (neo_mentions_reference(jit,child,name)) { return true; }
    }
    return false;
}

const char *neo_session_delete(neo_session **session, uint64_t revision, const char *name) {
    neo_jit *current=*session;
    if (current->executing) { return "session is executing"; }
    if (revision!=current->revision) { return "stale graph revision"; }
    size_t object=neo_object(current,name);
    if (!object) { return "unknown deletion object"; }
    if (object==current->receiver) { return "cannot delete the image entry receiver"; }
    for (size_t other=current->objects; other; other=current->cells[other].next) {
        if (other!=object && neo_mentions_reference(current,other,name)) {
            return "object is still referenced";
        }
    }
    neo_jit *candidate=neo_session_duplicate(current);
    char *warp=candidate ? neo_jit_malloc(current,NEO_BYTES+1u) : NULL;
    const char *failure=neo_memory_failure(current);
    if (candidate && warp) {

        size_t previous=current->cells[current->cells[current->root].child].next;
        previous=current->cells[previous].next; /* Entry precedes the first object. */
        while (candidate->cells[previous].next!=object) {
            previous=candidate->cells[previous].next;
        }
        candidate->cells[previous].next=candidate->cells[object].next;
        size_t length=0;
        if (!neo_serialize_cell(candidate,candidate->root,warp,NEO_BYTES+1u,&length,2)) {
            failure="serialized Warp image exceeds limit";
        } else {
            warp[length]=0;
            failure=neo_session_reload(session,revision,warp);
        }
    }
    neo_session_release(candidate);
    neo_jit_free(warp);
    return failure;
}

const char *neo_session_snapshot(const neo_session *session, char *output, size_t capacity) {
    size_t length=0;
    if (!capacity || !neo_serialize_cell(session,session->root,output,capacity,&length,2)) {
        return "serialized Warp image exceeds limit";
    }
    output[length]=0;
    return NULL;
}

typedef struct {
    char *text;
    size_t length, capacity;
} neo_projection;

static bool neo_project(neo_projection *output, const char *format, ...) {
    va_list arguments;
    va_start(arguments,format);
    int written=vsnprintf(output->text+output->length,output->capacity-output->length,
                          format,arguments);
    va_end(arguments);
    if (written<0 || (size_t)written>=output->capacity-output->length) { return false; }
    output->length+=(size_t)written;
    return true;
}

static bool neo_project_expression(const neo_session *session, size_t id, neo_projection *output) {
    const neo_cell *cells=session->cells;
    size_t op=cells[id].child;
    if (!op) { return neo_project(output,"%s",cells[id].atom); }
    size_t first=cells[op].next;
    size_t second=cells[first].next, third=cells[second].next;
    const char *operator=cells[op].atom;
    if (operator[0] && !operator[1] && strchr("=<>+-*",operator[0]) && second && !third) {
        size_t left_op=cells[first].child;
        bool group_left=neo_is(session,left_op,"set") || neo_is(session,left_op,"return");
        return neo_project(output,group_left ? "((" : "(") &&
            neo_project_expression(session,first,output) &&
            (!group_left || neo_project(output,")")) &&
            neo_project(output," %s ",operator) && neo_project_expression(session,second,output) &&
            neo_project(output,")");
    }
    if (neo_is(session,op,"if") && second && !cells[third].next) {
        if (!neo_project(output,"(if (") || !neo_project_expression(session,first,output) ||
            !neo_project(output,") then (") || !neo_project_expression(session,second,output) ||
            !neo_project(output,")")) { return false; }
        return (!third || (neo_project(output," else (") &&
                           neo_project_expression(session,third,output) &&
                           neo_project(output,")"))) && neo_project(output,")");
    }
    if (neo_is(session,op,"while") && second && !third) {
        return neo_project(output,"(while (") && neo_project_expression(session,first,output) &&
            neo_project(output,") then (") && neo_project_expression(session,second,output) &&
            neo_project(output,"))");
    }
    bool send=neo_is(session,op,"post") || neo_is(session,op,"send") || neo_is(session,op,"send-text") || neo_is(session,op,"send-bytes") || neo_is(session,op,"send-vector") || neo_is(session,op,"send-ref") || neo_is(session,op,"send-f64") || neo_is(session,op,"send-f64-vector"),
        call=neo_is(session,op,"call") || neo_is(session,op,"call-text") || neo_is(session,op,"call-bytes") || neo_is(session,op,"call-vector") || neo_is(session,op,"call-f64") || neo_is(session,op,"call-f64-vector");
    if (send || call) {
        if (!second || !neo_project(output,"%s ",cells[op].atom)) { return false; }
        if (cells[first].child) {
            if (!neo_project(output,"(") || !neo_project_expression(session,first,output) ||
                !neo_project(output,")")) { return false; }
        } else if (!neo_project(output,"%s",cells[first].atom)) { return false; }
        if (!neo_project(output,".%s(",cells[second].atom)) {
            return false;
        }
        for (size_t arg=third; arg; arg=cells[arg].next) {
            if ((arg!=third && !neo_project(output,", ")) ||
                !neo_project_expression(session,arg,output)) { return false; }
        }
        return neo_project(output,")");
    }
    bool get=neo_is(session,op,"get"), set=neo_is(session,op,"set");
    if (get || set) {
        return second && (set ? third && !cells[third].next : !third) &&
            neo_project(output,"%s %s.%s",cells[op].atom,cells[first].atom,cells[second].atom) &&
            (!set || (neo_project(output," = ") && neo_project_expression(session,third,output)));
    }
    if (neo_is(session,op,"return")) {
        return first && !second && neo_project(output,"return ") &&
            neo_project_expression(session,first,output);
    }
    if (!cells[op].atom[0] || !neo_project(output,"%s(",cells[op].atom)) { return false; }
    for (size_t arg=first; arg; arg=cells[arg].next) {
        if ((arg!=first && !neo_project(output,", ")) ||
            !neo_project_expression(session,arg,output)) { return false; }
    }
    return neo_project(output,")");
}

/* A block recreates the existing outer do. Group a literal let form so
   the reader keeps its original scope instead of extending the block. */
static bool neo_project_steps(const neo_session *session, size_t step, neo_projection *output) {
    const neo_cell *cells=session->cells;
    for (; step; step=cells[step].next) {
        size_t op=cells[step].child;
        size_t test=cells[op].next, yes=cells[test].next;
        bool guard=neo_is(session,op,"if") && yes && !cells[yes].next &&
            neo_is(session,cells[yes].child,"return");
        bool binding=neo_is(session,op,"let");
        if (!neo_project(output,"        ")) { return false; }
        if (guard) {
            if (!neo_project(output,"if ") || !neo_project_expression(session,test,output) ||
                !neo_project(output," then ") ||
                !neo_project_expression(session,yes,output)) { return false; }
        } else {
            if ((binding && !neo_project(output,"(")) ||
                !neo_project_expression(session,step,output) ||
                (binding && !neo_project(output,")"))) { return false; }
        }
        if (!neo_project(output,";\n")) { return false; }
    }
    return true;
}
static bool neo_project_member(const neo_session *session, size_t member, neo_projection *output) {
    const neo_cell *cells=session->cells;
    size_t tag=cells[member].child, name=cells[tag].next, value=cells[name].next;
    if (neo_is(session,tag,"contract")) {
        if (!neo_project(output,"    contract %s %s(",cells[name].atom,cells[value].atom)) { return false; }
        size_t first=cells[value].next,input=first;
        for (; input && !neo_is(session,input,"->");input=cells[input].next) {
            if (!neo_project(output,"%s%s",input==first ? "" : ", ",cells[input].atom)) { return false; }
        }
        return neo_project(output,") -> %s;\n",cells[cells[input].next].atom);
    }
    if (neo_is(session,tag,"package") || neo_is(session,tag,"export")) {
        return neo_project(output,"    %s %s;\n",cells[tag].atom,cells[name].atom);
    }
    if (neo_is(session,tag,"import")) {
        size_t selector=cells[value].next;
        return neo_project(output,"    import %s = %s.%s;\n",cells[name].atom,
                           cells[value].atom,cells[selector].atom);
    }
    if (neo_is(session,tag,"delegate")) {
        return neo_project(output,"    delegate %s;\n",cells[name].atom);
    }
    if (neo_is(session,tag,"slot") || neo_is(session,tag,"link")) {
        return neo_project(output,"    %s %s = %s;\n",cells[tag].atom,cells[name].atom,
                           cells[value].atom);
    }
    size_t count;
    size_t body=neo_signature(session,value,&count);
    if (!neo_project(output,"    %s %s(",cells[tag].atom,cells[name].atom)) { return false; }
    for (size_t id=value; id!=body; id=cells[id].next) {
        if (!neo_project(output,"%s%s",id==value ? "" : ", ",cells[id].atom)) { return false; }
    }
    size_t op=cells[body].child;
    if (neo_is(session,tag,"handler") && neo_is(session,op,"do") && cells[op].next) {
        return neo_project(output,") {\n") && neo_project_steps(session,cells[op].next,output) &&
            neo_project(output,"    }\n");
    }
    return neo_project(output,") = ") && neo_project_expression(session,body,output) &&
        neo_project(output,";\n");
}
/* Render the deliberately small subset admitted as a state expression.
   A missing rule makes the view unresolved. No expression is run here. */
static const char *neo_transition_expression(const neo_jit *jit, size_t id, const char *slot,
                                             neo_projection *output) {
    const neo_cell *cells=jit->cells;
    const char *limit="inspection output exceeds limit";
    size_t op=cells[id].child;
    if (!op) { return !output || neo_project(output,"%s",cells[id].atom) ? NULL : limit; }
    size_t first=cells[op].next, second=cells[first].next;
    if (neo_is(jit,op,"get")) {
        if (!neo_is(jit,first,"self") || !second || cells[second].next) {
            return "state read outside the receiver";
        }
        if (!neo_is(jit,second,slot)) { return "state read requires another slot"; }
        return !output || neo_project(output,"state.%s",cells[second].atom) ? NULL : limit;
    }
    if (neo_is(jit,op,"read-document") || neo_is(jit,op,"write-document")) {
        return "document I/O";
    }
    /* A runtime guard is part of the transition's meaning. Keep it visible and
       compile it normally during validation/evaluation; inspection never runs
       the predicate and must not erase it when switching interpretations. */
    if (!neo_is(jit,op,"call") && !neo_is(jit,op,"if") && !neo_is(jit,op,"require") &&
        !neo_is(jit,op,"let") &&
        !neo_is(jit,op,"=") && !neo_is(jit,op,"<") && !neo_is(jit,op,">")) {
        return "operation outside the scalar state subset";
    }
    bool call=neo_is(jit,op,"call");
    if (call) {
        if (!second || (output && !neo_project(output,"%s.%s(",cells[first].atom,cells[second].atom))) {
            return limit;
        }
        first=cells[second].next;
    } else if (output && !neo_project(output,"%s(",cells[op].atom)) { return limit; }
    for (size_t arg=first; arg; arg=cells[arg].next) {
        if (output && arg!=first && !neo_project(output,", ")) { return limit; }
        const char *failure=neo_transition_expression(jit,arg,slot,output);
        if (failure) { return failure; }
    }
    return !output || neo_project(output,")") ? NULL : limit;
}

typedef struct {
    size_t name, first, count, body, slot, value;
} neo_transition;

static const char *neo_transition_shape(const neo_session *session, size_t receiver,
                                        size_t member, neo_transition *transition) {
    const neo_cell *cells=session->cells;
    transition->name=cells[cells[member].child].next;
    transition->first=cells[transition->name].next;
    transition->body=neo_signature(session,transition->first,&transition->count);
    size_t op=cells[transition->body].child;
    size_t target=cells[op].next, slot=cells[target].next, value=cells[slot].next;
    if (neo_is(session,op,"read-document") || neo_is(session,op,"write-document")) {
        return "document I/O";
    }
    if (!neo_is(session,op,"set") || !neo_is(session,target,"self") ||
        !cells[slot].atom[0] || !value || cells[value].next) {
        return "expected one receiver slot write";
    }
    transition->slot=neo_member(session,receiver,"slot",cells[slot].atom);
    transition->value=value;
    if (neo_slot_literal(session,transition->slot)) { return "transition requires an integer slot"; }
    return transition->slot ? NULL : "unresolved receiver slot";
}

static const char *neo_transition_slot(const neo_session *session, size_t slot) {
    return session->cells[session->cells[session->cells[slot].child].next].atom;
}

static bool neo_project_knight(const neo_session *session, size_t receiver, size_t member,
                               const char *kind, neo_projection *output) {
    if (!strcmp(kind,"knight")) { return neo_project_member(session,member,output); }
    if (strcmp(kind,"handler")) { return neo_project(output,"no Knight view for %s\n",kind); }
    const neo_cell *cells=session->cells;
    neo_transition shape;
    const char *failure=neo_transition_shape(session,receiver,member,&shape);
    if (failure) { return neo_project(output,"unresolved: %s\n",failure); }
    const char *slot=neo_transition_slot(session,shape.slot);
    size_t start=output->length;
    if (!neo_project(output,"transition %s(state",cells[shape.name].atom)) { return false; }
    for (size_t param=shape.first; param!=shape.body; param=cells[param].next) {
        if (!neo_project(output,", %s",cells[param].atom)) { return false; }
    }
    if (!neo_project(output,") -> { nextState, result }\n  result = ")) { return false; }
    failure=neo_transition_expression(session,shape.value,slot,output);
    if (!failure) {
        neo_jit *check=neo_session_duplicate(session);
        if (!check) { return false; }

        failure=neo_prepare(check,shape.body,receiver,0,shape.first,shape.count);
        neo_session_release(check);
    }
    if (failure) {
        output->length=start;
        return neo_project(output,"unresolved: %s\n",failure);
    }
    return neo_project(output,"\n  nextState = state with %s = result\n",slot);
}
const char *neo_session_evaluate_knight(const neo_session *session, uint64_t revision,
                                        const char *object, const char *handler, int32_t state,
                                        const int32_t *arguments, size_t count,
                                        const neo_code_platform *platform, int32_t *next,
                                        int32_t *result) {
    if (revision!=session->revision) { return "stale graph revision"; }
    size_t receiver=neo_object(session,object);
    size_t member=neo_behavior(session,receiver,"handler",handler,NULL);
    if (!member) { return "unknown transition handler"; }
    neo_transition shape;
    const char *failure=neo_transition_shape(session,receiver,member,&shape);
    if (failure) { return failure; }
    if (count!=shape.count || (count && !arguments)) { return "wrong argument count"; }
    failure=neo_transition_expression(session,shape.value,neo_transition_slot(session,shape.slot),NULL);
    if (failure) { return failure; }

    neo_jit *scratch=neo_session_duplicate(session);
    if (!scratch) { return neo_memory_failure(session); }

    memset(scratch->slots,0,sizeof(scratch->slots));
    scratch->document=NULL;
    scratch->document_rights=0;
    scratch->slots[shape.slot]=state;
    failure=neo_execute(scratch,shape.body,receiver,platform,result,shape.first,
                        arguments,count,NULL);
    if (!failure) { *next=scratch->slots[shape.slot]; }
    neo_session_release(scratch);
    return failure;
}
static size_t neo_parse_candidate(neo_jit *scratch, const char *source) {
    scratch->cursor=source;
    size_t body=neo_parse(scratch,0);
    neo_skip(scratch);
    if (*scratch->cursor) { body=0; }
    scratch->cursor=NULL;
    return body;
}
const char *neo_session_receive_sequence(neo_session *session, const char *object, const char *selector,
                                     const int32_t *arguments, size_t count,
                                     const neo_code_platform *platform,
                                     char kind, char result[NEO_TEXT_RESULT_CAPACITY]) {
    if (session->executing) { return "session is executing"; }
    int32_t length;
    session->text_result=result;
    session->receive_kind=kind;
    const char *failure=neo_send(session,object,selector,arguments,count,platform,&length,NULL,NULL);
    session->text_result=NULL;
    session->receive_kind=0;
    return failure;
}
const char *neo_session_send_text(neo_session *session, const char *object, const char *selector,
                                  const char *literal, const neo_code_platform *platform,
                                  int32_t *result) {
    const char *end=literal; size_t bytes=0;
    if (!neo_text_literal(&end,&bytes) || *end) { return "expected one quoted text argument"; }
    return neo_session_send_sequence_args(session,object,selector,literal,NULL,0,platform,result);
}
const char *neo_session_send_sequence_args(neo_session *session, const char *object, const char *selector,
    const char *literal, const int32_t *arguments, size_t argument_count,
    const neo_code_platform *platform, int32_t *result) {
    if (session->executing) { return "session is executing"; }
    const char *end=literal;
    size_t bytes;
    if (argument_count>=NEO_MAX_ARGUMENTS || (argument_count && !arguments)) { return "too many or missing sequence message arguments"; }
    if (!neo_sequence_literal(&end,&bytes,*literal=='#') || *end) { return "expected one text or byte argument"; }
    size_t length=(size_t)(end-literal);
    size_t count=session->count;
    if (length>=NEO_VALUE_CAPACITY) { return "quoted text argument exceeds atom limit"; }
    if (count+1>=NEO_CELLS) { return "graph cell limit exceeded"; }

    size_t id=++session->count;
    session->cells[id]=(neo_cell){.atom=neo_empty_atom};
    if (!neo_cell_set_atom(session,&session->cells[id],literal,length)) {
        session->count=count;
        return session->parse_failure;
    }
    session->text_argument=id;
    int32_t values[NEO_MAX_ARGUMENTS]={0};
    for (size_t i=0; i<argument_count; ++i) { values[i+1]=arguments[i]; }
    const char *failure=neo_send(session,object,selector,values,argument_count+1,platform,result,NULL,NULL);
    session->text_argument=0;
    session->source_atom_bytes-=length+1u;
    neo_jit_free(session->cells[id].atom);
    session->cells[id]=(neo_cell){.atom=neo_empty_atom};
    session->count=count;
    return failure;
}

const char *neo_session_probe_knight(const neo_session *session, uint64_t revision,
                                     const char *object, const char *function, const char *source,
                                     const int32_t *arguments, size_t count,
                                     const neo_code_platform *platform, int32_t *result) {
    if (revision!=session->revision) { return "stale graph revision"; }
    size_t receiver=neo_object(session,object);
    size_t member=neo_behavior(session,receiver,"knight",function,NULL);
    if (!member) { return "unknown Knight definition"; }
    size_t label=session->cells[session->cells[member].child].next;
    size_t first=session->cells[label].next, expected;
    size_t body=neo_signature(session,first,&expected);
    if (count!=expected || (count && !arguments)) { return "wrong argument count"; }

    neo_jit *scratch=neo_session_duplicate(session);
    if (!scratch) { return neo_memory_failure(session); }

    memset(scratch->slots,0,sizeof(scratch->slots));
    scratch->document=NULL;
    scratch->document_rights=0;
    const char *failure=NULL;
    if (source) {
        body=neo_parse_candidate(scratch,source);
        if (!body) { failure="expected one detached Warp expression"; }
    }
    if (!failure) {
        failure=neo_execute(scratch,body,0,platform,result,first,arguments,count,NULL);
    }
    neo_session_release(scratch);
    return failure;
}
static size_t neo_replace_atoms(neo_jit *graph, size_t id, const char *from, const char *to,bool *failed) {
    neo_cell *cell=&graph->cells[id];
    if (!cell->child) {
        if (strcmp(cell->atom,from)) { return 0; }
        if (!neo_cell_set_atom(graph,cell,to,strlen(to))) { *failed=true; return 0; }
        return 1;
    }
    size_t changes=0;
    for (size_t child=cell->child; child; child=graph->cells[child].next) {
        changes+=neo_replace_atoms(graph,child,from,to,failed);
        if (*failed) { break; }
    }
    return changes;
}

const char *neo_session_transform_knight(const neo_session *session, uint64_t revision,
                                         const char *object, const char *function,
                                         const char *from, const char *to,
                                         char *output, size_t capacity) {
    if (revision!=session->revision) { return "stale graph revision"; }
    size_t receiver=neo_object(session,object);
    size_t member=neo_behavior(session,receiver,"knight",function,NULL);
    if (!member) { return "unknown Knight definition"; }
    size_t label=session->cells[session->cells[member].child].next, count;
    size_t body=neo_signature(session,session->cells[label].next,&count);

    neo_jit *scratch=neo_session_duplicate(session);
    if (!scratch) { return neo_memory_failure(session); }

    size_t old_atom=neo_parse_candidate(scratch,from);
    size_t new_atom=neo_parse_candidate(scratch,to);
    bool allocation_failed=false;
    const char *failure=NULL;
    if (scratch->parse_failure) {
        failure=scratch->parse_failure;
    } else if (!old_atom || !new_atom || scratch->cells[old_atom].child || scratch->cells[new_atom].child) {
        failure="transform expects two Warp atoms";
    } else if (!neo_replace_atoms(scratch,body,scratch->cells[old_atom].atom,
                                   scratch->cells[new_atom].atom,&allocation_failed)) {
        failure=allocation_failed ? scratch->parse_failure : "no matching atom in Knight body";
    } else if (allocation_failed) {
        failure=scratch->parse_failure;
    } else {
        size_t length=0;
        if (!capacity || !neo_serialize_cell(scratch,body,output,capacity,&length,-1)) {
            failure="transformed body exceeds output limit";
        } else {
            output[length]=0;
        }
    }
    neo_session_release(scratch);
    return failure;
}
const char *neo_session_publish_knight(neo_session **session, uint64_t revision,
                                       const char *object, const char *function,
                                       const char *source) {
    neo_jit *current=*session;
    if (current->executing) { return "session is executing"; }
    if (revision!=current->revision) { return "stale graph revision"; }
    size_t owner=neo_object(current,object);
    size_t member=neo_member(current,owner,"knight",function);
    if (!member) { return "unknown local Knight definition"; }
    size_t label=current->cells[current->cells[member].child].next;
    size_t first=current->cells[label].next, count;
    size_t original=neo_signature(current,first,&count);

    neo_jit *scratch=neo_session_duplicate(current);
    char *warp=scratch ? neo_jit_malloc(current,NEO_BYTES+1u) : NULL;
    const char *failure=neo_memory_failure(current);
    if (scratch && warp) {

        size_t candidate=neo_parse_candidate(scratch,source);
        failure="expected one detached Warp expression";
        if (candidate) {
            size_t previous=label;
            while (scratch->cells[previous].next!=original) {
                previous=scratch->cells[previous].next;
            }
            scratch->cells[previous].next=candidate;
            failure=neo_prepare(scratch,candidate,0,0,count ? first : 0,count);
            if (!failure) {
                size_t length=0;
                if (!neo_serialize_cell(scratch,scratch->root,warp,NEO_BYTES+1u,&length,-1)) {
                    failure="serialized Warp image exceeds limit";
                } else {
                    warp[length]=0;
                    failure=neo_session_reload(session,revision,warp);
                }
            }
        }
    }
    neo_jit_free(warp);
    neo_session_release(scratch);
    return failure;
}
const char *neo_session_inspect(const neo_session *session, const char *object,
                                const char *member, neo_inspect_view view,
                                char *text, size_t capacity) {
    size_t receiver=neo_object(session,object);
    if (!receiver) { return "unknown inspection object"; }
    size_t id=receiver, owner=receiver;
    const neo_cell *cells=session->cells;
    const char *kind="object", *name=object;
    if (member) {
        id=0;
        const char *qualifier=strchr(member,':');
        name=qualifier ? qualifier+1 : member;
        const char *const kinds[]={"slot","link","handler","knight"};
        for (size_t i=0; i<sizeof(kinds)/sizeof(kinds[0]); ++i) {
            const char *candidate_kind=kinds[i];
            if (qualifier && (strlen(candidate_kind)!=(size_t)(qualifier-member) ||
                              strncmp(member,candidate_kind,(size_t)(qualifier-member)))) {
                continue;
            }
            size_t candidate_owner=receiver;
            size_t candidate=i<2 ? neo_member(session,receiver,candidate_kind,name) :
                neo_behavior(session,receiver,candidate_kind,name,&candidate_owner);
            if (!candidate) { continue; }
            if (id) { return "ambiguous inspection member; use KIND:NAME"; }
            id=candidate;
            owner=candidate_owner;
            kind=candidate_kind;
        }
        if (!id) { return "unknown inspection member"; }
    }

    neo_projection output={text,0,capacity};
    const char *limit="inspection cannot be rendered or output exceeds limit";
    if (!capacity ||
        !neo_project(&output,"revision %" PRIu64 " receiver %s owner %s target %s %s\n",
                     session->revision,object,neo_object_name(session,owner),kind,name)) {
        return limit;
    }
    if (view==NEO_INSPECT_WARP) {
        return neo_serialize_cell(session,id,text,capacity,&output.length,-1) &&
            neo_project(&output,"\n") ? NULL : limit;
    }
    if (view==NEO_INSPECT_KNIGHT) {
        return neo_project_knight(session,receiver,id,kind,&output) ? NULL : limit;
    }
    if (view!=NEO_INSPECT_OBJECT) { return "unknown inspection view"; }
    if (member && neo_live_text(session,id)[0]) {
        return neo_project(&output,"    slot %s = %s;\n",name,neo_live_text(session,id)) ?
            NULL : limit;
    }
    if (member && strcmp(kind,"slot")) {
        return neo_project_member(session,id,&output) ? NULL : limit;
    }
    if (member) {
        return neo_project(&output,"    slot %s = %" PRId32 ";\n",name,session->slots[id]) ?
            NULL : limit;
    }

    if (!neo_project(&output,"object %s {\n",object)) { return limit; }
    size_t label=cells[cells[receiver].child].next;
    for (size_t item=cells[label].next; item; item=cells[item].next) {
        size_t tag=cells[item].child;
        if (neo_live_text(session,item)[0]) {
            if (!neo_project(&output,"    slot %s = %s;\n",cells[cells[tag].next].atom,
                             neo_live_text(session,item))) { return limit; }
        } else if (neo_is(session,tag,"slot")) {
            if (!neo_project(&output,"    slot %s = %" PRId32 ";\n",
                             cells[cells[tag].next].atom,session->slots[item])) { return limit; }
        } else if (!neo_project_member(session,item,&output)) { return limit; }
    }
    return neo_project(&output,"}\n") ? NULL : limit;
}
const char *neo_session_weft(const neo_session *session, char *text, size_t capacity) {
    const neo_cell *cells=session->cells;
    size_t version=cells[cells[session->root].child].next;
    size_t entry=cells[cells[cells[version].next].child].next;
    neo_projection output={text,0,capacity};
    const char *unsupported="graph cannot be represented in this Weft subset or output exceeds limit";
    if (!capacity || !neo_project(&output,"entry %s.%s;\n",cells[entry].atom,
                                 cells[cells[entry].next].atom)) { return unsupported; }
    for (size_t object=session->objects; object; object=cells[object].next) {
        size_t name=cells[cells[object].child].next;
        if (!neo_project(&output,"\nobject %s {\n",cells[name].atom)) { return unsupported; }
        for (size_t member=cells[name].next; member; member=cells[member].next) {
            if (!neo_project_member(session,member,&output)) { return unsupported; }
        }
        if (!neo_project(&output,"}\n")) { return unsupported; }
    }
    char *warp=neo_jit_malloc(session,NEO_BYTES+1u);
    neo_jit *check=warp ? neo_session_create(session->memory) : NULL;
    const char *failure=neo_memory_failure(session);
    if (warp && check) {
        size_t root,body;
        failure=neo_weft_lower(text,warp,NEO_BYTES+1u);
        if (failure) { failure=unsupported; }
        else {
            const char *invalid=neo_load_graph(check,warp,&root,&body);
            if (invalid) {
                /* A resource denial is not a loss of representability. Keep
                   its diagnostic while still discarding the partial view. */
                failure=check->memory->failure ? check->memory->failure :
                    check->parse_failure ? check->parse_failure : unsupported;
            } else if (!neo_same_graph(session,check)) { failure=unsupported; }
        }
    }
    neo_session_release(check);
    neo_jit_free(warp);
    return failure;
}
const char *neo_snapshot(const char *source, const neo_code_platform *platform,
                         char *output, size_t capacity) {
    neo_jit *jit;
    const char *failure=neo_session_open(source,&jit);
    if (failure) { return failure; }
    int32_t result;
    failure=neo_execute(jit,jit->entry,jit->receiver,platform,&result,0,NULL,0,NULL);
    if (!failure) { failure=neo_session_snapshot(jit,output,capacity); }
    neo_session_close(jit);
    return failure;
}
