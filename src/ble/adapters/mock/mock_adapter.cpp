// Mock adapter for the BrainFlow BLE port (brainflow_ble.h).
//
// Simulates BLE peripherals in-process so the port contract and the BLE board drivers can be
// tested without Bluetooth hardware. It follows the same threading contract as the production
// adapter: all callbacks are delivered from one adapter-owned dispatcher thread, never from
// inside the calling function.
//
// Simulated peripherals:
//   "Ganglion-mock" (AA:BB:CC:DD:EE:01): OpenBCI Ganglion firmware 3. Writing "b" to the write
//   characteristic starts 20-byte notifications at 100 Hz (two samples each, 200 Hz), "s" stops.
//   Notifications carry packet ids 1..100 with a ramp so tests can check the data path.
//
// Extra test hooks (not part of the port, looked up with dlsym/GetProcAddress by tests):
//   bf_ble_mock_set_adapter_count, bf_ble_mock_get_write_log, bf_ble_mock_reset_stats.

#define BRAINFLOW_BLE_BUILDING
#include "brainflow_ble/brainflow_ble.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
    const char *GANGLION_SERVICE = "0000fe84-0000-1000-8000-00805f9b34fb";
    const char *GANGLION_WRITE_CHAR = "2d30c083-f39f-4ce6-923f-3484ea480596";
    const char *GANGLION_NOTIFY_CHAR = "2d30c082-f39f-4ce6-923f-3484ea480596";
    const char *DEVICE_INFO_SERVICE = "0000180a-0000-1000-8000-00805f9b34fb";
    const char *SOFTWARE_REVISION_CHAR = "00002a28-0000-1000-8000-00805f9b34fb";

    std::string lower (const char *s)
    {
        std::string out (s ? s : "");
        for (auto &c : out)
        {
            c = (char)tolower ((unsigned char)c);
        }
        return out;
    }

    bf_ble_uuid_t make_uuid (const char *s)
    {
        bf_ble_uuid_t u;
        memset (&u, 0, sizeof (u));
        strncpy (u.value, s, BF_BLE_UUID_STR_LEN - 1);
        return u;
    }

    char *malloc_string (const std::string &s)
    {
        char *p = (char *)malloc (s.size () + 1);
        if (p)
        {
            memcpy (p, s.c_str (), s.size () + 1);
        }
        return p;
    }

    // ---- dispatcher: one thread that runs all callbacks in order ----
    class Dispatcher
    {
    public:
        static Dispatcher &instance ()
        {
            // intentionally leaked so the thread outlives static destruction order issues
            static Dispatcher *d = new Dispatcher ();
            return *d;
        }

        void post (std::function<void ()> job)
        {
            {
                std::lock_guard<std::mutex> lk (m);
                jobs.push_back (std::move (job));
            }
            cv.notify_one ();
        }

        bool on_dispatcher_thread () const
        {
            return std::this_thread::get_id () == thread_id;
        }

    private:
        Dispatcher ()
        {
            std::thread t ([this] { run (); });
            thread_id = t.get_id ();
            t.detach ();
        }

        void run ()
        {
            for (;;)
            {
                std::function<void ()> job;
                {
                    std::unique_lock<std::mutex> lk (m);
                    cv.wait (lk, [this] { return !jobs.empty (); });
                    job = std::move (jobs.front ());
                    jobs.pop_front ();
                }
                job ();
            }
        }

        std::mutex m;
        std::condition_variable cv;
        std::deque<std::function<void ()>> jobs;
        std::thread::id thread_id;
    };

    // ---- simulated devices ----
    struct MockCharacteristic
    {
        std::string uuid;
        bool can_read, can_write_request, can_write_command, can_notify;
        std::string read_value;
    };

    struct MockService
    {
        std::string uuid;
        std::vector<MockCharacteristic> characteristics;
    };

    struct MockDevice
    {
        std::string name;
        std::string address;
        std::vector<MockService> services;
        std::map<uint16_t, std::vector<uint8_t>> manufacturer_data;
    };

    std::vector<MockDevice> devices ()
    {
        MockDevice ganglion;
        ganglion.name = "Ganglion-mock";
        ganglion.address = "AA:BB:CC:DD:EE:01";
        ganglion.services.push_back ({GANGLION_SERVICE,
            {{GANGLION_WRITE_CHAR, false, true, true, false, ""},
                {GANGLION_NOTIFY_CHAR, false, false, false, true, ""}}});
        ganglion.services.push_back (
            {DEVICE_INFO_SERVICE, {{SOFTWARE_REVISION_CHAR, true, false, false, false, "3.0.1"}}});
        ganglion.manufacturer_data[0x0601] = {0x01, 0x02, 0x03};
        return {ganglion};
    }

    std::atomic<size_t> adapter_count (1);
    std::mutex write_log_mutex;
    std::string write_log; // every written payload, appended, for test assertions

    // ---- handles ----
    struct Peripheral;

    struct Subscription
    {
        std::string service;
        std::string characteristic;
        bf_ble_on_notify_t callback;
        void *userdata;
    };

    struct Peripheral
    {
        MockDevice device;
        std::atomic<bool> connected {false};
        std::atomic<bool> released {false};
        std::atomic<bool> streaming {false};
        std::mutex subs_mutex;
        std::vector<Subscription> subs;
        std::mutex invoke_guard;
        std::thread stream_thread;
        std::atomic<bool> stream_thread_stop {false};

        void stop_stream_thread ()
        {
            stream_thread_stop = true;
            if (stream_thread.joinable ())
            {
                if (stream_thread.get_id () == std::this_thread::get_id ())
                {
                    stream_thread.detach ();
                }
                else
                {
                    stream_thread.join ();
                }
            }
        }

        void wait_for_running_callbacks ()
        {
            if (!Dispatcher::instance ().on_dispatcher_thread ())
            {
                std::lock_guard<std::mutex> lk (invoke_guard);
            }
        }

        const MockCharacteristic *find (const bf_ble_uuid_t &s, const bf_ble_uuid_t &c) const
        {
            std::string su = lower (s.value);
            std::string cu = lower (c.value);
            for (const auto &svc : device.services)
            {
                if (svc.uuid != su)
                {
                    continue;
                }
                for (const auto &ch : svc.characteristics)
                {
                    if (ch.uuid == cu)
                    {
                        return &ch;
                    }
                }
            }
            return NULL;
        }
    };

    struct Adapter
    {
        std::mutex callbacks_mutex;
        bf_ble_on_scan_event_t on_start = NULL;
        void *on_start_ud = NULL;
        bf_ble_on_scan_event_t on_stop = NULL;
        void *on_stop_ud = NULL;
        bf_ble_on_scan_peripheral_t on_found = NULL;
        void *on_found_ud = NULL;
        bf_ble_on_scan_peripheral_t on_updated = NULL;
        void *on_updated_ud = NULL;

        std::mutex invoke_guard;
        std::atomic<bool> scanning {false};
        std::atomic<uint64_t> generation {0};
        std::atomic<bool> released {false};
    };

    // Shared ownership so queued jobs never touch freed memory after release.
    std::mutex registry_mutex;
    std::map<void *, std::shared_ptr<Adapter>> adapters;
    std::map<void *, std::shared_ptr<Peripheral>> peripherals;

    std::shared_ptr<Adapter> get_adapter (void *h)
    {
        std::lock_guard<std::mutex> lk (registry_mutex);
        auto it = adapters.find (h);
        return it == adapters.end () ? nullptr : it->second;
    }

    std::shared_ptr<Peripheral> get_peripheral (void *h)
    {
        std::lock_guard<std::mutex> lk (registry_mutex);
        auto it = peripherals.find (h);
        return it == peripherals.end () ? nullptr : it->second;
    }

    void *new_peripheral_handle (const MockDevice &d)
    {
        auto p = std::make_shared<Peripheral> ();
        p->device = d;
        void *h = p.get ();
        std::lock_guard<std::mutex> lk (registry_mutex);
        peripherals[h] = p;
        return h;
    }

    void dispatch_scan_event (const std::shared_ptr<Adapter> &a, bool start)
    {
        void *h = a.get ();
        Dispatcher::instance ().post (
            [a, h, start]
            {
                if (a->released)
                {
                    return;
                }
                std::lock_guard<std::mutex> g (a->invoke_guard);
                bf_ble_on_scan_event_t cb;
                void *ud;
                {
                    std::lock_guard<std::mutex> lk (a->callbacks_mutex);
                    cb = start ? a->on_start : a->on_stop;
                    ud = start ? a->on_start_ud : a->on_stop_ud;
                }
                if (cb)
                {
                    cb (h, ud);
                }
            });
    }

    void dispatch_scan_peripheral (
        const std::shared_ptr<Adapter> &a, uint64_t generation, const MockDevice &d, bool found)
    {
        void *h = a.get ();
        Dispatcher::instance ().post (
            [a, h, generation, d, found]
            {
                if (a->released || !a->scanning || a->generation != generation)
                {
                    return;
                }
                std::lock_guard<std::mutex> g (a->invoke_guard);
                bf_ble_on_scan_peripheral_t cb;
                void *ud;
                {
                    std::lock_guard<std::mutex> lk (a->callbacks_mutex);
                    cb = found ? a->on_found : a->on_updated;
                    ud = found ? a->on_found_ud : a->on_updated_ud;
                }
                if (cb)
                {
                    cb (h, new_peripheral_handle (d), ud);
                }
            });
    }

    // Ganglion firmware 3, 18-bit packets: byte 0 is the packet id (1..100), the rest encodes
    // 2 samples x 4 channels. We encode a small ramp in the first channel's top bits.
    void make_ganglion_packet (uint8_t packet_id, uint8_t *out)
    {
        memset (out, 0, 20);
        out[0] = packet_id;
        out[1] = (uint8_t)(packet_id & 0x7F);
    }

    void stream_loop (std::shared_ptr<Peripheral> p)
    {
        // Paced against an absolute schedule rather than a fixed sleep: sleep_for (10ms) can
        // oversleep badly on loaded CI hosts (notably macOS), which would starve the consumer.
        const auto period = std::chrono::milliseconds (10);
        uint8_t packet_id = 1;
        auto next = std::chrono::steady_clock::now ();
        while (!p->stream_thread_stop)
        {
            auto now = std::chrono::steady_clock::now ();
            if (!(p->streaming && p->connected))
            {
                next = now + period;
                std::this_thread::sleep_for (period);
                continue;
            }
            if (now < next)
            {
                std::this_thread::sleep_until (next);
                continue;
            }
            // catch up on missed periods, but never burst more than 1 s worth of packets
            if (now - next > std::chrono::seconds (1))
            {
                next = now;
            }
            next += period;
            {
                std::vector<uint8_t> packet (20);
                make_ganglion_packet (packet_id, packet.data ());
                packet_id = (packet_id % 100) + 1;
                void *h = p.get ();
                Dispatcher::instance ().post (
                    [p, h, packet]
                    {
                        if (p->released)
                        {
                            return;
                        }
                        std::lock_guard<std::mutex> g (p->invoke_guard);
                        std::vector<Subscription> subs;
                        {
                            std::lock_guard<std::mutex> lk (p->subs_mutex);
                            subs = p->subs;
                        }
                        for (const auto &s : subs)
                        {
                            if (s.characteristic == GANGLION_NOTIFY_CHAR)
                            {
                                s.callback (h, make_uuid (s.service.c_str ()),
                                    make_uuid (s.characteristic.c_str ()), packet.data (),
                                    packet.size (), s.userdata);
                            }
                        }
                    });
            }
        }
    }

    bf_ble_err_t write_impl (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t len, bool request)
    {
        auto p = get_peripheral (handle);
        if (!p || !p->connected || (data == NULL && len > 0))
        {
            return BF_BLE_FAILURE;
        }
        const MockCharacteristic *ch = p->find (service, characteristic);
        if (!ch || (request ? !ch->can_write_request : !ch->can_write_command))
        {
            return BF_BLE_FAILURE;
        }
        std::string payload ((const char *)data, len);
        {
            std::lock_guard<std::mutex> lk (write_log_mutex);
            write_log += payload;
        }
        if (ch->uuid == GANGLION_WRITE_CHAR && !payload.empty ())
        {
            if (payload[0] == 'b')
            {
                p->streaming = true;
            }
            else if (payload[0] == 's')
            {
                p->streaming = false;
            }
        }
        return BF_BLE_SUCCESS;
    }

    bf_ble_err_t subscribe_impl (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback, void *userdata)
    {
        auto p = get_peripheral (handle);
        if (!p || !p->connected || callback == NULL)
        {
            return BF_BLE_FAILURE;
        }
        const MockCharacteristic *ch = p->find (service, characteristic);
        if (!ch || !ch->can_notify)
        {
            return BF_BLE_FAILURE;
        }
        std::lock_guard<std::mutex> lk (p->subs_mutex);
        p->subs.push_back ({lower (service.value), ch->uuid, callback, userdata});
        if (!p->stream_thread.joinable ())
        {
            p->stream_thread_stop = false;
            p->stream_thread = std::thread (stream_loop, p);
        }
        return BF_BLE_SUCCESS;
    }
}

