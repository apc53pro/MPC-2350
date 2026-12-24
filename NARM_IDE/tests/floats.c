#include "testlib.h"
float gf = 1.5f;
float garr[3] = { 0.5f, -2.25f, 3.0f };
float scale(float a, float b) { return a * b; }
float avg(float *v, int n) { float s = 0; int i; for (i = 0; i < n; i++) s += v[i]; return s / n; }
int main()
{
    float a = 3.25f, b = -0.5f;
    showf("add", a + b);
    showf("sub", a - b);
    showf("mul", a * b);
    showf("div", a / b);
    showf("neg", -a);
    showf("gf", gf);
    showf("scale", scale(a, 4.0f));
    showf("avg", avg(garr, 3));
    show("toint", (int)(a * 10.0f));
    show("toint2", (int)(-7.9f));
    showu("touns", (unsigned)3000000000.0f);
    showf("fromint", (float)-17);
    showf("fromuns", (float)4000000000u);
    show("lt", a < b);
    show("gt", a > b);
    show("eq", a == 3.25f);
    show("ne", a != 3.25f);
    show("le", b <= -0.5f);
    float c = 0;
    int i;
    for (i = 0; i < 10; i++) c += 0.1f;
    showf("loop", c);
    c = 10;
    c /= 4;
    showf("c/=", c);
    c *= 3;
    showf("c*=", c);
    showf("mix", a + 1);
    showf("mix2", 2 * b);
    showf("sqrt", sqrtf(2.0f));
    show("bool", a ? 1 : 0);
    show("notf", !b);
    showf("const", 1.0f / 3.0f);
    showf("lit", 1e3f + 2.5e-1f);
    c = 5;
    c++;
    showf("inc", c);
    return out_done();
}
