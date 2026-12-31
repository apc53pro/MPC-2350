// test_display PACK OUT: the display's pictures and letters over two plain colors, as described in tools/tests/test_pc_display.py.
#include "check.h"
#include "../../src/core/assets.h"
#include "../../src/platform/plat.h"
#include "../../src/platform/plat_pc.h"
#include "../../src/render/records.h"
#include "../../src/render/sheet.h"

static const char *out;
static int shots;

static void begin(void) {
    rec_begin(0);
    sheet_begin();
    rec_box(0, 0, 320, 480, RGB(60, 120, 90));
    rec_box(320, 0, 320, 480, RGB(200, 180, 220));
}
static void shot(void) {
    CHECK_EQ(sheet_flush(), 0);
    rec_prepare();
    CHECK_EQ(rec_upload(0), 0);
    CHECK_EQ(rec_submit(), 0);
    char name[300];
    snprintf(name, sizeof name, "%s%d", out, shots++);
    FILE *f = fopen(name, "wb");
    CHECK(f);
    fwrite(pc_vram, 1, sizeof pc_vram, f);
    fwrite(&pc_pass, 1, 4, f);
    fclose(f);
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    out = argv[2];
    uint32_t bytes;
    CHECK_EQ(plat_file_size(argv[1], &bytes), 0);
    uint8_t *pack = malloc(bytes);
    CHECK_EQ(plat_file_read(argv[1], pack, 0, bytes), 0);
    asset_pack = pack;
    begin();                                                        // 0: pictures
    picture_draw("cross", 100, 100, RGB(255, 160, 0));
    picture_draw("cross", 400, 100, dimmed(RGB(255, 160, 0), 100));
    picture_draw("Number_5", 200, 100, RGB(255, 160, 0));
    picture_cut("suit_full", 100, 200, RGB(255, 160, 0), 0, 25);
    picture_cut("flash_full", 200, 200, RGB(255, 160, 0), 12, 0);
    picture_turned("pain_1", 416, 176, RGB(250, 0, 0));
    picture_solid("pointer", 500, 100, RGB(255, 255, 255));
    CHECK_EQ(picture_draw("nothing", 0, 0, 0xffffff), 0);
    light_box(20, 20, 40, 30, dimmed(RGB(255, 160, 0), 128));
    shot();
    begin();                                                        // 1: letters
    int end = type_over(FONT_MENU, 40, 100, "New game", RGB(238, 174, 0));
    CHECK_EQ(end, 40 + type_width(FONT_MENU, "New game"));
    type_over(FONT_MENU, 400, 100, "New game", RGB(238, 174, 0));
    CHECK(type_light(FONT_MESSAGE, 40, 200, "OFFICE", RGB(100, 200, 50)) > 40);
    type_light(FONT_MESSAGE, 400, 200, "OFFICE", RGB(100, 200, 50));
    ink_set(0, RGB(238, 174, 0), RGB(60, 120, 90));
    type_draw(FONT_MENU, 0, 40, 300, "New game");
    shot();
    begin(); cover_screen(RGB(0, 0, 0), 100); shot();               // 2
    begin(); cover_screen(RGB(32, 64, 192), 128); shot();           // 3
    begin(); cover_screen(RGB(255, 255, 255), 255); shot();         // 4
    begin(); shade_screen(RGB(128, 64, 255), 255); shot();          // 5
    begin(); shade_screen(RGB(0, 0, 0), 51); shot();                // 6
    begin(); cover_screen(RGB(0, 0, 0), 0); shot();                 // 7
    // Another strength or color of the same picture or letter sends nothing.
    begin();
    picture_draw("cross", 100, 100, RGB(255, 24, 0));
    type_light(FONT_MESSAGE, 40, 200, "OFFICE", RGB(10, 20, 30));
    pc_uploaded = 0;
    CHECK_EQ(sheet_flush(), 0);
    CHECK_EQ(pc_uploaded, 0);
    // All that can show at one time fits: once sent, it stays.
    static const char *const names[] = {
        "number_0", "number_1", "number_2", "number_3", "number_4", "number_5", "number_6", "number_7", "number_8", "number_9",
        "bucket1", "bucket2", "bucket3", "bucket4", "bucket5", "cross", "suit_empty", "suit_full", "flash_empty", "flash_full", "flash_beam",
        "w_rpg", "u_gauss", "u_egon", "u_hornetgun", "selection", "u_9mmar", "a_rpg", "a_satchel", "a_snark", "c_rpg", "divider", "item_healthkit",
        "dmg_shock", "dmg_cold", "dmg_poison", "pain_0", "pain_1", "pain_2", "pain_3"};
    for (int again = 0; again < 3; ++again) {
        begin();
        pc_uploaded = 0;
        for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) CHECK(picture_draw(names[i], 200, 200, 0xffffff) > 0);
        CHECK_EQ(sheet_flush(), 0);
    }
    CHECK_EQ(pc_uploaded, 0);
    return 0;
}
