// vsnprintf for the board: %c %s %d %i %u %x %X %p %%, with - 0 width precision * l ll.
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef HOST_TEST
#define vsnprintf board_vsnprintf
#define snprintf board_snprintf
#endif
int vsnprintf(char *, size_t, const char *, va_list);
int snprintf(char *, size_t, const char *, ...);

typedef struct { char *to; size_t room, length; } Text;
static void put(Text *t, char c) { if (t->length + 1 < t->room) t->to[t->length] = c; ++t->length; }
static void repeat(Text *t, char c, int n) { while (n-- > 0) put(t, c); }

int vsnprintf(char *to, size_t room, const char *f, va_list args) {
    Text t = {to, room, 0};
    for (; *f; ++f) {
        if (*f != '%') { put(&t, *f); continue; }
        const char *start = f;
        bool left = false, zeros = false;
        for (++f; *f == '-' || *f == '0'; ++f) if (*f == '-') left = true; else zeros = true;
        int width = 0, precision = -1, longs = 0;
        if (*f == '*') { width = va_arg(args, int); ++f; } else while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
        if (*f == '.') {
            precision = 0;
            if (*++f == '*') { precision = va_arg(args, int); ++f; } else while (*f >= '0' && *f <= '9') precision = precision * 10 + *f++ - '0';
        }
        while (*f == 'l') { ++longs; ++f; }
        char digits[24], *s = digits + sizeof digits, sign = 0;
        const char *text = NULL;
        int length = 0;
        uint64_t v = 0;
        unsigned base = 10;
        switch (*f) {
        case '%': put(&t, '%'); continue;
        case 'c': digits[0] = (char)va_arg(args, int); text = digits; length = 1; break;
        case 's':
            text = va_arg(args, const char *);
            if (!text) text = "(null)";
            while ((precision < 0 || length < precision) && text[length]) ++length;
            break;
        case 'd': case 'i': {
            int64_t n = longs > 1 ? va_arg(args, long long) : longs ? va_arg(args, long) : va_arg(args, int);
            if (n < 0) sign = '-';
            v = n < 0 ? 0 - (uint64_t)n : (uint64_t)n;
            break;
        }
        case 'x': case 'X': base = 16; // fall through
        case 'u': v = longs > 1 ? va_arg(args, unsigned long long) : longs ? va_arg(args, unsigned long) : va_arg(args, unsigned); break;
        case 'p': base = 16; v = (uintptr_t)va_arg(args, void *); break;
        default:                                    // not a format: shown as it is written
            while (start < f) put(&t, *start++);
            if (!*f) --f; else put(&t, *f);
            continue;
        }
        if (!text) {
            do { unsigned d = (unsigned)(v % base); *--s = (char)(d < 10 ? '0' + d : (*f == 'X' ? 'A' : 'a') + d - 10); v /= base; } while (v);
            text = s;
            length = (int)(digits + sizeof digits - s);
        } else zeros = false;
        int pad = width - length - (sign != 0);
        if (!left && !zeros) repeat(&t, ' ', pad);
        if (sign) put(&t, sign);
        if (!left && zeros) repeat(&t, '0', pad);
        for (int i = 0; i < length; ++i) put(&t, text[i]);
        if (left) repeat(&t, ' ', pad);
    }
    if (room) to[t.length < room ? t.length : room - 1] = 0;
    return (int)t.length;
}
int snprintf(char *to, size_t room, const char *f, ...) {
    va_list args;
    va_start(args, f);
    int n = vsnprintf(to, room, f, args);
    va_end(args);
    return n;
}
#ifdef HOST_TEST
#undef vsnprintf
#undef snprintf
#endif
