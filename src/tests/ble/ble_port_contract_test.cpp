// Conformance tests for the BrainFlow BLE port (src/ble/include/brainflow_ble/brainflow_ble.h).
//
// The suite runs against whichever adapter ble_port binds. By default that is the mock adapter
// (BRAINFLOW_BLE_MOCK_PATH, set by CMake). To run it against another adapter, point
// BRAINFLOW_BLE_LIB at it, e.g. the btleplug adapter:
//   BRAINFLOW_BLE_LIB=compiled/libbrainflow_ble.so build/tests/brainflow_tests
//   --gtest_filter='BlePort*'
// Tests that need a Bluetooth adapter skip when none is present. Tests that need the simulated
// Ganglion run only on the mock adapter.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "ble_port.h"

namespace
{
    const char *GANGLION_SERVICE = "0000fe84-0000-1000-8000-00805f9b34fb";
    const char *GANGLION_WRITE_CHAR = "2d30c083-f39f-4ce6-923f-3484ea480596";
    const char *GANGLION_NOTIFY_CHAR = "2d30c082-f39f-4ce6-923f-3484ea480596";
    const char *DEVICE_INFO_SERVICE = "0000180a-0000-1000-8000-00805f9b34fb";
    const char *SOFTWARE_REVISION_CHAR = "00002a28-0000-1000-8000-00805f9b34fb";

    class SelectBleAdapter : public testing::Environment
    {
    public:
        void SetUp () override
        {
#ifdef BRAINFLOW_BLE_MOCK_PATH
            const char *current = std::getenv ("BRAINFLOW_BLE_LIB");
            if ((current == NULL) || (current[0] == '\0'))
            {
#ifdef _WIN32
                _putenv_s ("BRAINFLOW_BLE_LIB", BRAINFLOW_BLE_MOCK_PATH);
#else
                setenv ("BRAINFLOW_BLE_LIB", BRAINFLOW_BLE_MOCK_PATH, 1);
#endif
            }
#endif
        }
    };

    testing::Environment *const select_adapter_env =
        testing::AddGlobalTestEnvironment (new SelectBleAdapter);

    bf_ble_uuid_t uuid (const char *s)
    {
        bf_ble_uuid_t u;
        memset (&u, 0, sizeof (u));
        strncpy (u.value, s, BF_BLE_UUID_STR_LEN - 1);
        return u;
    }

    std::string upper (const char *s)
    {
        std::string out (s);
        for (auto &c : out)
        {
            c = (char)toupper ((unsigned char)c);
        }
        return out;
    }

    template <typename F>
    bool finishes_within (std::chrono::milliseconds timeout, F f)
    {
        auto fut = std::async (std::launch::async, f);
        return fut.wait_for (timeout) == std::future_status::ready;
    }

    struct ScanRecorder
    {
        const BlePortApi *api = NULL;
        std::thread::id caller;
        std::mutex m;
        std::condition_variable cv;
        std::atomic<int> starts {0};
        std::atomic<int> stops {0};
        std::atomic<int> found {0};
        std::atomic<bool> callback_on_caller_thread {false};
        std::vector<std::string> names;
        bf_ble_peripheral_t kept = NULL; // first "Ganglion" peripheral, owned by the test
        std::mutex *extra_lock = NULL;   // if set, held during the found callback

        static void on_start (bf_ble_adapter_t, void *ud)
        {
            auto *self = (ScanRecorder *)ud;
            self->check_thread ();
            self->starts++;
            self->cv.notify_all ();
        }

        static void on_stop (bf_ble_adapter_t, void *ud)
        {
            auto *self = (ScanRecorder *)ud;
            self->check_thread ();
            self->stops++;
            self->cv.notify_all ();
        }

        static void on_found (bf_ble_adapter_t, bf_ble_peripheral_t p, void *ud)
        {
            auto *self = (ScanRecorder *)ud;
            self->check_thread ();
            std::unique_lock<std::mutex> extra;
            if (self->extra_lock)
            {
                extra = std::unique_lock<std::mutex> (*self->extra_lock);
            }
            char *name = self->api->peripheral_identifier (p);
            std::string n = name ? name : "";
            self->api->free (name);
            bool keep = false;
            {
                std::lock_guard<std::mutex> lk (self->m);
                self->names.push_back (n);
                if (self->kept == NULL && n.rfind ("Ganglion", 0) == 0)
                {
                    self->kept = p;
                    keep = true;
                }
            }
            if (!keep)
            {
                self->api->peripheral_release_handle (p);
            }
            self->found++;
            self->cv.notify_all ();
        }

