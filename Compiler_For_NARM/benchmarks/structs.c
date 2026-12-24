volatile int seed = 11;
struct Particle { int x; int y; int vx; int vy; unsigned char alive; short life; };
struct Particle parts[64];
void step(struct Particle *p, int n) {
    for (int i = 0; i < n; i++) {
        struct Particle *q = &p[i];
        if (!q->alive) continue;
        q->x += q->vx; q->y += q->vy;
        if (q->x < 0 || q->x > 10000) q->vx = -q->vx;
        if (q->y < 0 || q->y > 10000) q->vy = -q->vy;
        q->life--;
        if (q->life <= 0) q->alive = 0;
    }
}
int main(void) {
    int v = seed;
    for (int i = 0; i < 64; i++) {
        v = (v * 75 + 74) % 65537;
        parts[i].x = v % 10000; parts[i].y = (v * 7) % 10000;
        parts[i].vx = v % 37 - 18; parts[i].vy = v % 41 - 20;
        parts[i].alive = 1; parts[i].life = (short)(50 + v % 100);
    }
    for (int t = 0; t < 100; t++) step(parts, 64);
    int check = 0;
    for (int i = 0; i < 64; i++) check += parts[i].x ^ parts[i].y ^ parts[i].life ^ parts[i].alive;
    return check;
}
