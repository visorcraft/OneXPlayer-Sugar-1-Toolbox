/* Overlay permission policy tests. Pure validation, no process execution. */
#include <stdio.h>
#include <string.h>

#include "../src/overlay_policy.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                    \
    } while (0)

#define CHECK_EQ(got, want)                                                  \
    do {                                                                     \
        checks++;                                                            \
        long g_ = (long)(got), w_ = (long)(want);                            \
        if (g_ != w_) {                                                      \
            failures++;                                                      \
            printf("FAIL %s:%d  %s == %ld, wanted %ld\n", __FILE__,          \
                   __LINE__, #got, g_, w_);                                  \
        }                                                                    \
    } while (0)

static void test_only_the_own_package_is_allowed(void) {
    CHECK_EQ(overlay_policy_package_allowed("com.visorcraft.sugar1toolbox"), 0);
    CHECK_EQ(overlay_policy_package_allowed("com.visorcraft.other"), -1);
    CHECK_EQ(overlay_policy_package_allowed("com.visorcraft.sugar1toolbox.extra"), -1);
    CHECK_EQ(overlay_policy_package_allowed("bad-package"), -1);
    CHECK_EQ(overlay_policy_package_allowed(""), -1);
    CHECK_EQ(overlay_policy_package_allowed(NULL), -1);
}

static void test_readback_requires_the_overlay_mode_to_be_allow(void) {
    CHECK_EQ(overlay_policy_readback_allowed("SYSTEM_ALERT_WINDOW: allow"), 0);
    CHECK_EQ(overlay_policy_readback_allowed("SYSTEM_ALERT_WINDOW: allow\n"), 0);
    CHECK_EQ(overlay_policy_readback_allowed("SYSTEM_ALERT_WINDOW: allow; time=1s ago\n"), 0);
    CHECK_EQ(overlay_policy_readback_allowed("SYSTEM_ALERT_WINDOW: allow time=1s ago\n"), 0);
}

static void test_readback_rejects_default_and_malformed_output(void) {
    const char *bad[] = {
        "",
        "SYSTEM_ALERT_WINDOW: default\n",
        "SYSTEM_ALERT_WINDOW: deny\n",
        "SYSTEM_ALERT_WINDOW: ignore\n",
        "SYSTEM_ALERT_WINDOW: foreground\n",
        "SYSTEM_ALERT_WINDOW: foreground; time=1s ago\n",
        "allow\n",
        "OTHER_OP: allow\n",
        "SYSTEM_ALERT_WINDOW: allowed\n",
        "SYSTEM_ALERT_WINDOW: allow; time=1s ago\nSYSTEM_ALERT_WINDOW: default\n",
        "SYSTEM_ALERT_WINDOW: allow\nSYSTEM_ALERT_WINDOW: default\n",
        "SYSTEM_ALERT_WINDOW: allow\n\n",
    };
    CHECK_EQ(overlay_policy_readback_allowed(NULL), -1);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(overlay_policy_readback_allowed(bad[i]), -1);
    }
}

int main(void) {
    test_only_the_own_package_is_allowed();
    test_readback_requires_the_overlay_mode_to_be_allow();
    test_readback_rejects_default_and_malformed_output();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
