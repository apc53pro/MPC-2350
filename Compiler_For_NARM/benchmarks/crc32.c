volatile unsigned seed = 99;
unsigned char buffer[512];
unsigned crc32(const unsigned char *p, int n) {
    unsigned crc = 0xffffffffu;
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc = crc >> 1;
        }
    }
    return ~crc;
}
int main(void) {
    unsigned x = seed;
    for (int i = 0; i < 512; i++) { x = x * 69069u + 1u; buffer[i] = (unsigned char)(x >> 24); }
    return (int)(crc32(buffer, 512) >> 1);
}
