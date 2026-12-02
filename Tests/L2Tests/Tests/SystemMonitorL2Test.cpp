#include <cmath>
#include <cstdint>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "SystemMonitor.h"
#include "SystemMonitorImplementation.h"

#include "COMLinkMock.h"
#include "ServiceMock.h"

namespace WPEFramework {
namespace Plugin {
namespace Tests {

class SystemMonitorL2NotificationMock : public Exchange::ISystemMonitor::INotification {
public:
    BEGIN_INTERFACE_MAP(SystemMonitorL2NotificationMock)
        INTERFACE_ENTRY(Exchange::ISystemMonitor::INotification)
    END_INTERFACE_MAP

    MOCK_METHOD(void, OnHighCpuUsage, (const double cpuUsage, const double threshold), (override));
    MOCK_METHOD(void, OnLowMemory, (const uint64_t freeMemory, const double threshold), (override));
};

class SystemMonitorL2Test : public ::testing::Test {
protected:
    void SetUp() override
    {
        _plugin = Core::ServiceType<SystemMonitor>::Create<SystemMonitor>();
        ASSERT_NE(_plugin, nullptr);

        ON_CALL(_service, ConfigLine())
            .WillByDefault(::testing::Return(R"({"root":{"mode":"Local"}})"));
        ON_CALL(_service, Callsign())
            .WillByDefault(::testing::Return("org.rdk.SystemMonitor"));
        ON_CALL(_service, COMLink()).WillByDefault(::testing::Return(&_comLink));
        ON_CALL(_comLink, RemoteConnection(::testing::_))
            .WillByDefault(::testing::Return(nullptr));

        EXPECT_CALL(_service, AddRef()).Times(1);
        EXPECT_CALL(_service, Release()).Times(1);
        EXPECT_CALL(_comLink, Register(::testing::A<RPC::IRemoteConnection::INotification*>()))
            .Times(1);
#ifdef USE_THUNDER_R4
        EXPECT_CALL(_comLink, Unregister(::testing::A<const RPC::IRemoteConnection::INotification*>()))
            .Times(1);
#else
        EXPECT_CALL(_comLink, Unregister(::testing::A<RPC::IRemoteConnection::INotification*>()))
            .Times(1);
#endif
    }

    void TearDown() override
    {
        Deinitialize();
        if (_plugin != nullptr) {
            _plugin->Release();
            _plugin = nullptr;
        }
    }

    string Initialize(const bool failInstantiation = false)
    {
        const auto instantiate = [failInstantiation](const RPC::Object& object, uint32_t& connectionId) -> void* {
            EXPECT_EQ(object.ClassName(), "SystemMonitorImplementation");
            EXPECT_EQ(object.Interface(), Exchange::ISystemMonitor::ID);
            connectionId = 0;
            if (failInstantiation) {
                return nullptr;
            }

            // Keep the actual implementation in process; only Thunder hosting is mocked.
            return Core::ServiceType<SystemMonitorImplementation>::Create<Exchange::ISystemMonitor>();
        };

#ifdef USE_THUNDER_R4
        EXPECT_CALL(_comLink, Instantiate(::testing::_, ::testing::_, ::testing::_))
#else
        EXPECT_CALL(_comLink, Instantiate(::testing::_, ::testing::_, ::testing::_, ::testing::_, ::testing::_))
#endif
            .WillOnce(::testing::WithArgs<0, 2>(::testing::Invoke(instantiate)));

        const string result = _plugin->Initialize(&_service);
        _initialized = result.empty();
        if (_initialized) {
            _monitor = static_cast<Exchange::ISystemMonitor*>(
                _plugin->QueryInterface(Exchange::ISystemMonitor::ID));
        }
        return result;
    }

    void Deinitialize()
    {
        if (_monitor != nullptr) {
            if (_notificationRegistered) {
                EXPECT_EQ(_monitor->Unregister(&_notification), Core::ERROR_NONE);
                _notificationRegistered = false;
            }
            _monitor->Release();
            _monitor = nullptr;
        }
        if (_initialized) {
            _plugin->Deinitialize(&_service);
            _initialized = false;
        }
    }

    Core::hresult RegisterNotification()
    {
        const Core::hresult result = _monitor->Register(&_notification);
        _notificationRegistered = (result == Core::ERROR_NONE);
        return result;
    }

    Core::hresult UnregisterNotification()
    {
        const Core::hresult result = _monitor->Unregister(&_notification);
        if (result == Core::ERROR_NONE) {
            _notificationRegistered = false;
        }
        return result;
    }

