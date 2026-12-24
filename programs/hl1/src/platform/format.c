// Printing, reading and searching text for Valve's game code, and files it
// may ask for: there are none, so each open fails as "not found".
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct { char *to; size_t room, length; } Out;
static void put(Out *o, char c) { if (o->length + 1 < o->room) o->to[o->length] = c; ++o->length; }

static void field(Out *o, const char *s, int n, int width, int left, char sign, char pad) {
    int fill = width - n - (sign != 0);
    if (sign && pad == '0') put(o, sign);
    if (!left) while (fill-- > 0) put(o, pad);
    if (sign && pad != '0') put(o, sign);
    while (n--) put(o, *s++);
    if (left) while (fill-- > 0) put(o, ' ');
}

static char *digits(char *end, uint64_t v, unsigned base, int upper) {
    if (v >> 32 == 0) {                         // the common case, without 64-bit division
        uint32_t w = (uint32_t)v;
        do { unsigned d = w % base; *--end = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10); } while (w /= base);
        return end;
    }
    do { unsigned d = (unsigned)(v % base); *--end = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10); } while (v /= base);
    return end;
}

// Formats: %d %i %u %x %X %p %c %s %f %%, with - + 0, width and precision.
int vsnprintf(char *to, size_t room, const char *f, va_list args) {
    Out o = {to, room, 0};
    for (; *f; ++f) {
        if (*f != '%') { put(&o, *f); continue; }
        int left = 0, plus = 0, width = 0, precision = -1;
        char pad = ' ', sign = 0, text[48], *end = text + sizeof text, *s = end;
        const char *start = f;
        for (++f;; ++f) {
            if (*f == '-') left = 1;
            else if (*f == '+') plus = 1;
            else if (*f == '0') pad = '0';
            else if (*f != ' ' && *f != '#') break;
        }
        if (*f == '*') { width = va_arg(args, int); ++f; }
        else for (; *f >= '0' && *f <= '9'; ++f) width = width * 10 + *f - '0';
        if (*f == '.') {
            precision = 0;
            if (f[1] == '*') { precision = va_arg(args, int); f += 2; }
            else for (++f; *f >= '0' && *f <= '9'; ++f) precision = precision * 10 + *f - '0';
        }
        while (*f == 'l' || *f == 'h') ++f;     // int and long are the same size here
        if (left) pad = ' ';
        switch (*f) {
        case 'd': case 'i': {
            int v = va_arg(args, int);
            s = digits(end, v < 0 ? 0u - (unsigned)v : (unsigned)v, 10, 0);
            sign = v < 0 ? '-' : plus ? '+' : 0;
            break;
        }
        case 'u': s = digits(end, va_arg(args, unsigned), 10, 0); break;
        case 'x': case 'X': s = digits(end, va_arg(args, unsigned), 16, *f == 'X'); break;
        case 'p': s = digits(end, (uintptr_t)va_arg(args, void *), 16, 0); break;
        case 'c': *--s = (char)va_arg(args, int); pad = ' '; break;
        case 's': {
            const char *text_arg = va_arg(args, const char *);
            if (!text_arg) text_arg = "(null)";
            int n = 0;
            while ((precision < 0 || n < precision) && text_arg[n]) ++n;
            field(&o, text_arg, n, width, left, 0, ' ');
            continue;
        }
        case 'f': case 'g': {
            double v = va_arg(args, double);
            union { double d; uint64_t u; } bits = {v};
            if (bits.u >> 63) { sign = '-'; v = -v; } else if (plus) sign = '+';
            if (!(v < 1e18)) { field(&o, v != v ? "nan" : "inf", 3, width, left, sign, ' '); continue; }
            if (precision < 0) precision = 6;
            if (precision > 9) precision = 9;
            uint32_t scale = 1;
            for (int i = 0; i < precision; ++i) scale *= 10;
            uint64_t whole = (uint64_t)v;
            double part = (v - (double)whole) * scale;
            uint32_t low = (uint32_t)part;
            double rest = part - low;
            if (rest > 0.5 || (rest == 0.5 && ((precision ? low : (uint32_t)whole) & 1))) ++low;
            if (low >= scale) { low -= scale; ++whole; }
            if (precision) {
                s = digits(end, low, 10, 0);
                while (end - s < precision) *--s = '0';
                *--s = '.';
            }
            s = digits(s, whole, 10, 0);
            break;
        }
        case '%': put(&o, '%'); continue;
        default:                                // not a format: shown as written
            while (start < f) put(&o, *start++);
            if (!*f) --f; else put(&o, *f);
            continue;
        }
        field(&o, s, (int)(end - s), width, left, sign, pad);
    }
    if (room) to[o.length < room ? o.length : room - 1] = 0;
    return (int)o.length;
}

