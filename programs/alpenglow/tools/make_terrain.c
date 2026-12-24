/* Models the ALPENGLOW landscape (run on the PC, once): an alpine lake basin
 * under eroded peaks. Writes two world-space height grids as u16 files:
 *   terrain_near.bin  the lake and its shores, 10 m cells
 *   terrain_far.bin   the mountains, 38.5 m cells
 * Heights are (h + 100 m) * 24. The grids are plain geometry: no light, no
 * camera. Layout constants must match alpenglow.tc.
 *   gcc -O3 -fopenmp make_terrain.c -o make_terrain -lm && ./make_terrain OUTDIR [preview.pgm]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 1280
#define CELL 10.0f
#define X0 (-6400.0f)
#define Z0 (-1200.0f)

static float H[N][N], T[N][N];

static unsigned hash2(int x, int y, unsigned s) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float grad(int ix, int iy, float fx, float fy, unsigned s) {
    float a = (hash2(ix, iy, s) & 0xffff) * (6.2831853f / 65536.0f);
    return cosf(a) * fx + sinf(a) * fy;
}
static float perlin(float x, float y, unsigned s) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    float u = fx * fx * fx * (fx * (fx * 6 - 15) + 10), v = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
    float a = grad(ix, iy, fx, fy, s), b = grad(ix + 1, iy, fx - 1, fy, s);
    float c = grad(ix, iy + 1, fx, fy - 1, s), d = grad(ix + 1, iy + 1, fx - 1, fy - 1, s);
    return 1.5f * (a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v);
}
static float fbm(float x, float y, int oct, unsigned s) {
    float a = 0.5f, r = 0;
    for (int i = 0; i < oct; ++i) { r += a * perlin(x, y, s + i); a *= 0.5f; x = x * 2.03f + 1.7f; y = y * 2.03f - 3.1f; }
    return r;
}
static float ridged(float x, float y, int oct, unsigned s) {
    float a = 0.5f, r = 0, w = 1;
    for (int i = 0; i < oct; ++i) {
        float n = 1 - fabsf(perlin(x, y, s + i));
        n *= n; n *= w; w = n * 1.6f; if (w > 1) w = 1;
        r += a * n; a *= 0.5f; x = x * 2.07f + 5.3f; y = y * 2.07f + 9.1f;
    }
    return r; /* about 0..1 */
}
static float sstep(float a, float b, float x) {
    x = (x - a) / (b - a); if (x < 0) x = 0; if (x > 1) x = 1; return x * x * (3 - 2 * x);
}
/* A peak: height at center, falling with a pointed profile. */
static float peak(float x, float z, float px, float pz, float h, float rx, float rz, float rot, float p) {
    float dx = x - px, dz = z - pz, c = cosf(rot), s = sinf(rot);
    float u = (dx * c + dz * s) / rx, v = (-dx * s + dz * c) / rz;
    float d = sqrtf(u * u + v * v);
    if (d >= 1) return 0;
    return h * powf(1 - d, p);
}
static float smax(float a, float b, float k) {
    float h = 0.5f + 0.5f * (a - b) / k; if (h < 0) h = 0; if (h > 1) h = 1;
    return b + (a - b) * h + k * h * (1 - h);
}

static float shore_distance(float x, float z) {
    /* Negative inside the lake, in meters (approximately). */
    float wx = x + 170 * fbm(x / 420, z / 420, 4, 11), wz = z + 170 * fbm(x / 420, z / 420, 4, 23);
    float u = (wx + 60) / 1000, v = (wz - 640) / 640;
    float d = (sqrtf(u * u + v * v) - 1) * 640;
    /* Wooded points reaching into the lake from the right and the left. */
    float a = (sqrtf(powf((wx - 520) / 330, 2) + powf((wz - 560) / 75, 2)) - 1) * 75;
    float b = (sqrtf(powf((wx + 610) / 260, 2) + powf((wz - 850) / 60, 2)) - 1) * 60;
    /* The bank the camera stands on. */
    float c = (sqrtf(powf((x + 34) / 27, 2) + powf((z - 28) / 24, 2)) - 1) * 24;
    if (-a > d) d = -a;
    if (-b > d) d = -b;
    if (-c > d) d = -c;
    return d;
}

