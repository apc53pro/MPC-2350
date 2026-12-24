volatile int seed = 7;
float verts[96];
float out[96];
float m[12];
void transform(const float *src, float *dst, int count) {
    for (int i = 0; i < count; i++) {
        float x = src[i * 3], y = src[i * 3 + 1], z = src[i * 3 + 2];
        dst[i * 3] = m[0] * x + m[1] * y + m[2] * z + m[3];
        dst[i * 3 + 1] = m[4] * x + m[5] * y + m[6] * z + m[7];
        dst[i * 3 + 2] = m[8] * x + m[9] * y + m[10] * z + m[11];
    }
}
float dot(const float *a, const float *b, int n) {
    float s = 0.0f;
    for (int i = 0; i < n; i++) s += a[i] * b[i];
    return s;
}
int main(void) {
    int v = seed;
    for (int i = 0; i < 96; i++) { v = (v * 75 + 74) % 65537; verts[i] = (float)(v % 200 - 100) * 0.125f; }
    for (int i = 0; i < 12; i++) m[i] = (float)(i - 5) * 0.25f;
    float acc = 0.0f;
    for (int r = 0; r < 20; r++) {
        transform(verts, out, 32);
        acc += dot(out, verts, 96);
        m[3] += 0.5f;
    }
    if (acc < 0.0f) acc = -acc;
    return (int)(acc * 0.01f);
}
