#include "ble_lib_board.h"


BLELibBoard::BLELibBoard (int board_id, struct BrainFlowInputParams params)
    : Board (board_id, params)
{
}

BLELibBoard::~BLELibBoard ()
{
}

bool BLELibBoard::init_dll_loader ()
{
    std::string error;
    const BlePortApi *api = ble_port::get (&error);
    if (api == NULL)
    {
        Board::board_logger->error ("BLE port is not available: {}", error);
        return false;
    }
    Board::board_logger->debug ("BLE adapter: {}", api->get_backend_name ());
    return true;
}

// Every helper resolves the bound port and falls back to a failure value if binding failed, so
// drivers never dereference a missing adapter.
#define BLE_CALL(fallback, field, ...)                                                             \
    do                                                                                             \
    {                                                                                              \
        const BlePortApi *api = ble_port::get ();                                                  \
        if (api == NULL)                                                                           \
        {                                                                                          \
            safe_logger (spdlog::level::err, "BLE port is not initialized ({})", #field);          \
            return fallback;                                                                       \
        }                                                                                          \
        return api->field (__VA_ARGS__);                                                           \
    } while (0)

void BLELibBoard::ble_free (void *handle)
{
    BLE_CALL (, free, handle);
}

size_t BLELibBoard::ble_adapter_get_count (void)
{
    BLE_CALL (0, adapter_get_count);
}

bool BLELibBoard::ble_adapter_is_bluetooth_enabled (void)
{
    BLE_CALL (false, adapter_is_bluetooth_enabled);
}

bf_ble_adapter_t BLELibBoard::ble_adapter_get_handle (size_t index)
{
    BLE_CALL (NULL, adapter_get_handle, index);
}

void BLELibBoard::ble_adapter_release_handle (bf_ble_adapter_t handle)
{
    BLE_CALL (, adapter_release_handle, handle);
}

bf_ble_err_t BLELibBoard::ble_adapter_scan_for (bf_ble_adapter_t handle, int timeout_ms)
{
    BLE_CALL (BF_BLE_FAILURE, adapter_scan_for, handle, timeout_ms);
}

bf_ble_err_t BLELibBoard::ble_adapter_scan_start (bf_ble_adapter_t handle)
{
    BLE_CALL (BF_BLE_FAILURE, adapter_scan_start, handle);
}

bf_ble_err_t BLELibBoard::ble_adapter_scan_stop (bf_ble_adapter_t handle)
{
    BLE_CALL (BF_BLE_FAILURE, adapter_scan_stop, handle);
}

bf_ble_err_t BLELibBoard::ble_adapter_set_callback_on_scan_start (
    bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata)
{
    BLE_CALL (BF_BLE_FAILURE, adapter_set_callback_on_scan_start, handle, callback, userdata);
}

bf_ble_err_t BLELibBoard::ble_adapter_set_callback_on_scan_stop (
    bf_ble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata)
{
    BLE_CALL (BF_BLE_FAILURE, adapter_set_callback_on_scan_stop, handle, callback, userdata);
}

bf_ble_err_t BLELibBoard::ble_adapter_set_callback_on_scan_updated (
    bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata)
{
    BLE_CALL (BF_BLE_FAILURE, adapter_set_callback_on_scan_updated, handle, callback, userdata);
}

bf_ble_err_t BLELibBoard::ble_adapter_set_callback_on_scan_found (
    bf_ble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata)
{
    BLE_CALL (BF_BLE_FAILURE, adapter_set_callback_on_scan_found, handle, callback, userdata);
}

char *BLELibBoard::ble_peripheral_address (bf_ble_peripheral_t handle)
{
    BLE_CALL (NULL, peripheral_address, handle);
}

char *BLELibBoard::ble_peripheral_identifier (bf_ble_peripheral_t handle)
{
    BLE_CALL (NULL, peripheral_identifier, handle);
}

void BLELibBoard::ble_peripheral_release_handle (bf_ble_peripheral_t handle)
{
    BLE_CALL (, peripheral_release_handle, handle);
}

bf_ble_err_t BLELibBoard::ble_peripheral_connect (bf_ble_peripheral_t handle)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_connect, handle);
}

bf_ble_err_t BLELibBoard::ble_peripheral_disconnect (bf_ble_peripheral_t handle)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_disconnect, handle);
}

size_t BLELibBoard::ble_peripheral_services_count (bf_ble_peripheral_t handle)
{
    BLE_CALL (0, peripheral_services_count, handle);
}

bf_ble_err_t BLELibBoard::ble_peripheral_services_get (
    bf_ble_peripheral_t handle, size_t index, bf_ble_service_t *service)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_services_get, handle, index, service);
}

bf_ble_err_t BLELibBoard::ble_peripheral_write_request (bf_ble_peripheral_t handle,
    bf_ble_uuid_t service, bf_ble_uuid_t characteristic, const uint8_t *data, size_t data_length)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_write_request, handle, service, characteristic, data,
        data_length);
}

bf_ble_err_t BLELibBoard::ble_peripheral_write_command (bf_ble_peripheral_t handle,
    bf_ble_uuid_t service, bf_ble_uuid_t characteristic, const uint8_t *data, size_t data_length)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_write_command, handle, service, characteristic, data,
        data_length);
}

bf_ble_err_t BLELibBoard::ble_peripheral_notify (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
    bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback, void *userdata)
{
    BLE_CALL (
        BF_BLE_FAILURE, peripheral_notify, handle, service, characteristic, callback, userdata);
}

bf_ble_err_t BLELibBoard::ble_peripheral_indicate (bf_ble_peripheral_t handle,
    bf_ble_uuid_t service, bf_ble_uuid_t characteristic, bf_ble_on_notify_t callback,
    void *userdata)
{
    BLE_CALL (
        BF_BLE_FAILURE, peripheral_indicate, handle, service, characteristic, callback, userdata);
}

bf_ble_err_t BLELibBoard::ble_peripheral_unsubscribe (
    bf_ble_peripheral_t handle, bf_ble_uuid_t service, bf_ble_uuid_t characteristic)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_unsubscribe, handle, service, characteristic);
}

size_t BLELibBoard::ble_peripheral_manufacturer_data_count (bf_ble_peripheral_t handle)
{
    BLE_CALL (0, peripheral_manufacturer_data_count, handle);
}

bf_ble_err_t BLELibBoard::ble_peripheral_manufacturer_data_get (
    bf_ble_peripheral_t handle, size_t index, bf_ble_manufacturer_data_t *manufacturer_data)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_manufacturer_data_get, handle, index, manufacturer_data);
}

bf_ble_err_t BLELibBoard::ble_peripheral_read (bf_ble_peripheral_t handle, bf_ble_uuid_t service,
    bf_ble_uuid_t characteristic, uint8_t **data, size_t *data_length)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_read, handle, service, characteristic, data, data_length);
}

bf_ble_err_t BLELibBoard::ble_peripheral_is_connected (bf_ble_peripheral_t handle, bool *connected)
{
    BLE_CALL (BF_BLE_FAILURE, peripheral_is_connected, handle, connected);
}
