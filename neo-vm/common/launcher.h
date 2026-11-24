#ifndef NEO_LAUNCHER_H
#define NEO_LAUNCHER_H
#include "launch.h"
enum { NEO_LAUNCHER_ROOTS=8, NEO_LAUNCHER_IMAGES=32, NEO_LAUNCHER_PROFILES=8, NEO_PROFILE_STORES=4 };
typedef struct { char name[64],path[512]; unsigned rights; } neo_profile_store;
typedef struct {
    char name[64],program[64];
    bool full;
    neo_renderer renderer;
    size_t argument_count,store_count;
    char arguments[NEO_PROGRAM_ARGUMENTS][64];
    neo_profile_store stores[NEO_PROFILE_STORES];
} neo_launch_profile;
typedef struct { char path[512]; size_t profile; } neo_registered_image;
typedef struct {
    int appearance;
    bool opaque;
    size_t active_profile,profile_count,root_count,image_count;
    neo_launch_profile profiles[NEO_LAUNCHER_PROFILES];
    char roots[NEO_LAUNCHER_ROOTS][512];
    neo_registered_image images[NEO_LAUNCHER_IMAGES];
} neo_launcher_config;
typedef struct {
    neo_services *services;
    neo_handle root;
    uint64_t revision;
    bool enabled;
    char path[512];
    neo_launcher_config config;
} neo_launcher;
void neo_launcher_defaults(neo_launcher_config *);
bool neo_launcher_absolute(const char *);
neo_status neo_launcher_encode(const neo_launcher_config *, unsigned char *, size_t, size_t *);
neo_status neo_launcher_decode(const unsigned char *, size_t, neo_launcher_config *);
neo_status neo_launcher_open(neo_launcher *,neo_services *,const char *,bool);
neo_status neo_launcher_reload(neo_launcher *);
neo_status neo_launcher_save(neo_launcher *);
void neo_launcher_close(neo_launcher *);
int neo_launcher_command(int,char **,const neo_code_platform *);
bool neo_launcher_selftest(void);
#endif
