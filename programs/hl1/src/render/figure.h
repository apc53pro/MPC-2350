// Animated models: people, monsters, items. Poses, drawing and their textures.
#ifndef HL_FIGURE_H
#define HL_FIGURE_H
#include <stdint.h>
#include "../core/mix.h"

// models/<name>.hlm, written by tools/hlconv/drawmodel.py: this head with its tables, then one block of packed
// animation per sequence. It is part of the program and read in place, in flash. Places are from its start.
// The texture is on the card, /hl/models/<name>.tex: RGB565 in full and half size, for graphics memory.
typedef struct {
    char magic[4];
    uint32_t version, head_bytes, bones, bones_at, controls, controls_at, sequences, sequences_at, parts, parts_at,
             models, meshes_at, vertices_at, triangles_at;
    uint16_t skins, skin_refs;
    uint32_t skins_at, bytes;
    float scale;                    // of the corners
    uint16_t width, height, levels, zero;
} FigureFile;
typedef struct { int16_t parent; int8_t control[6]; float value[6], scale[6]; } FigureBone;
typedef struct { int32_t bone, type; float start, end; int32_t rest, index; } FigureControl;
typedef struct { uint32_t at, bytes; float fps; uint16_t frames, blends; uint8_t loops, motion, zero[2]; int32_t motion_bone; } FigureSequence;
typedef struct { uint32_t base, count, first; } FigurePart;                 // which of its models: body / base % count
typedef struct { uint16_t vertex, vertices, triangle, triangles; } FigureMesh;      // all models at level 0, then level 1, ...
typedef struct { int16_t p[3]; uint8_t bone; int8_t n[3]; int16_t zero; } FigureVertex;      // in the bone's space
typedef struct { uint16_t v[3]; uint8_t ref, holes; uint16_t st[3][2], flat, zero; } FigureTriangle;    // sixteenths of a texel
typedef struct { int16_t s, t; } SkinShift;        // for each skin and texture: where its picture is instead, in sixteenths

enum { MAX_FIGURES = 96 };
typedef struct {
    int file;                       // from figure_find
    float origin[3], angles[3];     // the pitch turns the nose up
    int sequence, body, skin;
    float frame, ahead;             // 0 to 256 as the game counts, and seconds of play since then
    uint8_t control[4], blend, held, mouth;     // mouth: how far open, 0 to 64; held: in the player's hand, before everything else
    uint8_t mix, amount;            // amount: 0 to 255, of one that is not solid
    uint8_t size;                   // in 16 units, if larger than a person
    uint32_t light;                 // 0xBBGGRR
} Figure;
extern Figure figures[MAX_FIGURES];         // filled each frame
extern int figure_count;
extern struct FigureStats { int drawn, triangles, reads; uint32_t us; } figure_stats;      // reads: from the card, in this frame

void figure_new_map(void);                  // entities changed; textures stay
int  figure_find(const char *model);        // "models/barney.mdl". A number for Figure.file, or -1: not in the program
// Reads the textures that the figures lack: one, or all of them if the GPU is idle. Before drawing.
void figure_prepare(int all);
int  figure_flush(void);                    // sends new textures; negative on failure
void figure_forget(void);                   // graphics memory was lost
void figure_draw(const Figure *f);          // after world_draw. Flat-colored until its texture is there
int  figure_variants(int file);              // how many bodies it has
void figure_pose(const Figure *f);          // fills figure_bone: a 3x4 matrix for each bone, from its space to the world
extern float figure_bone[][3][4];
#endif
