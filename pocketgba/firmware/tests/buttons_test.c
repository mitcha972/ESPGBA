#include "test_sdk.h"
/* Include the core's real input header to catch frontend/core name collisions. */
typedef uint32_t u32;
typedef uint8_t u8;
#include "../../components/gpsp-core/input.h"
#define BUTTONS_TEST
#include "../main/buttons.c"
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
#define BIT(x) BUTTON_BIT(APP_BUTTON_##x)
#define RETRO(x) (1u << RETRO_DEVICE_ID_JOYPAD_##x)
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
/* The emulated runner expects this symbol, although input never uses CRC. */
uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *data, uint32_t n) { return crc; }

int run_test_case(int test)
{
    reset_buttons(0, 0);
    switch (test) {
    case 0: {
        CHECK(btn_map[0].gba == BUTTON_L);
        const unsigned expected[] = {RETRO(UP), RETRO(DOWN), RETRO(LEFT), RETRO(RIGHT),
            RETRO(A), RETRO(B), RETRO(L), RETRO(R), RETRO(START), RETRO(SELECT)};
        for (unsigned i = 0; i < 10; i++) CHECK(buttons_joypad(1u << i) == expected[i]);
        CHECK(buttons_joypad(BIT(OPTIONS)) == 0);
        break;
    }
    case 1:
        CHECK(!sample_buttons(BIT(A), 100).pressed);
        CHECK(!sample_buttons(0, 1000).pressed);
        CHECK(!sample_buttons(BIT(A), 2000).pressed);
        CHECK(!sample_buttons(BIT(A), 21999).held);
        CHECK(sample_buttons(BIT(A), 22000).pressed == BIT(A));
        CHECK(sample_buttons(0, 23000).held == BIT(A));
        CHECK(sample_buttons(BIT(A), 24000).held == BIT(A));
        CHECK(sample_buttons(0, 25000).held == BIT(A));
        CHECK(!sample_buttons(0, 45000).held);
        break;
    case 2: {
        unsigned combo = BIT(A) | BIT(RIGHT) | BIT(C);
        sample_buttons(combo, 100);
        buttons_state_t state = sample_buttons(combo, 20100);
        CHECK(state.held == combo && state.pressed == combo);
        state = sample_buttons(combo, 1000000);
        CHECK(state.held == combo && !state.pressed);
        CHECK(buttons_joypad(state.held) == (RETRO(A) | RETRO(RIGHT) | RETRO(L)));
        break;
    }
    case 3:
        sample_buttons(BIT(A), 1);
        CHECK(sample_buttons(BIT(A), 20001).pressed == BIT(A));
        buttons_block_held();
        CHECK(!sample_buttons(BIT(A), 2000000).held);
        sample_buttons(0, 2000001);
        CHECK(!sample_buttons(0, 2020001).pressed);
        sample_buttons(BIT(A), 2020002);
        CHECK(sample_buttons(BIT(A), 2040002).pressed == BIT(A));
        break;
    case 4:
        sample_buttons(BIT(OPTIONS) | BIT(A), 100);
        buttons_block_held();
        CHECK(!sample_buttons(BIT(OPTIONS) | BIT(A), 20100).pressed);
        CHECK(!sample_buttons(BIT(OPTIONS) | BIT(A), 1000000).held);
        break;
    case 5:
        reset_buttons(BIT(START), 100);
        CHECK(!sample_buttons(BIT(START), 50000).pressed);
        sample_buttons(0, 50001); sample_buttons(0, 70001);
        sample_buttons(BIT(START), 70002);
        CHECK(sample_buttons(BIT(START), 90002).pressed == BIT(START));
        break;
    case 6:
        CHECK(buttons_navigation(BIT(OPTIONS) | BIT(A)) == BUTTON_NAV_OPTIONS);
        CHECK(buttons_navigation(BIT(B) | BIT(A)) == BUTTON_NAV_BACK);
        CHECK(buttons_navigation(BIT(UP)) == BUTTON_NAV_UP);
        CHECK(buttons_navigation(BIT(DOWN)) == BUTTON_NAV_DOWN);
        CHECK(buttons_navigation(BIT(A)) == BUTTON_NAV_CONFIRM);
        CHECK(buttons_navigation(BIT(START)) == BUTTON_NAV_CONFIRM);
        CHECK(buttons_navigation(BIT(SELECT) | BIT(C) | BIT(D)) == BUTTON_NAV_NONE);
        CHECK(buttons_navigation(0) == BUTTON_NAV_NONE);
        break;
    case 7:
        CHECK(buttons_named("c") == BIT(C) && buttons_named("l") == BIT(C));
        CHECK(buttons_named("d") == BIT(D) && buttons_named("r") == BIT(D));
        CHECK(buttons_named("options") == BIT(OPTIONS) && buttons_named("center") == BIT(OPTIONS));
        CHECK(buttons_named("select") == BIT(SELECT));
        CHECK(!buttons_named("a rubbish") && !buttons_named("") && !buttons_named("reset"));
        break;
    case 8:
        CHECK(buttons_joypad(BIT(UP) | BIT(DOWN) | BIT(A)) == RETRO(A));
        CHECK(buttons_joypad(BIT(LEFT) | BIT(RIGHT) | BIT(START)) == RETRO(START));
        CHECK(buttons_joypad(BIT(UP) | BIT(RIGHT)) == (RETRO(UP) | RETRO(RIGHT)));
        break;
    default: return __LINE__;
    }
    return 0;
}