int snprintf(char *to, size_t room, const char *f, ...) {
    va_list args;
    va_start(args, f);
    int n = vsnprintf(to, room, f, args);
    va_end(args);
    return n;
}
int vsprintf(char *to, const char *f, va_list args) { return vsnprintf(to, 0x7fffffff, f, args); }
int sprintf(char *to, const char *f, ...) {
    va_list args;
    va_start(args, f);
    int n = vsnprintf(to, 0x7fffffff, f, args);
    va_end(args);
    return n;
}

int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
int isalpha(int c) { return (unsigned)((c | 32) - 'a') < 26; }
int isdigit(int c) { return (unsigned)(c - '0') < 10; }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int hex(int c) { return isdigit(c) ? c - '0' : isalpha(c) && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 16; }

// Only %d and %x, which is all the game uses.
int sscanf(const char *s, const char *f, ...) {
    int stored = 0;
    va_list args;
    va_start(args, f);
    for (; *f; ++f) {
        if (isspace(*f)) { while (isspace(*s)) ++s; continue; }
        if (*f != '%') { if (*s++ != *f) break; continue; }
        unsigned base = *++f == 'x' ? 16 : 10, value = 0;
        while (isspace(*s)) ++s;
        int minus = *s == '-';
        if (*s == '-' || *s == '+') ++s;
        if ((unsigned)hex(*s) >= base) { if (!*s && !stored) stored = -1; break; }
        for (; (unsigned)hex(*s) < base; ++s) value = value * base + (unsigned)hex(*s);
        *va_arg(args, int *) = (int)(minus ? 0u - value : value);
        ++stored;
    }
    va_end(args);
    return stored;
}

double atof(const char *s) {
    uint64_t value = 0;
    int minus = 0, places = 0, point = 0;
    while (isspace(*s)) ++s;
    if (*s == '-' || *s == '+') minus = *s++ == '-';
    for (; isdigit(*s) || (*s == '.' && !point); ++s) {
        if (*s == '.') { point = 1; continue; }
        if (value >= 100000000000000000ull) { places -= !point; continue; }       // more than a double holds
        value = value * 10 + (unsigned)(*s - '0');
        places += point;
    }
    if ((*s == 'e' || *s == 'E') && (isdigit(s[1]) || ((s[1] == '-' || s[1] == '+') && isdigit(s[2])))) {
        int power = 0, down = s[1] == '-';
        for (s += isdigit(s[1]) ? 1 : 2; isdigit(*s); ++s) if (power < 400) power = power * 10 + *s - '0';
        places += down ? power : -power;
    }
    double scale = 1, v = (double)value;
    for (int i = places < 0 ? -places : places; i > 0 && i < 400; --i) scale *= 10;
    v = !value ? 0 : places > 0 ? v / scale : v * scale;
    return minus ? -v : v;
}

char *strchr(const char *s, int c) { for (;; ++s) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; } }
char *strrchr(const char *s, int c) { const char *at = NULL; do if (*s == (char)c) at = s; while (*s++); return (char *)at; }
char *strcat(char *to, const char *from) { strcpy(to + strlen(to), from); return to; }
char *strstr(const char *s, const char *what) {
    size_t n = strlen(what);
    for (;; ++s) { if (!strncmp(s, what, n)) return (char *)s; if (!*s) return NULL; }
}
char *strtok(char *s, const char *between) {
    static char *next;
    if (s) next = s;
    if (!next) return NULL;
    while (*next && strchr(between, *next)) ++next;
    if (!*next) return next = NULL;
    char *word = next;
    while (*next && !strchr(between, *next)) ++next;
    if (*next) *next++ = 0; else next = NULL;
    return word;
}

// Files.
void *fopen(const char *name, const char *mode) { (void)name; (void)mode; return NULL; }
int fclose(void *file) { (void)file; return -1; }
int fprintf(void *file, const char *f, ...) { (void)file; (void)f; return -1; }
int fputs(const char *s, void *file) { (void)s; (void)file; return -1; }
size_t fwrite(const void *from, size_t size, size_t count, void *file) { (void)from; (void)size; (void)count; (void)file; return 0; }
int puts(const char *s) { (void)s; return -1; }
int mkdir(const char *name, unsigned mode) { (void)name; (void)mode; return -1; }
