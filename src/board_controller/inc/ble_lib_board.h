#pragma once

#include "ble_port.h"
#include "board.h"
#include "board_controller.h"


// Base class for boards that talk BLE through the BrainFlow BLE port (brainflow_ble.h).
// Drivers call the ble_* helpers below; which BLE stack serves them is decided by the adapter
// that ble_port binds (btleplug by default, the mock adapter in tests).
class BLELibBoard : public Board
{
protected:
    // Binds the BLE port; returns false (and logs why) if no usable adapter is available.
    static bool init_dll_loader ();

    // common
    void ble_free (void *handle);
    // adapter
    size_t ble_adapter_get_count (void);
    bool ble_adapter_is_bluetooth_enabled (void);
    bf_ble_adapter_t ble_adapter_get_handle (size_t index);
    void ble_adapter_release_handle (bf_ble_adapter_t handle);
    bf_ble_err_t ble_adapter_scan_for (bf_ble_adapter_t handle, int timeout_ms);
    bf_ble_err_t ble_adapter_scan_start (bf_ble_adapter_t handle);
    bf_ble_err_t ble_adapter_scan_stop (bf_ble_adapter_t handle);
    bf_ble_err_t ble_adapter_set_callback_on_scan_start (
        bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata);
    bf_ble_err_t ble_adapter_set_callback_on_scan_stop (
        bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata);
    bf_ble_err_t ble_adapter_set_callback_on_scan_updated (
        bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata);
    bf_ble_err_t ble_adapter_set_callback_on_scan_found (
        bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata);
    // peripheral
    char *ble_peripheral_address (bf_ble_peripheral_t handle);
    char *ble_peripheral_identifier (bf_ble_peripheral_t handle);
    void ble_peripheral_release_handle (bf_ble_peripheral_t handle);
    bf_ble_err_t ble_peripheral_connect (bf_ble_peripheral_t handle);
    bf_ble_err_t ble_peripheral_disconnect (bf_ble_peripheral_t handle);
    size_t ble_peripheral_services_count (bf_ble_peripheral_t handle);
    bf_ble_err_t ble_peripheral_services_get (
        bf_ble_peripheral_t handle, size_t index, bf_ble_service_t *service);
    bf_ble_err_t ble_peripheral_write_request (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t data_length);
    bf_ble_err_t ble_peripheral_write_command (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t data_length);
    bf_ble_err_t ble_peripheral_notify (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback, void *userdata);
    bf_ble_err_t ble_peripheral_indicate (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback, void *userdata);
    bf_ble_err_t ble_peripheral_unsubscribe (
        bf_ble_peripheral_t handle, bf_ble_uuid_t service, bf_ble_uuid_t characteristic);
    size_t ble_peripheral_manufacturer_data_count (bf_ble_peripheral_t handle);
    bf_ble_err_t ble_peripheral_manufacturer_data_get (
        bf_ble_peripheral_t handle, size_t index, bf_ble_manufacturer_data_t *manufacturer_data);
    bf_ble_err_t ble_peripheral_read (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, uint8_t **data, size_t *data_length);
    bf_ble_err_t ble_peripheral_is_connected (bf_ble_peripheral_t handle, bool *connected);

public:
    BLELibBoard (int board_id, struct BrainFlowInputParams params);
    ~BLELibBoard () override;
};
