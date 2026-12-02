#include "test_framework.hpp"
#include "common/scaling.hpp"
#include <cmath>

using namespace videsk;

TEST_CASE(Scaling_Fill_WiderVideoCropsSides) {
    // 21:9 (2560x1080) on 16:10 (1920x1200) -> videoAspect=2.37, targetAspect=1.6
    auto r = ComputeScaling(2560, 1080, 1920, 1200, ScalingMode::Fill);
    ASSERT_FALSE(r.needsClear);
    ASSERT_EQ(r.dstRect.left, 0);
    ASSERT_EQ(r.dstRect.top, 0);
    ASSERT_EQ(r.dstRect.right, 1920);
    ASSERT_EQ(r.dstRect.bottom, 1200);
    ASSERT_NEAR(r.srcNorm.top, 0.0f, 1e-5f);
    ASSERT_NEAR(r.srcNorm.bottom, 1.0f, 1e-5f);
    ASSERT_TRUE(r.srcNorm.left > 0.10f && r.srcNorm.right < 0.90f);
    ASSERT_NEAR(r.srcNorm.left + (1.0f - r.srcNorm.right), 1.0f - (1.6f / (2560.0f / 1080.0f)), 1e-4f);
}

TEST_CASE(Scaling_Fill_PortraitVideoCropsTopBottom) {
    // 9:16 (1080x1920) on 16:9 (1920x1080)
    auto r = ComputeScaling(1080, 1920, 1920, 1080, ScalingMode::Fill);
    ASSERT_FALSE(r.needsClear);
    ASSERT_EQ(r.dstRect.right, 1920);
    ASSERT_EQ(r.dstRect.bottom, 1080);
    ASSERT_NEAR(r.srcNorm.left, 0.0f, 1e-5f);
    ASSERT_NEAR(r.srcNorm.right, 1.0f, 1e-5f);
    ASSERT_TRUE(r.srcNorm.top > 0.30f && r.srcNorm.bottom < 0.70f);
}

TEST_CASE(Scaling_Fit_LetterboxAndPillarbox) {
    // 21:9 on 16:9 -> letterbox (top/bottom bars)
    auto r1 = ComputeScaling(2560, 1080, 1920, 1080, ScalingMode::Fit);
    ASSERT_TRUE(r1.needsClear);
    ASSERT_NEAR(r1.srcNorm.left, 0.0f, 1e-5f);
    ASSERT_NEAR(r1.srcNorm.right, 1.0f, 1e-5f);
    ASSERT_EQ(r1.dstRect.left, 0);
    ASSERT_EQ(r1.dstRect.right, 1920);
    ASSERT_TRUE(r1.dstRect.top > 0 && r1.dstRect.bottom < 1080);

    // 9:16 on 16:9 -> pillarbox (left/right bars)
    auto r2 = ComputeScaling(1080, 1920, 1920, 1080, ScalingMode::Fit);
    ASSERT_TRUE(r2.needsClear);
    ASSERT_EQ(r2.dstRect.top, 0);
    ASSERT_EQ(r2.dstRect.bottom, 1080);
    ASSERT_TRUE(r2.dstRect.left > 0 && r2.dstRect.right < 1920);
}

TEST_CASE(Scaling_Stretch_FillsExactWithoutCrop) {
    auto r = ComputeScaling(1080, 1920, 3840, 2160, ScalingMode::Stretch);
    ASSERT_FALSE(r.needsClear);
    ASSERT_NEAR(r.srcNorm.left, 0.0f, 1e-5f);
    ASSERT_NEAR(r.srcNorm.top, 0.0f, 1e-5f);
    ASSERT_NEAR(r.srcNorm.right, 1.0f, 1e-5f);
    ASSERT_NEAR(r.srcNorm.bottom, 1.0f, 1e-5f);
    ASSERT_EQ(r.dstRect.left, 0);
    ASSERT_EQ(r.dstRect.top, 0);
    ASSERT_EQ(r.dstRect.right, 3840);
    ASSERT_EQ(r.dstRect.bottom, 2160);
}
