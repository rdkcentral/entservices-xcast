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
        _implementation.reset();
        // _implementation = nullptr; // Not needed after reset()
    }
}

void SystemMonitorTest::ExpectSuccess(const Core::hresult result) const
{
    EXPECT_EQ(result, Core::ERROR_NONE);
}

    std::unique_ptr<SystemMonitorImplementation> _implementation;
};

TEST_F(SystemMonitorTest, ImplementationObjectIsCreated)
{
    ASSERT_NE(_implementation, nullptr);
}

TEST_F(SystemMonitorTest, UptimeReturnsSuccess)
{
    uint64_t uptime = 0;

    const Core::hresult result = _implementation->Uptime(uptime);

    ExpectSuccess(result);
}
TEST_F(SystemMonitorTest, UptimeReturnsNonZeroValue)
{
    uint64_t uptime = 0;

    ASSERT_EQ(_implementation->Uptime(uptime), Core::ERROR_NONE);

    EXPECT_GT(uptime, 0U);
}
TEST_F(SystemMonitorTest, ConsecutiveUptimeCallsDoNotDecrease)
{
    uint64_t firstUptime = 0;
    uint64_t secondUptime = 0;

    ASSERT_EQ(_implementation->Uptime(firstUptime), Core::ERROR_NONE);

    std::this_thread::sleep_for(std::chrono::milliseconds(10));

    ASSERT_EQ(_implementation->Uptime(secondUptime), Core::ERROR_NONE);

    EXPECT_GE(secondUptime, firstUptime);
}

TEST_F(SystemMonitorTest, TotalMemorySuccess)
{
    uint32_t memory = 0;

    uint32_t result = _implementation->TotalMemory(memory);

    EXPECT_EQ(Core::ERROR_NONE, result);
    EXPECT_GE(memory, 0);
}
TEST_F(SystemMonitorTest, TotalMemoryNonZero)
{
    uint32_t memory = 0;

    ASSERT_EQ(_implementation->TotalMemory(memory), Core::ERROR_NONE);

    EXPECT_GT(memory, 0U);
}

TEST_F(SystemMonitorTest, TotalMemoryIsStableAcrossConsecutiveCalls)
{
    uint64_t firstTotal = 0;
    uint64_t secondTotal = 0;

    ASSERT_EQ(
        _implementation->TotalMemory(firstTotal),
        Core::ERROR_NONE);

    ASSERT_EQ(
        _implementation->TotalMemory(secondTotal),
        Core::ERROR_NONE);

    EXPECT_EQ(secondTotal, firstTotal);
}



TEST_F(SystemMonitorTest, FreeMemorySuccess)
{
    uint32_t memory = 0;

    uint32_t result = _implementation->FreeMemory(memory);

    EXPECT_EQ(Core::ERROR_NONE, result);
    EXPECT_GE(memory, 0);
}
TEST_F(SystemMonitorTest, FreeMemoryNonZero)
{
    uint32_t memory = 0;

    ASSERT_EQ(_implementation->FreeMemory(memory), Core::ERROR_NONE);

    EXPECT_GT(memory, 0U);
}


TEST_F(SystemMonitorTest, FreeMemoryDoesNotExceedTotalMemory)
{
    uint64_t totalMemory = 0;
    uint64_t freeMemory = 0;

    ASSERT_EQ(
        _implementation->TotalMemory(totalMemory),
        Core::ERROR_NONE);

    ASSERT_EQ(
        _implementation->FreeMemory(freeMemory),
        Core::ERROR_NONE);

    EXPECT_GT(totalMemory, 0U);
    EXPECT_LE(freeMemory, totalMemory);
}


TEST_F(SystemMonitorTest, CpuLoadSuccess)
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
TEST_F(SystemMoni*orTest, CpuLoadIsNotBelowZero)
{
    double cpuLoad = -1.0;

    ASSE*T_EQ(
        _implementation->CpuLoad(cpuLoad),
        Core::ERROR_NONE);

    EXPECT_GE(cpuLoad, 0.0);
}

TEST_F(SystemMonitorTest, CpuLoadDoesNotExceedHundredPercent)
{
    double cpuLoad = -1.0;

    ASSERT_EQ(
        _implementation->CpuLoad(cpuLoad),
        Core::ERROR_NONE);

    EXPECT_LE(cpuLoad, 100.0);
}

TEST_F(SystemMonitorTest, AllSystemInformationMethodsReturnValidValues)
{
    uint64_t uptime = 0;
    uint64_t totalMemory = 0;
    uint64_t freeMemory = 0;
    double cpuLoad = -1.0;

    ASSERT_EQ(
    _implementation->Uptime(uptime),
        Core::ERROR_NONE);

    ASSERT_EQ(
        _implementation->TotalMemory(totalMemory),
        Core::ERROR_NONE);

    ASSERT_EQ(
        _implementation->FreeMemory(freeMemory),
        Core::ERROR_NONE);

    ASSERT_EQ(
        _implementation->CpuLoad(cpuLoad),
        Core::ERROR_NONE);

    EXPECT_GT(uptime, 0U);
    EXPECT_GT(totalMemory, 0U);
    EXPECT_LE(freeMemory, totalMemory);
    EXPECT_GE(cpuLoad, 0.0);
    EXPECT_LE(cpuLoad, 100.0);
}

} // namespace Tests
} // namespace Plugin
} // namespace WPEFramework
