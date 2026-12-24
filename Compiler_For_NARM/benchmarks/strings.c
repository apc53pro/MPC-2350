volatile int seed = 5;
char text[300];
char other[300];
int my_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
int my_strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
void my_strcpy(char *d, const char *s) { while ((*d++ = *s++) != 0) {} }
int count_char(const char *s, char c) { int n = 0; for (; *s; s++) if (*s == c) n++; return n; }
int main(void) {
    int v = seed;
    for (int i = 0; i < 299; i++) { v = (v * 13 + 7) % 26; text[i] = (char)(97 + v); }
    text[299] = 0;
    int total = 0;
    for (int r = 0; r < 10; r++) {
        my_strcpy(other, text);
        other[150 + r] = 90;
        total += my_strlen(other) + my_strcmp(text, other) + count_char(text, (char)(97 + r));
    }
    return total;
}