extern "C"
{
    // ---- test hooks ----
    BF_BLE_API void bf_ble_mock_set_adapter_count (size_t count)
    {
        adapter_count = count;
    }

    // Returns everything written to any characteristic since the last reset. Free with
    // bf_ble_free.
    BF_BLE_API char *bf_ble_mock_get_write_log (void)
    {
        std::lock_guard<std::mutex> lk (write_log_mutex);
        return malloc_string (write_log);
    }

    BF_BLE_API void bf_ble_mock_reset_stats (void)
    {
        std::lock_guard<std::mutex> lk (write_log_mutex);
        write_log.clear ();
    }

    // ---- port ----
    BF_BLE_API int bf_ble_get_api_version (void)
    {
        return BF_BLE_API_VERSION;
    }

    BF_BLE_API const char *bf_ble_get_backend_name (void)
    {
        return "mock";
    }

    BF_BLE_API void bf_ble_free (void *handle)
    {
        free (handle);
    }

    BF_BLE_API size_t bf_ble_adapter_get_count (void)
    {
        return adapter_count;
    }

    BF_BLE_API bool bf_ble_adapter_is_bluetooth_enabled (void)
    {
        return adapter_count > 0;
    }

    BF_BLE_API bf_ble_adapter_t bf_ble_adapter_get_handle (size_t index)
    {
        if (index >= adapter_count)
        {
            return NULL;
        }
        auto a = std::make_shared<Adapter> ();
        void *h = a.get ();
        std::lock_guard<std::mutex> lk (registry_mutex);
        adapters[h] = a;
        return h;
    }

    BF_BLE_API bf_ble_err_t bf_ble_adapter_scan_stop (bf_ble_adapter_t handle);

    BF_BLE_API void bf_ble_adapter_release_handle (bf_ble_adapter_t handle)
    {
        auto a = get_adapter (handle);
        if (!a)
        {
            return;
        }
        bf_ble_adapter_scan_stop (handle);
        a->released = true;
        {
            std::lock_guard<std::mutex> lk (a->callbacks_mutex);
            a->on_start = a->on_stop = NULL;
            a->on_found = a->on_updated = NULL;
        }
        if (!Dispatcher::instance ().on_dispatcher_thread ())
        {
            std::lock_guard<std::mutex> g (a->invoke_guard);
        }
        std::lock_guard<std::mutex> lk (registry_mutex);
        adapters.erase (handle);
    }

    BF_BLE_API bf_ble_err_t bf_ble_adapter_scan_start (bf_ble_adapter_t handle)
    {
        auto a = get_adapter (handle);
        if (!a)
        {
            return BF_BLE_FAILURE;
        }
        if (a->scanning.exchange (true))
        {
            return BF_BLE_SUCCESS;
        }
        uint64_t gen = ++a->generation;
        dispatch_scan_event (a, true);
        // advertise each device once as found, then a few updates
        std::thread (
            [a, gen]
            {
                auto devs = devices ();
                for (int round = 0; round < 5; round++)
                {
                    std::this_thread::sleep_for (std::chrono::milliseconds (100));
                    if (!a->scanning || a->generation != gen)
                    {
                        return;
                    }
                    for (const auto &d : devs)
                    {
                        dispatch_scan_peripheral (a, gen, d, round == 0);
                    }
                }
            })
            .detach ();
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API bf_ble_err_t bf_ble_adapter_scan_stop (bf_ble_adapter_t handle)
    {
        auto a = get_adapter (handle);
        if (!a)
        {
            return BF_BLE_FAILURE;
        }
        ++a->generation;
        if (a->scanning.exchange (false))
        {
            dispatch_scan_event (a, false);
        }
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API bf_ble_err_t bf_ble_adapter_scan_for (bf_ble_adapter_t handle, int timeout_ms)
    {
        if (bf_ble_adapter_scan_start (handle) != BF_BLE_SUCCESS)
        {
            return BF_BLE_FAILURE;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (timeout_ms > 0 ? timeout_ms : 0));
        return bf_ble_adapter_scan_stop (handle);
    }

#define MOCK_SET_CB(field, type)                                                                   \
    auto a = get_adapter (handle);                                                                 \
    if (!a)                                                                                        \
    {                                                                                              \
        return BF_BLE_FAILURE;                                                                     \
    }                                                                                              \
    std::lock_guard<std::mutex> lk (a->callbacks_mutex);                                           \
    a->field = callback;                                                                           \
    a->field##_ud = userdata;                                                                      \
    return BF_BLE_SUCCESS

    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_start (
        bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata)
    {
        MOCK_SET_CB (on_start, bf_ble_on_scan_event_t);
    }

    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_stop (
        bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata)
    {
        MOCK_SET_CB (on_stop, bf_ble_on_scan_event_t);
    }

    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_updated (
        bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata)
    {
        MOCK_SET_CB (on_updated, bf_ble_on_scan_peripheral_t);
    }

    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_found (
        bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata)
    {
        MOCK_SET_CB (on_found, bf_ble_on_scan_peripheral_t);
    }

    BF_BLE_API char *bf_ble_peripheral_address (bf_ble_peripheral_t handle)
    {
        auto p = get_peripheral (handle);
        return p ? malloc_string (p->device.address) : NULL;
    }

    BF_BLE_API char *bf_ble_peripheral_identifier (bf_ble_peripheral_t handle)
    {
        auto p = get_peripheral (handle);
        return p ? malloc_string (p->device.name) : NULL;
    }

    BF_BLE_API void bf_ble_peripheral_release_handle (bf_ble_peripheral_t handle)
    {
        auto p = get_peripheral (handle);
        if (!p)
        {
            return;
        }
        p->released = true;
        {
            std::lock_guard<std::mutex> lk (p->subs_mutex);
            p->subs.clear ();
        }
        p->stop_stream_thread ();
        p->wait_for_running_callbacks ();
        std::lock_guard<std::mutex> lk (registry_mutex);
        peripherals.erase (handle);
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_connect (bf_ble_peripheral_t handle)
    {
        auto p = get_peripheral (handle);
        if (!p)
        {
            return BF_BLE_FAILURE;
        }
        p->connected = true;
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_disconnect (bf_ble_peripheral_t handle)
    {
        auto p = get_peripheral (handle);
        if (!p)
        {
            return BF_BLE_FAILURE;
        }
        p->connected = false;
        p->streaming = false;
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_is_connected (
        bf_ble_peripheral_t handle, bool *connected)
    {
        auto p = get_peripheral (handle);
        if (!p || connected == NULL)
        {
            return BF_BLE_FAILURE;
        }
        *connected = p->connected;
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API size_t bf_ble_peripheral_services_count (bf_ble_peripheral_t handle)
    {
        auto p = get_peripheral (handle);
        return (p && p->connected) ? p->device.services.size () : 0;
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_services_get (
        bf_ble_peripheral_t handle, size_t index, bf_ble_service_t *service)
    {
        auto p = get_peripheral (handle);
        if (!p || !p->connected || service == NULL || index >= p->device.services.size ())
        {
            return BF_BLE_FAILURE;
        }
        const MockService &svc = p->device.services[index];
        memset (service, 0, sizeof (*service));
        service->uuid = make_uuid (svc.uuid.c_str ());
        size_t n = 0;
        for (const auto &ch : svc.characteristics)
        {
            if (n >= BF_BLE_CHARACTERISTIC_MAX_COUNT)
            {
                break;
            }
            bf_ble_characteristic_t &out = service->characteristics[n++];
            out.uuid = make_uuid (ch.uuid.c_str ());
            out.can_read = ch.can_read;
            out.can_write_request = ch.can_write_request;
            out.can_write_command = ch.can_write_command;
            out.can_notify = ch.can_notify;
            out.can_indicate = false;
            out.descriptor_count = 0;
        }
        service->characteristic_count = n;
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API size_t bf_ble_peripheral_manufacturer_data_count (bf_ble_peripheral_t handle)
    {
        auto p = get_peripheral (handle);
        return p ? p->device.manufacturer_data.size () : 0;
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_manufacturer_data_get (
        bf_ble_peripheral_t handle, size_t index, bf_ble_manufacturer_data_t *manufacturer_data)
    {
        auto p = get_peripheral (handle);
        if (!p || manufacturer_data == NULL || index >= p->device.manufacturer_data.size ())
        {
            return BF_BLE_FAILURE;
        }
        auto it = p->device.manufacturer_data.begin ();
        std::advance (it, index);
        memset (manufacturer_data, 0, sizeof (*manufacturer_data));
        manufacturer_data->manufacturer_id = it->first;
        manufacturer_data->data_length = it->second.size () < BF_BLE_ADV_DATA_MAX_LEN ?
            it->second.size () :
            BF_BLE_ADV_DATA_MAX_LEN;
        memcpy (manufacturer_data->data, it->second.data (), manufacturer_data->data_length);
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_read (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, uint8_t **data, size_t *data_length)
    {
        if (data == NULL || data_length == NULL)
        {
            return BF_BLE_FAILURE;
        }
        *data = NULL;
        *data_length = 0;
        auto p = get_peripheral (handle);
        if (!p || !p->connected)
        {
            return BF_BLE_FAILURE;
        }
        const MockCharacteristic *ch = p->find (service, characteristic);
        if (!ch || !ch->can_read)
        {
            return BF_BLE_FAILURE;
        }
        *data = (uint8_t *)malloc (ch->read_value.size () + 1);
        if (*data == NULL)
        {
            return BF_BLE_FAILURE;
        }
        memcpy (*data, ch->read_value.data (), ch->read_value.size ());
        *data_length = ch->read_value.size ();
        return BF_BLE_SUCCESS;
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_write_request (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, const uint8_t *data,
        size_t data_length)
    {
        return write_impl (handle, service, characteristic, data, data_length, true);
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_write_command (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, const uint8_t *data,
        size_t data_length)
    {
        return write_impl (handle, service, characteristic, data, data_length, false);
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_notify (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback,
        void *userdata)
    {
        return subscribe_impl (handle, service, characteristic, callback, userdata);
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_indicate (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback,
        void *userdata)
    {
        return subscribe_impl (handle, service, characteristic, callback, userdata);
    }

    BF_BLE_API bf_ble_err_t bf_ble_peripheral_unsubscribe (
        bf_ble_peripheral_t handle, bf_ble_uuid_t service, bf_ble_uuid_t characteristic)
    {
        auto p = get_peripheral (handle);
        if (!p)
        {
            return BF_BLE_FAILURE;
        }
        std::string su = lower (service.value);
        std::string cu = lower (characteristic.value);
        bool removed = false;
        {
            std::lock_guard<std::mutex> lk (p->subs_mutex);
            for (auto it = p->subs.begin (); it != p->subs.end ();)
            {
                if (it->service == su && it->characteristic == cu)
                {
                    it = p->subs.erase (it);
                    removed = true;
                }
                else
                {
                    ++it;
                }
            }
        }
        p->wait_for_running_callbacks ();
        return removed ? BF_BLE_SUCCESS : BF_BLE_FAILURE;
    }

    BF_BLE_API bf_ble_err_t bf_ble_android_set_jvm (void *java_vm)
    {
        (void)java_vm;
        return BF_BLE_SUCCESS;
    }
}
