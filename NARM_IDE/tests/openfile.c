/* Files that stay open: narm_file_open and the calls that take its handle. */
#include "testlib.h"

unsigned char data[3000];
unsigned char back[3000];

int main(void)
{
    int i, h, r, bad = 0;
    for (i = 0; i < 3000; i++) data[i] = (unsigned char)(i * 7 + (i >> 5));
    out_i(narm_file_open("/nothere.bin", 1, 0)); out_c('\n');
    h = narm_file_open("/open.bin", 1 | 2 | 4 | 8, 0);
    out_i(h > 0); out_c('\n');
    for (i = 0; i < 3000; i += 100) {
        r = narm_file_write_open(h, data + i, (unsigned)i, 100);
        if (r != 100) bad++;
    }
    out_i(bad); out_c('\n');
    out_i(narm_file_sync(h)); out_c('\n');
    for (i = 2900; i >= 0; i -= 100)
        if (narm_file_read_open(h, back + i, (unsigned)i, 100) != 100) bad++;
    for (i = 0; i < 3000; i++) if (back[i] != data[i]) bad++;
    out_i(bad); out_c('\n');
    out_i(narm_file_read_open(h, back, 2990, 100)); out_c('\n');
    out_i(narm_file_read_open(h, back, 3000, 100)); out_c('\n');
    out_i(narm_file_close(h)); out_c('\n');
    h = narm_file_open("/open.bin", 1, 0);
    out_i(narm_file_read_open(h, back, 1234, 1)); out_c(' ');
    out_i(back[0]); out_c('\n');
    out_i(narm_file_close(h)); out_c('\n');
    out_done();
    return 0;
}
