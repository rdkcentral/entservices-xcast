#include <cstdint>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "SystemMonitorImplementation.h"

namespace WPEFramework {
namespace Plugin {
namespace Tests {

class SystemMonitorNotificationMock : public Exchange::ISystemMonitor::INotification {
public:
    BEGIN_INTERFACE_MAP(SystemMonitorNotificationMock)
        INTERFACE_ENTRY(Exchange::ISystemMonitor::INotification)
    END_INTERFACE_MAP

    MOCK_METHOD(void, OnHighCpuUsage, (const double cpuUsage, const double threshold), (override));
    MOCK_METHOD(void, OnLowMemory, (const uint64_t freeMemory, const double threshold), (override));
};

class SystemMonitorNotificationTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        _implementation = Core::ServiceType<SystemMonitorImplementation>::Create<Exchange::ISystemMonitor>();
        ASSERT_NE(_implementation, nullptr);
        ASSERT_EQ(_implementation->Register(&_notification), Core::ERROR_NONE);
    }

    void TearDown() override
    {
        if (_implementation != nullptr) {
            EXPECT_EQ(_implementation->Unregister(&_notification), Core::ERROR_NONE);
            _implementation->Release();
            _implementation = nullptr;
        }
    }

    Core::Sink<::testing::StrictMock<SystemMonitorNotificationMock>> _notification;
    Exchange::ISystemMonitor* _implementation = nullptr;
};

TEST_F(SystemMonitorNotificationTest, TriggerCpuNotificationNotifiesHighCpuUsage)
{
    EXPECT_CALL(_notification, OnHighCpuUsage(::testing::DoubleEq(95.0), ::testing::DoubleEq(90.0)))
        .Times(1);
    EXPECT_CALL(_notification, OnLowMemory(::testing::_, ::testing::_)).Times(0);

    EXPECT_EQ(_implementation->TriggerCpuNotification(), Core::ERROR_NONE);
}

TEST_F(SystemMonitorNotificationTest, TriggerMemoryNotificationNotifiesLowMemory)
{
    EXPECT_CALL(_notification, OnLowMemory(65122304ULL, ::testing::DoubleEq(90.0)))
        .Times(1);
    EXPECT_CALL(_notification, OnHighCpuUsage(::testing::_, ::testing::_)).Times(0);

    EXPECT_EQ(_implementation->TriggerMemoryNotification(), Core::ERROR_NONE);
}

} // namespace Tests
} // namespace Plugin
} // namespace WPEFramework
