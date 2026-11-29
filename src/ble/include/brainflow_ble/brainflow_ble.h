/*
 * BrainFlow BLE port.
 *
 * This header is the *port* in a ports-and-adapters (hexagonal) design: it is the only BLE
 * contract BrainFlow board drivers depend on. Concrete BLE stacks are *adapters* that implement
 * this C ABI in a separately loadable library (brainflow_ble.dll / libbrainflow_ble.so /
 * libbrainflow_ble.dylib) or, for static platforms (iOS, Android), a static library:
 *
 *   - src/ble/adapters/btleplug : production adapter on top of btleplug (Rust, MIT/Apache-2.0)
 *   - src/ble/adapters/mock     : in-process simulated peripherals for tests and CI
 *
 * The API intentionally mirrors the subset of the SimpleBLE C API (simplecble 0.x) that BrainFlow
 * used, so drivers port mechanically: simpleble_X -> bf_ble_X, SIMPLEBLE_* -> BF_BLE_*.
 *
 * Contract (every adapter must honour it; see src/ble/tests for the conformance suite):
 *   - Handles are opaque. Every handle returned by the adapter (adapter or peripheral, including
 *     the peripheral passed to a scan callback) is owned by the caller and must be released with
 *     the matching *_release_handle function exactly once.
 *   - Strings and buffers returned by the adapter are allocated with malloc and must be released
 *     with bf_ble_free.
 *   - UUID strings are 36-character lowercase, hyphenated (8-4-4-4-12). Inputs are matched
 *     case-insensitively.
 *   - Callbacks are never invoked synchronously from inside the call that registers them or that
 *     starts a scan. They run on an adapter-owned thread, so the caller may call any other port
 *     function from inside a callback, except releasing the handle the callback is running for.
 *   - Once bf_ble_peripheral_unsubscribe or *_release_handle has returned, the corresponding
 *     callbacks are not invoked again, and no invocation for them is still running (unless the
 *     call was made from inside such a callback).
 *   - bf_ble_adapter_scan_stop does not wait for running scan callbacks, so it is safe to call
 *     while holding a lock that a scan callback also takes.
 *   - bf_ble_adapter_scan_found is reported once per peripheral per scan. If the peripheral had
 *     no name when first reported, it is reported again once its name becomes known.
 *   - bf_ble_peripheral_connect returns after the connection is up and GATT services are
 *     discovered, so the services_* functions are valid right after it.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#if defined(_WIN32) && !defined(BRAINFLOW_BLE_STATIC)
#ifdef BRAINFLOW_BLE_BUILDING
#define BF_BLE_API __declspec (dllexport)
#else
#define BF_BLE_API __declspec (dllimport)
#endif
#elif defined(__GNUC__)
#define BF_BLE_API __attribute__ ((visibility ("default")))
#else
#define BF_BLE_API
#endif

/* Bumped on any incompatible change of this header. Adapters report it via
 * bf_ble_get_api_version, and BrainFlow refuses to use an adapter with a different value. */
#define BF_BLE_API_VERSION 1