        void check_thread ()
        {
            if (std::this_thread::get_id () == caller)
            {
                callback_on_caller_thread = true;
            }
        }

        template <typename Pred>
        bool wait (Pred pred, std::chrono::milliseconds timeout = std::chrono::milliseconds (3000))
        {
            std::unique_lock<std::mutex> lk (m);
            return cv.wait_for (lk, timeout, pred);
        }
    };

    struct NotifyRecorder
    {
        std::mutex m;
        std::condition_variable cv;
        std::atomic<int> count {0};
        std::atomic<size_t> last_size {0};
        std::string last_service;
        std::string last_characteristic;

        static void on_notify (bf_ble_peripheral_t, bf_ble_uuid_t service,
            bf_ble_uuid_t characteristic, const uint8_t *data, size_t size, void *ud)
        {
            auto *self = (NotifyRecorder *)ud;
            {
                std::lock_guard<std::mutex> lk (self->m);
                self->last_service = service.value;
                self->last_characteristic = characteristic.value;
            }
            (void)data;
            self->last_size = size;
            self->count++;
            self->cv.notify_all ();
        }
    };
}

class BlePortTest : public testing::Test
{
protected:
    const BlePortApi *api = NULL;

    void SetUp () override
    {
        std::string error;
        api = ble_port::get (&error);
        ASSERT_NE (api, nullptr) << error;
    }

    bf_ble_adapter_t adapter_or_skip ()
    {
        if (api->adapter_get_count () == 0)
        {
            return NULL;
        }
        return api->adapter_get_handle (0);
    }

    bool is_mock () const
    {
        return std::string (api->get_backend_name ()) == "mock";
    }
};

TEST_F (BlePortTest, BindsAdapterWithMatchingApiVersion)
{
    EXPECT_EQ (api->get_api_version (), BF_BLE_API_VERSION);
    ASSERT_NE (api->get_backend_name (), nullptr);
    EXPECT_GT (strlen (api->get_backend_name ()), 0u);
}

TEST_F (BlePortTest, NullHandlesFailCleanly)
{
    bool connected = true;
    bf_ble_service_t service;
    bf_ble_manufacturer_data_t md;
    uint8_t *data = (uint8_t *)0x1;
    size_t len = 7;
    bf_ble_uuid_t u = uuid (GANGLION_SERVICE);

    EXPECT_EQ (api->adapter_scan_start (NULL), BF_BLE_FAILURE);
    EXPECT_EQ (api->adapter_scan_stop (NULL), BF_BLE_FAILURE);
    EXPECT_EQ (api->adapter_set_callback_on_scan_found (NULL, NULL, NULL), BF_BLE_FAILURE);
    EXPECT_EQ (api->peripheral_address (NULL), nullptr);
    EXPECT_EQ (api->peripheral_identifier (NULL), nullptr);
    EXPECT_EQ (api->peripheral_connect (NULL), BF_BLE_FAILURE);
    EXPECT_EQ (api->peripheral_is_connected (NULL, &connected), BF_BLE_FAILURE);
    EXPECT_EQ (api->peripheral_services_count (NULL), 0u);
    EXPECT_EQ (api->peripheral_services_get (NULL, 0, &service), BF_BLE_FAILURE);
    EXPECT_EQ (api->peripheral_manufacturer_data_count (NULL), 0u);
    EXPECT_EQ (api->peripheral_manufacturer_data_get (NULL, 0, &md), BF_BLE_FAILURE);
    EXPECT_EQ (api->peripheral_read (NULL, u, u, &data, &len), BF_BLE_FAILURE);
    EXPECT_EQ (data, nullptr);
    EXPECT_EQ (len, 0u);
    EXPECT_EQ (api->peripheral_write_command (NULL, u, u, NULL, 0), BF_BLE_FAILURE);
    EXPECT_EQ (api->peripheral_unsubscribe (NULL, u, u), BF_BLE_FAILURE);
    api->adapter_release_handle (NULL);
    api->peripheral_release_handle (NULL);
    api->free (NULL);
}

