/**
 * @file test_parent_alias.c
 * @brief The deprecated v4.1 names still select the v4.2 feature (W4 / D19)
 *
 * Compiled with SM_FEATURE_HSM=1U and SM_HSM_MAX_DEPTH=3U and WITHOUT the new
 * names (see tests/CMakeLists.txt, which also silences the expected
 * deprecation #warning for this one target). Header-only: nothing here links
 * the framework library.
 */
#include "unity.h"
#include "sm_framework/sm_framework.h"

#ifndef SM_FEATURE_PARENT_FALLBACK
#error "alias did not define SM_FEATURE_PARENT_FALLBACK"
#endif
#ifndef SM_PARENT_MAX_DEPTH
#error "alias did not define SM_PARENT_MAX_DEPTH"
#endif

void setUp(void) { }
void tearDown(void) { }

void test_old_feature_name_selects_new_feature(void)
{
    TEST_ASSERT_EQUAL_UINT(1U, SM_FEATURE_PARENT_FALLBACK);
}

void test_old_depth_name_sets_new_depth(void)
{
    TEST_ASSERT_EQUAL_UINT(3U, SM_PARENT_MAX_DEPTH);
}

void test_parent_field_exists_under_old_name(void)
{
    SM_StateDesc_t d = { NULL, NULL, NULL, 0U, 0U, 5U };
    TEST_ASSERT_EQUAL_UINT16(5U, d.parent);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_old_feature_name_selects_new_feature);
    RUN_TEST(test_old_depth_name_sets_new_depth);
    RUN_TEST(test_parent_field_exists_under_old_name);
    return UNITY_END();
}
