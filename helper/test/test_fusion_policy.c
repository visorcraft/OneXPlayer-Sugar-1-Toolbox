/* Plain asserts, no framework: this is the grammar the helper and the app
 * agree on, so a wrong reading here is a wrong request on the device. */

#include "../src/fusion_policy.h"

#include <assert.h>
#include <stdio.h>

static void geometry_accepts_the_stock_canvas_and_both_panels(void) {
    fusion_geometry_t g;
    assert(fusion_policy_parse_geometry("3400,1080,320,0:2160,1:1240", &g) == 0);
    assert(g.width == 3400);
    assert(g.height == 1080);
    assert(g.density_dpi == 320);
    assert(g.panel_count == 2);
    assert(g.panel_stack[0] == 0);
    assert(g.panel_width[0] == 2160);
    assert(g.panel_stack[1] == 1);
    assert(g.panel_width[1] == 1240);
}

static void geometry_accepts_one_panel(void) {
    fusion_geometry_t g;
    assert(fusion_policy_parse_geometry("3400,1080,320,0:2160", &g) == 0);
    assert(g.panel_count == 1);
}

static void geometry_rejects_malformed_input(void) {
    fusion_geometry_t g;
    assert(fusion_policy_parse_geometry("", &g) != 0);
    assert(fusion_policy_parse_geometry("3400", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,0", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,0:", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,0:0", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,0:2160,0:1240", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,0:2160,1:1240,2:100", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,0:4000", &g) != 0);
    assert(fusion_policy_parse_geometry("3400,1080,320,0:2160 ", &g) != 0);
    assert(fusion_policy_parse_geometry("0,1080,320,0:2160", &g) != 0);
    assert(fusion_policy_parse_geometry(NULL, &g) != 0);
}

static void touch_accepts_one_pointer(void) {
    fusion_touch_t t;
    assert(fusion_policy_parse_touch("0,0,1,0:300:200:1.0:1", &t) == 0);
    assert(t.action == 0);
    assert(t.action_index == 0);
    assert(t.count == 1);
    assert(t.id[0] == 0);
    assert(t.x[0] == 300.0f);
    assert(t.y[0] == 200.0f);
    assert(t.pressure[0] == 1.0f);
    assert(t.tool[0] == 1);
}

static void touch_accepts_two_pointers(void) {
    fusion_touch_t t;
    assert(fusion_policy_parse_touch("5,1,2,0:100:200:0.5:1,1:2500:300:1:1", &t) == 0);
    assert(t.action == 5);
    assert(t.action_index == 1);
    assert(t.count == 2);
    assert(t.id[1] == 1);
    assert(t.x[1] == 2500.0f);
}

static void touch_rejects_malformed_input(void) {
    fusion_touch_t t;
    assert(fusion_policy_parse_touch("", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,0:300:200:1.0", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,0:300:200:1.0:1,", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,2,0:1:1:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("5,1,1,0:1:1:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("2,0,2,0:1:1:1:1,0:2:2:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("9,0,1,0:1:1:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,99:1:1:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,0:1:1:2:1", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,0:-1:1:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,11,0:1:1:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,0:1:1:1:99", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,0:nan:1:1:1", &t) != 0);
    assert(fusion_policy_parse_touch("0,0,1,0:1:1:1:1 ", &t) != 0);
    assert(fusion_policy_parse_touch(NULL, &t) != 0);
}

int main(void) {
    geometry_accepts_the_stock_canvas_and_both_panels();
    geometry_accepts_one_panel();
    geometry_rejects_malformed_input();
    touch_accepts_one_pointer();
    touch_accepts_two_pointers();
    touch_rejects_malformed_input();
    printf("fusion_policy: all checks passed\n");
    return 0;
}
