#include "testlib.h"
int gi = -7;
unsigned gu = 0xF0000001u;
char gc = -3;
unsigned char guc = 250;
short gs = -1234;
unsigned short gus = 60000;

int divs(int a, int b) { return a / b; }
int mods(int a, int b) { return a % b; }
unsigned divu(unsigned a, unsigned b) { return a / b; }
unsigned modu(unsigned a, unsigned b) { return a % b; }

int main()
{
    int a = 100, b = -7, c;
    unsigned u = 3000000000u;
    show("add", a + b);
    show("sub", b - a);
    show("mul", a * b);
    show("div", divs(a, b));
    show("mod", mods(a, b));
    show("div2", divs(-100, 7));
    show("mod2", mods(-100, 7));
    showu("udiv", divu(u, 7u));
    showu("umod", modu(u, 7u));
    show("shl", b << 3);
    show("sar", b >> 1);
    showu("shr", u >> 3);
    show("and", a & b);
    show("or", a | b);
    show("xor", a ^ b);
    show("not", ~a);
    show("neg", -b);
    show("lnot", !a);
    show("lnot0", !0);
    show("cmp1", a < b);
    show("cmp2", u > 5u);
    show("cmp3", (unsigned)b > 5u);
    show("cmp4", b < 5);
    show("cmp5", a >= 100);
    show("cmp6", a <= 99);
    show("cmp7", a == 100);
    show("cmp8", a != 100);
    show("gi", gi);
    showu("gu", gu);
    show("gc", gc);
    show("guc", guc);
    show("gs", gs);
    show("gus", gus);
    c = gc + guc;
    show("gc+guc", c);
    gc = (char)200;
    show("gc200", gc);
    guc = (unsigned char)-1;
    show("guc-1", guc);
    gs = (short)40000;
    show("gs40000", gs);
    gus = (unsigned short)-2;
    show("gus-2", gus);
    c = 17;
    c += 5; show("c+=", c);
    c -= 2; show("c-=", c);
    c *= 3; show("c*=", c);
    c /= 4; show("c/=", c);
    c %= 7; show("c%=", c);
    c <<= 4; show("c<<=", c);
    c >>= 2; show("c>>=", c);
    c |= 0x100; show("c|=", c);
    c &= 0x1F0; show("c&=", c);
    c ^= 0xFF; show("c^=", c);
    int i = 5;
    show("post", i++);
    show("after", i);
    show("pre", ++i);
    show("postd", i--);
    show("pred", --i);
    char ch = 127;
    ch++;
    show("chwrap", ch);
    unsigned char uc = 255;
    uc++;
    show("ucwrap", uc);
    show("tern", a > 50 ? 1 : 2);
    show("tern2", a > 500 ? 1 : b < 0 ? 3 : 4);
    show("comma", (a = 3, a + 4));
    show("land", a && b);
    show("lor", 0 || b);
    show("land0", a && 0);
    show("hex", 0x7fffffff);
    show("oct", 0777);
    show("chr", 'A' + '\n' + '\x41' + '\0');
    show("big", 2147483647 + 0);
    show("min", -2147483647 - 1);
    showu("umax", 0xffffffffu);
    show("prec", 2 + 3 * 4 - 10 / 2 % 3);
    show("prec2", 1 << 2 + 1);
    show("prec3", (5 & 3) == 1);
    show("sz", sizeof(int) + sizeof(char) * 10 + sizeof(short));
    long l = 5; long int li = 6; unsigned long ul = 7;
    show("long", l + li + (int)ul);
    return out_done();
}
