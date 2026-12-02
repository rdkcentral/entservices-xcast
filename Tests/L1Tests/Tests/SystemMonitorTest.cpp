#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <chrono>

#include <cstdint>
#include <memory>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "SystemMonitorImplementation.h"

namespace WPEFramework {
namespace Plugin {
namespace Tests {

class SystemMonitorTest : public ::testing::Test {
protected:
    SystemMonitorTest() = default;
    ~SystemMonitorTest() override = default;

    void SystemMonitorTest::SetUp()
{
    _implementation = std::make_unique<SystemMonitorImplementation>();

    ASSERT_NE(_implementation, nullptr);
}

void SystemMonitorTest::TearDown()
{
    if (_implementation != nullptr) {
        _implementation->Release();
        _implementation = nullptr;
    }
}

void SystemMonitorTest::ExpectSuccess(const Core::hresult result) const
{
    EXPECT_EQ(result, Core::ERROR_NONE);
}

    std::unique_ptr<SystemMonitorImplementation> _implementation;
};

} // namespace Tests
} // namespace Plugin
} // namespace WPEFramework

TEST_F(SystemMonitorTest, GetTotalMemorySuccess)
{
    uint32_t memory = 0;

    uint32_t result = _implementation->TotalMemory(memory);

    EXPECT_EQ(Core::ERROR_NONE, result);
    EXPECT_GE(memory, 0);
}
TEST_F(SystemMonitorTest, GetTotalMemoryNonZero)
{
    uint32_t memory = 0;

    ASSERT_EQ(_implementation->TotalMemory(memory), Core::ERROR_NONE);

    EXPECT_GT(memory, 0U);
}

TEST_F(SystemMonitorTest, GetFreeMemorySuccess)
{
    uint32_t memory = 0;

    uint32_t result = _implementation->FreeMemory(memory);

    EXPECT_EQ(Core::ERROR_NONE, result);
    EXPECT_GE(memory, 0);
}
TEST_F(SystemMonitorTest, GetFreeMemoryNonZero)
{
    uint32_t memory = 0;

    ASSERT_EQ(_implementation->FreeMemory(memory), Core::ERROR_NONE);

    EXPECT_GT(memory, 0U);
}
TEST_F(SystemMonitorTest, GetCpuLoadSuccess)
{
    double cpuLoad = 0.0;

    uint32_t result = _implementation->CpuLoad(cpuLoad);

    EXPECT_EQ(Core::ERROR_NONE, result);
    EXPECT_GE(cpuLoad, 0.0);
}
TEST_F(SystemMonitorTest, GetCpuLoadFinite)
{
    double cpuLoad = 0.0;

    ASSERT_EQ(_implementation->CpuLoad(cpuLoad), Core::ERROR_NONE);

    EXPECT_TRUE(std::isfinite(cpuLoad));
}
TEST_F(SystemMonitorTest, GetUptimeSuccess)
{
    uint64_t uptime = 0;

    uint32_t result = _implementation->Uptime(uptime);

    EXPECT_EQ(Core::ERROR_NONE, result);
    EXPECT_GE(uptime, 0U);
}
TEST_F(SystemMonitorTest, GetUptimeFinite)
{
    uint64_t uptime = 0;

    ASSERT_EQ(_implementation->Uptime(uptime), Core::ERROR_NONE);

    EXPECT_TRUE(std::isfinite(static_cast<double>(uptime)));
}
TEST_F(SystemMonitorTest, GetUptimeNonZero)
{
    uint64_t uptime = 0;

    ASSERT_EQ(_implementation->Uptime(uptime), Core::ERROR_NONE);

    EXPECT_GT(uptime, 0U);
}
TEST_F(SystemMonitorTest, GetUptimeZero)
{
    uint64_t uptime = 0;

    ASSERT_EQ(_implementation->Uptime(uptime), Core::ERROR_NONE);

    EXPECT_EQ(uptime, 0U);
}
