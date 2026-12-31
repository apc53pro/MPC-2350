// Reads GPU records back as triangles, with the GPU's own rule for which pixels a triangle covers.
#include <string.h>

typedef struct {
    int x[3], y[3];                     // sixteenths of a pixel, positive winding
    int a[3], b[3], c[3];               // edges
    int left, top, right, bottom;       // pixels that can be inside
    int textured, x0, y0;               // where the planes start
    double depth[3], q[3], u[3], v[3];  // value there and steps per sixteenth. Depth 0 to 1, q 0 to 1, u and v: texels * q
    uint32_t colors[3];
} RecTriangle;
typedef struct { uint32_t words, effects; int triangles; RecTriangle t[2]; } RecView;

static double rec_scaled(uint32_t word) { return (double)((int32_t)word >> 4) * (double)(1 << (word & 15)) / 4096; }

static int rec_covers_pixel(const RecTriangle *t, int x, int y) {
    for (int e = 0; e < 3; ++e) {
        int side = t->a[e] * (x * 16 + 8) + t->b[e] * (y * 16 + 8) + t->c[e];
        if (side < 0 || (side == 0 && !(t->a[e] > 0 || (t->a[e] == 0 && t->b[e] > 0)))) return 0;
    }
    return 1;
}
static double rec_at(const RecTriangle *t, const double plane[3], int x, int y) {      // at sixteenths of a pixel
    return plane[0] + plane[1] * (x - t->x0) + plane[2] * (y - t->y0);
}

static RecView rec_view(const uint32_t *r) {
    RecView view = {0};
    const uint32_t *from = r;
    uint32_t head = *r++;
    if (head & 3 << 24) abort();        // pictures and boxes are not triangles
    int corners = head & STRIP ? 4 : 3, textured = (head & TEXTURED) != 0;
    if (textured) ++r;
    if (head & KEYED) ++r;
    int x[4], y[4];
    for (int i = 0; i < corners; ++i) { x[i] = r[i] & 0x3fff; y[i] = r[i] >> 16 & 0x3fff; }
    int blended = (r[1] & POINT_EFFECTS) != 0;
    r += corners;
    if (blended) view.effects = *r++;
    const uint32_t *depth = r;
    r += textured ? 3 : corners;
    const uint32_t *colors = head & COLORED ? r : NULL;
    if (colors) r += corners;
    const uint32_t *planes = r;
    if (textured) r += 9;
    view.words = (uint32_t)(r - from);
    view.triangles = corners - 2;
    for (int n = 0; n < view.triangles; ++n) {
        RecTriangle *t = &view.t[n];
        int o[3] = {n, n + 1, n + 2};
        int area = (x[o[1]] - x[o[0]]) * (y[o[2]] - y[o[0]]) - (y[o[1]] - y[o[0]]) * (x[o[2]] - x[o[0]]);
        if (!area) abort();
        t->textured = textured;
        double d[3];
        for (int i = 0; i < 3; ++i) d[i] = depth[i] / 4294967296.0;
        t->x0 = x[2]; t->y0 = y[2];
        if (textured) {
            t->depth[0] = depth[0] / 4294967296.0;
            for (int i = 1; i < 3; ++i) t->depth[i] = rec_scaled(depth[i]) / 16777216 / 16;
            for (int i = 0; i < 3; ++i) {
                double per = i ? 16 : 1;
                t->q[i] = rec_scaled(planes[i]) / 2097152 / per;
                t->u[i] = rec_scaled(planes[3 + i]) / 2048 / per;
                t->v[i] = rec_scaled(planes[6 + i]) / 2048 / per;
            }
        } else {
            for (int i = 0; i < 3; ++i) d[i] = depth[o[i]] / 4294967296.0;
            double x1 = x[o[1]] - x[o[0]], y1 = y[o[1]] - y[o[0]], x2 = x[o[2]] - x[o[0]], y2 = y[o[2]] - y[o[0]];
            t->depth[1] = ((d[1] - d[0]) * y2 - (d[2] - d[0]) * y1) / area;
            t->depth[2] = ((d[2] - d[0]) * x1 - (d[1] - d[0]) * x2) / area;
            t->x0 = x[o[0]]; t->y0 = y[o[0]];
            t->depth[0] = d[0];
        }
        if (area < 0) { int swap = o[1]; o[1] = o[2]; o[2] = swap; }
        for (int i = 0; i < 3; ++i) { t->x[i] = x[o[i]]; t->y[i] = y[o[i]]; t->colors[i] = colors ? colors[o[i]] : head & 0xffffff; }
        t->left = t->top = 1 << 20;
        for (int i = 0; i < 3; ++i) {
            int j = (i + 1) % 3, l = (t->x[i] + 7) >> 4, u = (t->y[i] + 7) >> 4, e = (t->x[i] + 8) >> 4, f = (t->y[i] + 8) >> 4;
            t->a[i] = t->y[i] - t->y[j];
            t->b[i] = t->x[j] - t->x[i];
            t->c[i] = -(t->a[i] * t->x[i] + t->b[i] * t->y[i]);
            if (l < t->left) t->left = l;
            if (u < t->top) t->top = u;
            if (e > t->right) t->right = e > 640 ? 640 : e;
            if (f > t->bottom) t->bottom = f > 480 ? 480 : f;
        }
    }
    return view;
}
