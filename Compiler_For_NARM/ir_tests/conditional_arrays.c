// The arrays of a conditional decay to pointers: arithmetic, indexing and dereferencing use the element size.
unsigned a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
unsigned b[4] = {90, 91, 92, 93};
short s[5] = {10, 11, 12, 13, 14};
int at = 2;
int main(void)
{
    unsigned sum = 0;
    for (int c = 0; c < 2; ++c)
    {
        unsigned *p = (c ? a : b) + 1, *q = (c ? a + at : b + at) - 1, *r = (c ? a + 5 : a + 4) - at;
        unsigned *t = (c ? p : b) + at;
        sum = sum * 31u + *p; sum = sum * 31u + *q; sum = sum * 31u + *r; sum = sum * 31u + *t;
        sum = sum * 31u + (c ? a : b)[3];
        sum = sum * 31u + *(c ? b + at : a + at);
        sum = sum * 31u + (unsigned)(c ? s : s + 1)[at];
        sum = sum * 31u + (unsigned)((c ? a + 7 : a + 3) - a);
    }
    return (int)(sum & 0x7fffffffu);
}