    ::testing::NiceMock<ServiceMock> _service;
    ::testing::NiceMock<COMLinkMock> _comLink;
    Core::Sink<::testing::StrictMock<SystemMonitorL2NotificationMock>> _notification;
    SystemMonitor* _plugin = nullptr;
    Exchange::ISystemMonitor* _monitor = nullptr;
    bool _initialized = false;
    bool _notificationRegistered = false;
};

TEST_F(SystemMonitorL2Test, InitializationExposesImplementationInterface)
{
    ASSERT_TRUE(Initialize().empty());
    ASSERT_NE(_monitor, nullptr);
}

TEST_F(SystemMonitorL2Test, InitializationFailsWhenImplementationCannotBeCreated)
{
    EXPECT_EQ(Initialize(true), "SystemMonitor plugin could not be initialised");
    EXPECT_EQ(_monitor, nullptr);
    EXPECT_EQ(_plugin->QueryInterface(Exchange::ISystemMonitor::ID), nullptr);
}

TEST_F(SystemMonitorL2Test, AggregatedInterfaceReturnsNondecreasingUptime)
{
    ASSERT_TRUE(Initialize().empty());
    ASSERT_NE(_monitor, nullptr);

    uint64_t firstUptime = 0;
    uint64_t secondUptime = 0;
    ASSERT_EQ(_monitor->Uptime(firstUptime), Core::ERROR_NONE);
    ASSERT_EQ(_monitor->Uptime(secondUptime), Core::ERROR_NONE);

    EXPECT_GT(firstUptime, 0U);
    EXPECT_GE(secondUptime, firstUptime);
}

TEST_F(SystemMonitorL2Test, AggregatedInterfaceReturnsConsistentMemoryValues)
{
    ASSERT_TRUE(Initialize().empty());
    ASSERT_NE(_monitor, nullptr);

    uint64_t totalMemory = 0;
    uint64_t freeMemory = 0;
    ASSERT_EQ(_monitor->TotalMemory(totalMemory), Core::ERROR_NONE);
    ASSERT_EQ(_monitor->FreeMemory(freeMemory), Core::ERROR_NONE);

    EXPECT_GT(totalMemory, 0U);
    EXPECT_LE(freeMemory, totalMemory);
}

TEST_F(SystemMonitorL2Test, AggregatedInterfaceReturnsFiniteNonnegativeCpuLoad)
{
    ASSERT_TRUE(Initialize().empty());
    ASSERT_NE(_monitor, nullptr);

    double cpuLoad = -1.0;
    ASSERT_EQ(_monitor->CpuLoad(cpuLoad), Core::ERROR_NONE);

    EXPECT_TRUE(std::isfinite(cpuLoad));
    EXPECT_GE(cpuLoad, 0.0);
}

TEST_F(SystemMonitorL2Test, CpuTriggerNotifiesSubscriberUntilUnregistered)
{
    ASSERT_TRUE(Initialize().empty());
    ASSERT_NE(_monitor, nullptr);
    ASSERT_EQ(RegisterNotification(), Core::ERROR_NONE);

    EXPECT_CALL(_notification, OnHighCpuUsage(::testing::DoubleEq(95.0), ::testing::DoubleEq(90.0)))
        .Times(1);
    EXPECT_CALL(_notification, OnLowMemory(::testing::_, ::testing::_)).Times(0);

    EXPECT_EQ(_monitor->TriggerCpuNotification(), Core::ERROR_NONE);
    ASSERT_EQ(UnregisterNotification(), Core::ERROR_NONE);
    EXPECT_EQ(_monitor->TriggerCpuNotification(), Core::ERROR_NONE);
}

TEST_F(SystemMonitorL2Test, MemoryTriggerNotifiesSubscriberUntilUnregistered)
{
    ASSERT_TRUE(Initialize().empty());
    ASSERT_NE(_monitor, nullptr);
    ASSERT_EQ(RegisterNotification(), Core::ERROR_NONE);

    EXPECT_CALL(_notification, OnLowMemory(65122304ULL, ::testing::DoubleEq(90.0)))
        .Times(1);
    EXPECT_CALL(_notification, OnHighCpuUsage(::testing::_, ::testing::_)).Times(0);

    EXPECT_EQ(_monitor->TriggerMemoryNotification(), Core::ERROR_NONE);
    ASSERT_EQ(UnregisterNotification(), Core::ERROR_NONE);
    EXPECT_EQ(_monitor->TriggerMemoryNotification(), Core::ERROR_NONE);
}

TEST_F(SystemMonitorL2Test, DeinitializationRemovesAggregatedInterface)
{
    ASSERT_TRUE(Initialize().empty());
    ASSERT_NE(_monitor, nullptr);

    Deinitialize();

    EXPECT_EQ(_plugin->QueryInterface(Exchange::ISystemMonitor::ID), nullptr);
}

} // namespace Tests
} // namespace Plugin
} // namespace WPEFramework