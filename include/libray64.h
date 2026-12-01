// librayman64: Rayman from Rayman 2: The Great Escape (N64) as a library, in the manner of libsm64.
// The game's own recompiled code runs Rayman; the host supplies input, collision and draws the
// triangles the library returns.
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef _WIN32
#  ifdef LIBRAY64_BUILD
#    define RAY64_API __declspec(dllexport)
#  else
#    define RAY64_API __declspec(dllimport)
#  endif
#else
#  define RAY64_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*Ray64DebugPrintFunc)(const char* msg);

// Host collision. Units are library units (see RAY64_UNITS_PER_METRE). Y is up.
typedef struct {
    // Highest floor at or below y at (x,z). Returns its height (<= -10000 for none), normal and surface kind.
    float (*find_floor)(void* user, float x, float y, float z, float normal[3], int* surface);
    // Lowest ceiling at or above y. Returns its height (>= 10000 for none).
    float (*find_ceiling)(void* user, float x, float y, float z);
    // Push the sphere (p, radius) out of walls. Returns 1 and the pushed position/normal if it touched one.
    int (*resolve_walls)(void* user, float p[3], float radius, float normal[3]);
    // Water surface height at (x,z) or <= -10000 for none.
    float (*find_water)(void* user, float x, float z);
} Ray64Collision;

typedef struct {
    float stick_x, stick_y;     // -1..1, stick_y up = forward (camera relative)
    float cam_look_x, cam_look_z; // camera forward on the ground plane (host camera), for camera-relative moves
    uint8_t button_a;           // jump / helicopter
    uint8_t button_b;           // shoot / charge
    uint8_t button_z;           // strafe / lock
    uint8_t button_r;           // look / first person (C-up)
    uint8_t button_l;
    uint8_t button_start;
} Ray64Inputs;

typedef struct {
    float position[3];
    float velocity[3];          // library units per tick
    float face_angle;           // radians, 0 = +Z
    int16_t health, max_health; // hit points (game: 0..max)
    int32_t action;             // address of the current state in the game (changes with each move)
    int32_t anim;               // address of the previous state
    uint32_t flags;
} Ray64State;

typedef struct {
    // num_triangles*3 vertices, world space (library units, Y up).
    float* position;   // xyz
    float* normal;     // xyz
    float* color;      // rgb 0..1
    float* uv;         // atlas uv 0..1
    // Optional (may be NULL): original N64 textures instead of the atlas.
    int16_t* tex_index; // per triangle: texture index (ray64_texture_info) or -1 = untextured
    float* tex_st;      // per vertex: texel coordinates inside that texture
    float* alpha;       // optional, per vertex 0..1
    uint16_t num_triangles;
} Ray64GeometryBuffers;

#define RAY64_TEXTURE_WIDTH  1024
#define RAY64_TEXTURE_HEIGHT 1024
#define RAY64_MAX_TRIANGLES  4096
#define RAY64_GEO_MAX_TRIANGLES RAY64_MAX_TRIANGLES
typedef struct {
    uint16_t atlas_x, atlas_y, width, height;
    uint8_t wrap_s, wrap_t;
    uint32_t hash;
} Ray64TextureInfo;
#define RAY64_UNITS_PER_METRE 1.0f

RAY64_API void ray64_register_debug_print_function(Ray64DebugPrintFunc f);
// rom: Rayman 2 (USA) image; state: librayman64 state image (tests/state.bin). texture_out: RGBA8 atlas.
RAY64_API int ray64_global_init(const uint8_t* rom, size_t rom_size, const uint8_t* state, size_t state_size,
                                uint8_t* texture_out);
RAY64_API void ray64_global_terminate(void);
// Static level surfaces (like sm64_static_surfaces_load). Vertices in library units, Y up.
// They replace Rayman's own level for his collision.
typedef struct {
    int16_t type;      // RAY64_SURFACE_*
    int16_t flags;
    float vertices[3][3];
} Ray64Surface;
#define RAY64_SURFACE_DEFAULT 0
#define RAY64_SURFACE_WATER   1
#define RAY64_SURFACE_DEATH   2
#define RAY64_SURFACE_SLIDE   3
RAY64_API void ray64_static_surfaces_load(const Ray64Surface* surfaces, uint32_t count);
RAY64_API void ray64_set_collision(const Ray64Collision* col, void* user);


// Attacks (like libjim64): Rayman's live fist shots, library units. handle identifies the shot.
typedef struct { float position[3]; float radius; uint32_t handle; int kind; } Ray64Attack;
#define RAY64_ATTACK_FIST 1
#define RAY64_MAX_ATTACKS 8
RAY64_API int ray64_get_attacks(int id, Ray64Attack* out, int max);
// Host says a shot hit something: the fist is sent back to Rayman (it stops on the target).
RAY64_API void ray64_attack_hit(int id, uint32_t handle);
// Health (game hit points, 0..max_health).
RAY64_API void ray64_rayman_set_health(int id, int hp);

RAY64_API int ray64_rayman_create(float x, float y, float z);
RAY64_API void ray64_rayman_delete(int id);
RAY64_API void ray64_rayman_set_position(int id, float x, float y, float z);
RAY64_API void ray64_rayman_tick(int id, const Ray64Inputs* in, Ray64State* out, Ray64GeometryBuffers* geo);
// debug (RAY64_TRACE builds): function entry counts
// ---- Audio (like sm64_audio_tick) ----------------------------------------------------------------------
// Interleaved stereo s16 at ray64_audio_sample_rate(). num_queued_samples: stereo frames still queued in the
// host's output; returns the frames written to out (room for 4096 frames).
RAY64_API uint32_t ray64_audio_tick(uint32_t num_queued_samples, uint32_t num_desired_samples, int16_t* out);
RAY64_API uint32_t ray64_audio_sample_rate(void);
RAY64_API void ray64_set_volume(float v);
// Level music (Rayman 2's own sequences) is muted by default: the library carries Rayman's sounds. 0..1.
RAY64_API void ray64_set_music_volume(float v);
// Level ambience and other objects' sounds (off by default: only Rayman and his fists make sound).
RAY64_API void ray64_set_ambience(int on);
// Golden Fist look (gold gloves). Off by default: Rayman keeps his regular white gloves.
RAY64_API void ray64_set_golden_fist(int on);
RAY64_API int ray64_texture_count(void);
RAY64_API int ray64_texture_info(int index, Ray64TextureInfo* info);
RAY64_API const uint8_t* ray64_texture_atlas(int* generation);
RAY64_API void ray64_trace_reset(void);
RAY64_API void ray64_trace_dump(const char* path);
RAY64_API void ray64_trace_only_main(int on);
RAY64_API void ray64_trace_watch(uint32_t addr);
RAY64_API void ray64_trace_under(uint32_t fn);
RAY64_API void ray64_trace_bp(uint32_t fn);

#ifdef __cplusplus
}
#endif
