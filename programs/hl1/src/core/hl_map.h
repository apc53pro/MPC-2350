// A converted map in memory. Records are used exactly as tools/hlconv wrote them.
#ifndef HL_MAP_H
#define HL_MAP_H
#include <stdint.h>

typedef struct { float normal[3], dist; } HlPlane;
typedef struct { float p[3]; } HlVert;
typedef struct {
    uint16_t plane, side;
    uint32_t first_vert;
    uint16_t nverts, texinfo;
    uint8_t styles[4];
    uint32_t light_ofs;             // samples, or NO_LIGHT
    int16_t light_min[2];           // first sample, in steps of 16 texels
    uint8_t light_w, light_h;
    uint16_t flags, average, zero;
} HlFace;
typedef struct { uint32_t plane; int16_t child[2], mins[3], maxs[3]; uint16_t first_face, faces; } HlNode;
typedef struct {
    int32_t contents, vis_ofs;
    int16_t mins[3], maxs[3];
    uint16_t first_mark, marks;
    uint8_t ambient[4];
} HlLeaf;
typedef struct { uint32_t plane; int16_t child[2]; } HlClipNode;
typedef struct { float vecs[2][4]; uint32_t texture, flags; } HlTexInfo;
typedef struct {
    float mins[3], maxs[3], origin[3];
    int32_t head[4], vis_leafs, first_face, faces;
} HlSubmodel;
typedef struct {
    char name[16];
    uint16_t width, height;         // of mip 0, even if it was left out
    uint8_t first_mip, mips;
    uint16_t flags;
    uint32_t data_ofs, palette_ofs;
} HlTexture;

_Static_assert(sizeof(HlPlane) == 16 && sizeof(HlVert) == 12 && sizeof(HlFace) == 32 && sizeof(HlNode) == 24 &&
               sizeof(HlLeaf) == 28 && sizeof(HlClipNode) == 8 && sizeof(HlTexInfo) == 40 &&
               sizeof(HlSubmodel) == 64 && sizeof(HlTexture) == 32, "record sizes are fixed by the converter");

enum { FACE_SKY = 1, FACE_WATER = 2, FACE_NOT_DRAWN = 4, FACE_MASKED = 8 };
#define NO_LIGHT 0xffffffffu
enum { MAP_SECTIONS = 15 };

typedef struct {
    const HlPlane *planes;
    const HlVert *verts;
    const HlFace *faces;
    const uint16_t *face_verts;
    const HlNode *nodes;
    const HlLeaf *leafs;
    const HlClipNode *clipnodes;
    const uint16_t *marks;
    const HlTexInfo *texinfo;
    const uint8_t *vis;
    const char *entities;
    const HlSubmodel *submodels;
    const uint16_t *light;
    const HlTexture *textures;
    const uint8_t *texture_data;
    uint32_t count[MAP_SECTIONS + 1];   // records in each section, by id
} HlMap;

enum { SEC_PLANES = 1, SEC_VERTS, SEC_FACES, SEC_FACE_VERTS, SEC_NODES, SEC_LEAFS, SEC_CLIPNODES, SEC_MARKS,
       SEC_TEXINFO, SEC_VIS, SEC_ENTITIES, SEC_SUBMODELS, SEC_LIGHT, SEC_TEXTURES, SEC_TEXTURE_DATA };
typedef enum { PKG_OK, PKG_MISSING, PKG_DAMAGED, PKG_VERSION, PKG_MEMORY, PKG_CARD } PkgStatus;
PkgStatus map_load(const char *path, HlMap *map);
// The value of `key` in the first entity whose classname is `classname`. 0 if there is none.
int map_entity_value(const HlMap *map, const char *classname, const char *key, char *value, int size);
#endif