TEST_F (BlePortTest, AdapterHandleIndexOutOfRangeIsNull)
{
    size_t count = api->adapter_get_count ();
    EXPECT_EQ (api->adapter_get_handle (count + 10), nullptr);
}

TEST_F (BlePortTest, ScanCallbacksRunOnAdapterThread)
{
    bf_ble_adapter_t adapter = adapter_or_skip ();
    if (adapter == NULL)
    {
        GTEST_SKIP () << "no Bluetooth adapter available";
    }
    ScanRecorder rec;
    rec.api = api;
    rec.caller = std::this_thread::get_id ();
    ASSERT_EQ (api->adapter_set_callback_on_scan_start (adapter, ScanRecorder::on_start, &rec),
        BF_BLE_SUCCESS);
    ASSERT_EQ (api->adapter_set_callback_on_scan_stop (adapter, ScanRecorder::on_stop, &rec),
        BF_BLE_SUCCESS);
    ASSERT_EQ (api->adapter_set_callback_on_scan_found (adapter, ScanRecorder::on_found, &rec),
        BF_BLE_SUCCESS);

    ASSERT_EQ (api->adapter_scan_start (adapter), BF_BLE_SUCCESS);
    EXPECT_TRUE (rec.wait ([&] { return rec.starts.load () == 1; }));
    if (is_mock ())
    {
        EXPECT_TRUE (rec.wait ([&] { return rec.kept != NULL; }));
    }
    ASSERT_EQ (api->adapter_scan_stop (adapter), BF_BLE_SUCCESS);
    EXPECT_TRUE (rec.wait ([&] { return rec.stops.load () == 1; }));
    EXPECT_FALSE (rec.callback_on_caller_thread.load ());

    // no new found callbacks after the scan stopped
    int found_after_stop = rec.found.load ();
    std::this_thread::sleep_for (std::chrono::milliseconds (400));
    EXPECT_EQ (rec.found.load (), found_after_stop);

    api->adapter_release_handle (adapter);
    if (rec.kept)
    {
        api->peripheral_release_handle (rec.kept);
    }
}

TEST_F (BlePortTest, ScanStopDoesNotWaitForCallbacksHoldingCallerLock)
{
    bf_ble_adapter_t adapter = adapter_or_skip ();
    if (adapter == NULL)
    {
        GTEST_SKIP () << "no Bluetooth adapter available";
    }
    std::mutex driver_lock;
    ScanRecorder rec;
    rec.api = api;
    rec.caller = std::this_thread::get_id ();
    rec.extra_lock = &driver_lock;
    api->adapter_set_callback_on_scan_found (adapter, ScanRecorder::on_found, &rec);
    ASSERT_EQ (api->adapter_scan_start (adapter), BF_BLE_SUCCESS);
    if (is_mock ())
    {
        rec.wait ([&] { return rec.found.load () > 0; });
    }

    // Like the drivers' prepare_session: hold the lock the callback needs while stopping.
    bool stopped = false;
    {
        std::lock_guard<std::mutex> lk (driver_lock);
        stopped = finishes_within (
            std::chrono::milliseconds (5000), [&] { api->adapter_scan_stop (adapter); });
    }
    EXPECT_TRUE (stopped) << "adapter_scan_stop blocked on a running scan callback";
    EXPECT_TRUE (finishes_within (
        std::chrono::milliseconds (5000), [&] { api->adapter_release_handle (adapter); }));
    if (rec.kept)
    {
        api->peripheral_release_handle (rec.kept);
    }
}

class BlePortMockTest : public BlePortTest
{
protected:
    bf_ble_adapter_t adapter = NULL;
    bf_ble_peripheral_t ganglion = NULL;