static float base_height(float x, float z) {
    float wx = x + 420 * fbm(x / 1900, z / 1900, 4, 41), wz = z + 420 * fbm(x / 1900 + 9, z / 1900, 4, 57);
    float m = 0;
    m = smax(m, peak(wx, wz, 620, 4700, 1560, 2700, 2300, 0.5f, 1.15f), 120);
    m = smax(m, peak(wx, wz, 1700, 5300, 1650, 2300, 1900, -0.4f, 1.1f), 120);
    m = smax(m, peak(wx, wz, -1750, 5600, 1750, 2500, 2100, 0.3f, 1.1f), 120);
    m = smax(m, peak(wx, wz, -3400, 4700, 1650, 2300, 2300, 0, 1.0f), 120);
    m = smax(m, peak(wx, wz, 3600, 4300, 1750, 2400, 2600, 0, 1.0f), 120);
    m = smax(m, peak(wx, wz, -2150, 2300, 1000, 1500, 1900, 0.2f, 1.0f), 100);
    m = smax(m, peak(wx, wz, 2150, 2250, 1080, 1550, 1700, -0.2f, 1.0f), 100);
    m = smax(m, peak(wx, wz, -400, 8600, 1900, 3600, 1900, 0, 0.9f), 120);
    m = smax(m, peak(wx, wz, 3600, 8800, 2000, 3300, 1900, 0, 0.9f), 120);
    float rough = ridged(wx / 1500, wz / 1500, 7, 71);
    float h = m * (0.50f + 0.80f * rough);
    h += 60 * fbm(x / 500, z / 500, 5, 91) * sstep(300, 1400, z);
    float d = shore_distance(x, z);
    float rise = d > 0 ? 1.0f + 14 * (1 - expf(-d / 60)) + 0.075f * d : d * 0.09f;
    if (rise < -30) rise = -30;
    float k = sstep(120, 1300, d);
    return rise + k * h + (d > 0 ? 9 * fbm(x / 130, z / 130, 4, 131) * sstep(8, 90, d) : 0);
}

static float sample(float x, float y, float *gx, float *gy) {
    int ix = (int)x, iy = (int)y; float u = x - ix, v = y - iy;
    float a = H[iy][ix], b = H[iy][ix + 1], c = H[iy + 1][ix], d = H[iy + 1][ix + 1];
    *gx = (b - a) * (1 - v) + (d - c) * v; *gy = (c - a) * (1 - u) + (d - b) * u;
    return a * (1 - u) * (1 - v) + b * u * (1 - v) + c * (1 - u) * v + d * u * v;
}
static unsigned rs = 12345;
static float rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return (rs >> 8) / 16777216.0f; }

