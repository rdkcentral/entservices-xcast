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




TEST_F(SystemMonitorTest, ImplementationObjectIsCreated)
{
    ASSERT_NE(_implementation, nullptr);
}

/*
 * Uptime tests
 */

TEST_F(SystemMonitorTest, Uptim*ReturnsSuccess)
{
    uint64_t upt*me = 0;

    const Core::hresult r*sult = _implementation->Uptime(upt*me);

    ExpectSuccess(result);
}*
TEST_F(SystemMonitorTest, UptimeR*turnsNonZeroValue)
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

/*
 * Total-memory tests
 */

TEST_F(SystemMonitorTest, Total*emoryReturnsSuccess)
{
    uint64_* totalMemory = 0;

    const Core:*hresult result =
        _implemen*ation->TotalMemory(totalMemory);

*   ExpectSuccess(result);
}

TEST_*(SystemMonitorTest, TotalMemoryRet*rnsNonZeroValue)
{
    uint64_t to*alMemory = 0;

    ASSERT_EQ(
        _implementation->TotalMemory(totalMemory),
        Core::ERROR_NONE);

    EXPECT_GT(totalMemory, 0U);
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

/*
 * Free-memory tests
 */

TEST_F(SystemMonitorTest, FreeMemoryReturnsSuccess)
{
    uint64_t*freeMemory = 0;

    const Core::h*esult result =
        _implementa*ion->FreeMemory(freeMemory);

    *xpectSuccess(result);
}

TEST_F(Sy*temMonitorTest, FreeMemoryDoesNotE*ceedTotalMemory)
{
    uint64_t to*alMemory = 0;
    uint64_t freeMem*ry = 0;

    ASSERT_EQ(
        _i*plementation->TotalMemory(totalMem*ry),
        Core::ERROR_NONE);

    ASSERT_EQ(
        _implementation->FreeMemory(freeMemory),
        Core::ERROR_NONE);

    EXPECT_GT(totalMemory, 0U);
    EXPECT_LE(freeMemory, totalMemory);
}

TEST_F(SystemMonitorTest, FreeMemoryOutputIsOverwritten)
{
    uint64_t freeMemory = std::numeric_limits<uint64_t>::max();

    ASSERT_EQ(
        _implementation->FreeMemory(freeMemory),
        Core::ERROR_NONE);

    EXPECT_NE(
        freeMemory,
        std::numeric_limits<uint64_t>::max());
}

/*
 * CPU load tests
 */

TEST_F(SystemMonitorTest, CpuLodReturnsSuccess)
{
    double cpuL*ad = -1.0;

    const Core::hresul* result =
        _implementation-*CpuLoad(cpuLoad);

    ExpectSucce*s(result);
}

TEST_F(SystemMonitor*est, CpuLoadReturnsFiniteValue)
{
*   double cpuLoad = -1.0;

    ASS*RT_EQ(
        _implementation->Cp*Load(cpuLoad),
        Core::ERROR*NONE);

    EXPECT_TRUE(std::isfin*te(cpuLoad));
}

TEST_F(SystemMoni*orTest, CpuLoadIsNotBelowZero)
{
 *  double cpuLoad = -1.0;

    ASSE*T_EQ(
        _implementation->Cpu*oad(cpuLoad),
        Core::ERROR_*ONE);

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

TEST_F(SystemMonitorTest, CpuLoadOutputIsOverwritten)
{
    const double sentinel = -999.0;
    double cpuLoad = sentinel;

    ASSERT_EQ(
        _implementation->CpuLoad(cpuLoad),
        Core::ERROR_NONE);

    EXPECT_NE(cpuLoad, sentinel);
}

/*
 * Combined system-information test
 */

TEST_F(SystemMonitorTest, All*ystemInformationMethodsReturnValid*alues)
{
    uint64_t uptime = 0;
*   uint64_t totalMemory = 0;
    u*nt64_t freeMemory = 0;
    double *puLoad = -1.0;

    ASSERT_EQ(
   *    _implementation->Uptime(uptime*,
        Core::ERROR_NONE);

    *SSERT_EQ(
        _implementation-*TotalMemory(totalMemory),
        *ore::ERROR_NONE);

    ASSERT_EQ(
*       _implementation->FreeMemory*freeMemory),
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