#define BF_BLE_UUID_STR_LEN 37 /* 36 characters + null terminator */
#define BF_BLE_CHARACTERISTIC_MAX_COUNT 16
#define BF_BLE_DESCRIPTOR_MAX_COUNT 16
#define BF_BLE_ADV_DATA_MAX_LEN 27

    typedef enum
    {
        BF_BLE_SUCCESS = 0,
        BF_BLE_FAILURE = 1,
    } bf_ble_err_t;

    typedef struct
    {
        char value[BF_BLE_UUID_STR_LEN];
    } bf_ble_uuid_t;

    typedef struct
    {
        bf_ble_uuid_t uuid;
    } bf_ble_descriptor_t;

    typedef struct
    {
        bf_ble_uuid_t uuid;
        bool can_read;
        bool can_write_request;
        bool can_write_command;
        bool can_notify;
        bool can_indicate;
        size_t descriptor_count;
        bf_ble_descriptor_t descriptors[BF_BLE_DESCRIPTOR_MAX_COUNT];
    } bf_ble_characteristic_t;

    typedef struct
    {
        bf_ble_uuid_t uuid;
        size_t data_length; /* service advertisement data, if any */
        uint8_t data[BF_BLE_ADV_DATA_MAX_LEN];
        size_t characteristic_count;
        bf_ble_characteristic_t characteristics[BF_BLE_CHARACTERISTIC_MAX_COUNT];
    } bf_ble_service_t;

    typedef struct
    {
        uint16_t manufacturer_id;
        size_t data_length;
        uint8_t data[BF_BLE_ADV_DATA_MAX_LEN];
    } bf_ble_manufacturer_data_t;

    typedef void *bf_ble_adapter_t;
    typedef void *bf_ble_peripheral_t;

    typedef void (*bf_ble_on_scan_event_t) (bf_ble_adapter_t adapter, void *userdata);
    typedef void (*bf_ble_on_scan_peripheral_t) (
        bf_ble_adapter_t adapter, bf_ble_peripheral_t peripheral, void *userdata);
    typedef void (*bf_ble_on_notify_t) (bf_ble_peripheral_t peripheral, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t data_length, void *userdata);

    /* ---- common ---- */
    BF_BLE_API int bf_ble_get_api_version (void);
    /* Short adapter name, e.g. "btleplug" or "mock". Static string, do not free. */
    BF_BLE_API const char *bf_ble_get_backend_name (void);
    BF_BLE_API void bf_ble_free (void *handle);

    /* ---- adapter ---- */
    BF_BLE_API size_t bf_ble_adapter_get_count (void);
    BF_BLE_API bool bf_ble_adapter_is_bluetooth_enabled (void);
    BF_BLE_API bf_ble_adapter_t bf_ble_adapter_get_handle (size_t index);
    BF_BLE_API void bf_ble_adapter_release_handle (bf_ble_adapter_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_adapter_scan_for (bf_ble_adapter_t handle, int timeout_ms);
    BF_BLE_API bf_ble_err_t bf_ble_adapter_scan_start (bf_ble_adapter_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_adapter_scan_stop (bf_ble_adapter_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_start (
        bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata);
    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_stop (
        bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata);
    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_updated (
        bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata);
    BF_BLE_API bf_ble_err_t bf_ble_adapter_set_callback_on_scan_found (
        bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata);

    /* ---- peripheral ---- */
    /* MAC address ("AA:BB:CC:DD:EE:FF"), or the OS identifier where the MAC is hidden (macOS,
     * iOS). Free with bf_ble_free. */
    BF_BLE_API char *bf_ble_peripheral_address (bf_ble_peripheral_t handle);
    /* Advertised local name, "" if unknown. Free with bf_ble_free. */
    BF_BLE_API char *bf_ble_peripheral_identifier (bf_ble_peripheral_t handle);
    BF_BLE_API void bf_ble_peripheral_release_handle (bf_ble_peripheral_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_connect (bf_ble_peripheral_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_disconnect (bf_ble_peripheral_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_is_connected (
        bf_ble_peripheral_t handle, bool *connected);
    BF_BLE_API size_t bf_ble_peripheral_services_count (bf_ble_peripheral_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_services_get (
        bf_ble_peripheral_t handle, size_t index, bf_ble_service_t *service);
    BF_BLE_API size_t bf_ble_peripheral_manufacturer_data_count (bf_ble_peripheral_t handle);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_manufacturer_data_get (
        bf_ble_peripheral_t handle, size_t index, bf_ble_manufacturer_data_t *manufacturer_data);
    /* *data is allocated by the adapter; free with bf_ble_free. */
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_read (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, uint8_t **data, size_t *data_length);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_write_request (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, const uint8_t *data,
        size_t data_length);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_write_command (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, const uint8_t *data,
        size_t data_length);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_notify (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback,
        void *userdata);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_indicate (bf_ble_peripheral_t handle,
        bf_ble_uuid_t service, bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback,
        void *userdata);
    BF_BLE_API bf_ble_err_t bf_ble_peripheral_unsubscribe (
        bf_ble_peripheral_t handle, bf_ble_uuid_t service, bf_ble_uuid_t characteristic);

    /* ---- platform hooks ---- */
    /* Android only: hand the JavaVM (JavaVM*) to the adapter before first use. Adapters for other
     * platforms return BF_BLE_SUCCESS and ignore it. */
    BF_BLE_API bf_ble_err_t bf_ble_android_set_jvm (void *java_vm);

#ifdef __cplusplus
}
#endif