static void deposit(float x, float y, float amount) {
    int ix = (int)x, iy = (int)y; float u = x - ix, v = y - iy;
    H[iy][ix] += amount * (1 - u) * (1 - v); H[iy][ix + 1] += amount * u * (1 - v);
    H[iy + 1][ix] += amount * (1 - u) * v; H[iy + 1][ix + 1] += amount * u * v;
}
static void erode_at(float x, float y, float amount) {
    int ix = (int)x, iy = (int)y; float w[5][5], sum = 0;
    for (int j = 0; j < 5; ++j) for (int i = 0; i < 5; ++i) {
        float dx = ix + i - 2 - x, dy = iy + j - 2 - y, q = 2.4f - sqrtf(dx * dx + dy * dy);
        w[j][i] = q > 0 ? q : 0; sum += w[j][i];
    }
    for (int j = 0; j < 5; ++j) for (int i = 0; i < 5; ++i) H[iy + j - 2][ix + i - 2] -= amount * w[j][i] / sum;
}
static void droplets(int count) {
    for (int n = 0; n < count; ++n) {
        float x = 4 + rnd() * (N - 9), y = 4 + rnd() * (N - 9), dx = 0, dy = 0, speed = 1, water = 1, sed = 0;
        for (int s = 0; s < 90; ++s) {
            float gx, gy, h = sample(x, y, &gx, &gy);
            if (h < 2) break; /* reached the lake */
            dx = dx * 0.12f - gx * 0.88f; dy = dy * 0.12f - gy * 0.88f;
            float l = sqrtf(dx * dx + dy * dy); if (l < 1e-5f) break;
            dx /= l; dy /= l;
            float nx = x + dx, ny = y + dy;
            if (nx < 4 || ny < 4 || nx > N - 5 || ny > N - 5) break;
            float a, b, nh = sample(nx, ny, &a, &b), dh = nh - h;
            float cap = -dh; if (cap < 0.05f) cap = 0.05f; cap *= speed * water * 1.1f;
            if (sed > cap || dh > 0) {
                float q = dh > 0 ? (dh < sed ? dh : sed) : (sed - cap) * 0.25f;
                sed -= q; deposit(x, y, q);
            } else {
                float q = (cap - sed) * 0.28f; if (q > -dh) q = -dh;
                erode_at(x, y, q); sed += q;
            }
            speed = speed * speed - dh * 0.35f; speed = speed > 0 ? sqrtf(speed) : 0; if (speed > 6) speed = 6;
            water *= 0.985f; x = nx; y = ny;
        }
    }
}
/* Slopes steeper than the talus angle shed material. */
static void thermal(int passes, float talus) {
    for (int p = 0; p < passes; ++p) {
        memcpy(T, H, sizeof H);
#pragma omp parallel for num_threads(6)
        for (int y = 1; y < N - 1; ++y) for (int x = 1; x < N - 1; ++x) {
            float h = T[y][x];
            static const int ox[4] = {1, -1, 0, 0}, oy[4] = {0, 0, 1, -1};
            for (int k = 0; k < 4; ++k) {
                float o = T[y + oy[k]][x + ox[k]];
                if (h - o > talus) H[y][x] -= (h - o - talus) * 0.12f;
                if (o - h > talus) H[y][x] += (o - h - talus) * 0.12f;
            }
        }
    }
}

static void write_grid(const char *dir, const char *name, float x0, float z0, float cell, int w, int h, int filter) {
    char path[512]; snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb"); if (!f) { perror(path); exit(1); }
    float lo = 1e9f, hi = -1e9f;
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
        float s = 0, ws = 0, cx = (x0 + i * cell - X0) / CELL, cy = (z0 + j * cell - Z0) / CELL;
        for (int b = -filter; b <= filter; ++b) for (int a = -filter; a <= filter; ++a) {
            int xx = (int)(cx + a), yy = (int)(cy + b);
            if (xx < 0) xx = 0; if (yy < 0) yy = 0; if (xx > N - 1) xx = N - 1; if (yy > N - 1) yy = N - 1;
            float q = (filter + 1 - abs(a)) * (float)(filter + 1 - abs(b));
            s += q * H[yy][xx]; ws += q;
        }
        s /= ws; if (s < lo) lo = s; if (s > hi) hi = s;
        int v = (int)((s + 100) * 24 + 0.5f); if (v < 0) v = 0; if (v > 65535) v = 65535;
        fputc(v & 255, f); fputc(v >> 8, f);
    }
    fclose(f); printf("%s: %dx%d, %.0f..%.0f m\n", name, w, h, lo, hi);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
#pragma omp parallel for num_threads(6)
    for (int j = 0; j < N; ++j) for (int i = 0; i < N; ++i) H[j][i] = base_height(X0 + i * CELL, Z0 + j * CELL);
    droplets(600000); thermal(12, 13.0f); droplets(300000); thermal(4, 14.0f);
    write_grid(dir, "terrain_near.bin", -1060, -40, 10, 212, 176, 0);
    write_grid(dir, "terrain_far.bin", -4928, -100, 38.5f, 256, 202, 1);
    if (argc > 2) {
        FILE *f = fopen(argv[2], "wb"); fprintf(f, "P5 %d %d 255\n", N, N);
        for (int j = N - 1; j >= 0; --j) for (int i = 0; i < N; ++i) {
            int a = i < N - 1 ? i + 1 : i, b = j < N - 1 ? j + 1 : j;
            float s = 120 + (H[j][i] - H[j][a]) * 6 + (H[j][i] - H[b][i]) * 3; if (H[j][i] < 0) s = 20;
            fputc(s < 0 ? 0 : s > 255 ? 255 : (int)s, f);
        }
        fclose(f);
    }
    return 0;
}