    void SetUp () override
    {
        BlePortTest::SetUp ();
        if (testing::Test::HasFatalFailure ())
        {
            return;
        }
        if (!is_mock ())
        {
            GTEST_SKIP () << "needs the simulated peripherals of the mock adapter";
        }
        adapter = api->adapter_get_handle (0);
        ASSERT_NE (adapter, nullptr);
        ScanRecorder rec;
        rec.api = api;
        rec.caller = std::this_thread::get_id ();
        api->adapter_set_callback_on_scan_found (adapter, ScanRecorder::on_found, &rec);
        ASSERT_EQ (api->adapter_scan_start (adapter), BF_BLE_SUCCESS);
        ASSERT_TRUE (rec.wait ([&] { return rec.kept != NULL; }));
        api->adapter_scan_stop (adapter);
        api->adapter_set_callback_on_scan_found (adapter, NULL, NULL);
        ganglion = rec.kept;
        rec.kept = NULL;
    }

    void TearDown () override
    {
        if (ganglion)
        {
            api->peripheral_release_handle (ganglion);
        }
        if (adapter)
        {
            api->adapter_release_handle (adapter);
        }
    }
};

TEST_F (BlePortMockTest, PeripheralIdentityAndAdvertisement)
{
    char *address = api->peripheral_address (ganglion);
    char *name = api->peripheral_identifier (ganglion);
    EXPECT_STREQ (address, "AA:BB:CC:DD:EE:01");
    EXPECT_STREQ (name, "Ganglion-mock");
    api->free (address);
    api->free (name);

    ASSERT_EQ (api->peripheral_manufacturer_data_count (ganglion), 1u);
    bf_ble_manufacturer_data_t md;
    ASSERT_EQ (api->peripheral_manufacturer_data_get (ganglion, 0, &md), BF_BLE_SUCCESS);
    EXPECT_EQ (md.manufacturer_id, 0x0601);
    EXPECT_EQ (md.data_length, 3u);
    EXPECT_EQ (api->peripheral_manufacturer_data_get (ganglion, 1, &md), BF_BLE_FAILURE);
}

TEST_F (BlePortMockTest, ConnectDiscoversServices)
{
    bool connected = true;
    ASSERT_EQ (api->peripheral_is_connected (ganglion, &connected), BF_BLE_SUCCESS);
    EXPECT_FALSE (connected);
    ASSERT_EQ (api->peripheral_connect (ganglion), BF_BLE_SUCCESS);
    ASSERT_EQ (api->peripheral_is_connected (ganglion, &connected), BF_BLE_SUCCESS);
    EXPECT_TRUE (connected);

    size_t count = api->peripheral_services_count (ganglion);
    ASSERT_EQ (count, 2u);
    bool found_write = false;
    bool found_notify = false;
    for (size_t i = 0; i < count; i++)
    {
        bf_ble_service_t service;
        ASSERT_EQ (api->peripheral_services_get (ganglion, i, &service), BF_BLE_SUCCESS);
        EXPECT_EQ (strlen (service.uuid.value), 36u);
        for (size_t j = 0; j < service.characteristic_count; j++)
        {
            const bf_ble_characteristic_t &ch = service.characteristics[j];
            if (strcmp (ch.uuid.value, GANGLION_WRITE_CHAR) == 0)
            {
                found_write = ch.can_write_command;
            }
            if (strcmp (ch.uuid.value, GANGLION_NOTIFY_CHAR) == 0)
            {
                found_notify = ch.can_notify;
            }
        }
    }
    EXPECT_TRUE (found_write);
    EXPECT_TRUE (found_notify);
    bf_ble_service_t service;
    EXPECT_EQ (api->peripheral_services_get (ganglion, count, &service), BF_BLE_FAILURE);

    ASSERT_EQ (api->peripheral_disconnect (ganglion), BF_BLE_SUCCESS);
    ASSERT_EQ (api->peripheral_is_connected (ganglion, &connected), BF_BLE_SUCCESS);
    EXPECT_FALSE (connected);
}

TEST_F (BlePortMockTest, ReadReturnsMallocedBuffer)
{
    ASSERT_EQ (api->peripheral_connect (ganglion), BF_BLE_SUCCESS);
    uint8_t *data = NULL;
    size_t len = 0;
    ASSERT_EQ (api->peripheral_read (ganglion, uuid (DEVICE_INFO_SERVICE),
                   uuid (SOFTWARE_REVISION_CHAR), &data, &len),
        BF_BLE_SUCCESS);
    ASSERT_NE (data, nullptr);
    EXPECT_EQ (std::string ((const char *)data, len), "3.0.1");
    api->free (data);
}

