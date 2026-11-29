#pragma once

#include <string>

#include "brainflow_ble/brainflow_ble.h"

// C++ side of the BLE port: one table of function pointers that drivers call through.
//
// The table is bound exactly once, either from a runtime-loaded adapter library (default) or,
// when BrainFlow is built with STATIC_BRAINFLOW_BLE (iOS/Android), from adapter symbols linked
// into the binary. The adapter library is never unloaded: adapters own background threads.
//
// Adapter selection for dynamic builds:
//   1. BRAINFLOW_BLE_LIB environment variable: full path of an adapter library (e.g. the mock
//      adapter used by tests), or
//   2. the default adapter library next to the BoardController library.
struct BlePortApi
{
    int (*get_api_version) (void);
    const char *(*get_backend_name) (void);
    void (*free) (void *);

    size_t (*adapter_get_count) (void);
    bool (*adapter_is_bluetooth_enabled) (void);
    bf_ble_adapter_t (*adapter_get_handle) (size_t);
    void (*adapter_release_handle) (bf_ble_adapter_t);
    bf_ble_err_t (*adapter_scan_for) (bf_ble_adapter_t, int);
    bf_ble_err_t (*adapter_scan_start) (bf_ble_adapter_t);
    bf_ble_err_t (*adapter_scan_stop) (bf_ble_adapter_t);
    bf_ble_err_t (*adapter_set_callback_on_scan_start) (
        bf_ble_adapter_t, bf_ble_on_scan_event_t, void *);
    bf_ble_err_t (*adapter_set_callback_on_scan_stop) (
        bf_ble_adapter_t, bf_ble_on_scan_event_t, void *);
    bf_ble_err_t (*adapter_set_callback_on_scan_updated) (
        bf_ble_adapter_t, bf_ble_on_scan_peripheral_t, void *);
    bf_ble_err_t (*adapter_set_callback_on_scan_found) (
        bf_ble_adapter_t, bf_ble_on_scan_peripheral_t, void *);

    char *(*peripheral_address) (bf_ble_peripheral_t);
    char *(*peripheral_identifier) (bf_ble_peripheral_t);
    void (*peripheral_release_handle) (bf_ble_peripheral_t);
    bf_ble_err_t (*peripheral_connect) (bf_ble_peripheral_t);
    bf_ble_err_t (*peripheral_disconnect) (bf_ble_peripheral_t);
    bf_ble_err_t (*peripheral_is_connected) (bf_ble_peripheral_t, bool *);
    size_t (*peripheral_services_count) (bf_ble_peripheral_t);
    bf_ble_err_t (*peripheral_services_get) (bf_ble_peripheral_t, size_t, bf_ble_service_t *);
    size_t (*peripheral_manufacturer_data_count) (bf_ble_peripheral_t);
    bf_ble_err_t (*peripheral_manufacturer_data_get) (
        bf_ble_peripheral_t, size_t, bf_ble_manufacturer_data_t *);
    bf_ble_err_t (*peripheral_read) (
        bf_ble_peripheral_t, bf_ble_uuid_t, bf_ble_uuid_t, uint8_t **, size_t *);
    bf_ble_err_t (*peripheral_write_request) (
        bf_ble_peripheral_t, bf_ble_uuid_t, bf_ble_uuid_t, const uint8_t *, size_t);
    bf_ble_err_t (*peripheral_write_command) (
        bf_ble_peripheral_t, bf_ble_uuid_t, bf_ble_uuid_t, const uint8_t *, size_t);
    bf_ble_err_t (*peripheral_notify) (
        bf_ble_peripheral_t, bf_ble_uuid_t, bf_ble_uuid_t, bf_ble_on_notify_t, void *);
    bf_ble_err_t (*peripheral_indicate) (
        bf_ble_peripheral_t, bf_ble_uuid_t, bf_ble_uuid_t, bf_ble_on_notify_t, void *);
    bf_ble_err_t (*peripheral_unsubscribe) (bf_ble_peripheral_t, bf_ble_uuid_t, bf_ble_uuid_t);

    bf_ble_err_t (*android_set_jvm) (void *);
};

namespace ble_port
{
    // Default adapter library file name for this platform.
    std::string default_library_name ();

    // Binds the port on first call (thread safe) and returns the table, or NULL if no valid
    // adapter could be loaded. On failure, error (if given) describes why.
    const BlePortApi *get (std::string *error = NULL);
}