TEST_F (BlePortMockTest, UuidInputIsCaseInsensitive)
{
    ASSERT_EQ (api->peripheral_connect (ganglion), BF_BLE_SUCCESS);
    uint8_t *data = NULL;
    size_t len = 0;
    std::string s = upper (DEVICE_INFO_SERVICE);
    std::string c = upper (SOFTWARE_REVISION_CHAR);
    EXPECT_EQ (api->peripheral_read (ganglion, uuid (s.c_str ()), uuid (c.c_str ()), &data, &len),
        BF_BLE_SUCCESS);
    api->free (data);
}

TEST_F (BlePortMockTest, UnknownCharacteristicFails)
{
    ASSERT_EQ (api->peripheral_connect (ganglion), BF_BLE_SUCCESS);
    const uint8_t cmd = 'b';
    EXPECT_EQ (api->peripheral_write_command (ganglion, uuid (GANGLION_SERVICE),
                   uuid ("00000000-0000-0000-0000-000000000000"), &cmd, 1),
        BF_BLE_FAILURE);
    EXPECT_EQ (api->peripheral_write_command (
                   ganglion, uuid ("not-a-uuid"), uuid (GANGLION_WRITE_CHAR), &cmd, 1),
        BF_BLE_FAILURE);
}

TEST_F (BlePortMockTest, NotificationsFlowUntilUnsubscribe)
{
    ASSERT_EQ (api->peripheral_connect (ganglion), BF_BLE_SUCCESS);
    NotifyRecorder rec;
    ASSERT_EQ (api->peripheral_notify (ganglion, uuid (GANGLION_SERVICE),
                   uuid (GANGLION_NOTIFY_CHAR), NotifyRecorder::on_notify, &rec),
        BF_BLE_SUCCESS);
    const uint8_t start = 'b';
    ASSERT_EQ (api->peripheral_write_command (
                   ganglion, uuid (GANGLION_SERVICE), uuid (GANGLION_WRITE_CHAR), &start, 1),
        BF_BLE_SUCCESS);
    {
        std::unique_lock<std::mutex> lk (rec.m);
        ASSERT_TRUE (rec.cv.wait_for (
            lk, std::chrono::seconds (3), [&] { return rec.count.load () >= 10; }));
        EXPECT_EQ (rec.last_service, GANGLION_SERVICE);
        EXPECT_EQ (rec.last_characteristic, GANGLION_NOTIFY_CHAR);
    }
    EXPECT_EQ (rec.last_size.load (), 20u);

    ASSERT_EQ (api->peripheral_unsubscribe (
                   ganglion, uuid (GANGLION_SERVICE), uuid (GANGLION_NOTIFY_CHAR)),
        BF_BLE_SUCCESS);
    // contract: once unsubscribe returned, the callback is never invoked again
    int after = rec.count.load ();
    std::this_thread::sleep_for (std::chrono::milliseconds (200));
    EXPECT_EQ (rec.count.load (), after);
    EXPECT_EQ (api->peripheral_unsubscribe (
                   ganglion, uuid (GANGLION_SERVICE), uuid (GANGLION_NOTIFY_CHAR)),
        BF_BLE_FAILURE);
}

TEST_F (BlePortMockTest, ReleaseStopsNotifications)
{
    ASSERT_EQ (api->peripheral_connect (ganglion), BF_BLE_SUCCESS);
    NotifyRecorder rec;
    ASSERT_EQ (api->peripheral_notify (ganglion, uuid (GANGLION_SERVICE),
                   uuid (GANGLION_NOTIFY_CHAR), NotifyRecorder::on_notify, &rec),
        BF_BLE_SUCCESS);
    const uint8_t start = 'b';
    api->peripheral_write_command (
        ganglion, uuid (GANGLION_SERVICE), uuid (GANGLION_WRITE_CHAR), &start, 1);
    {
        std::unique_lock<std::mutex> lk (rec.m);
        ASSERT_TRUE (
            rec.cv.wait_for (lk, std::chrono::seconds (3), [&] { return rec.count.load () >= 1; }));
    }
    api->peripheral_release_handle (ganglion);
    ganglion = NULL;
    int after = rec.count.load ();
    std::this_thread::sleep_for (std::chrono::milliseconds (200));
    EXPECT_EQ (rec.count.load (), after);
}
