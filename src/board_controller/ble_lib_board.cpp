#include "ble_lib_board.h"
#include "ble_port.h"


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

void BLELibBoard::simpleble_free (void *handle)
{
    BLE_CALL (, free, handle);
}

size_t BLELibBoard::simpleble_adapter_get_count (void)
{
    BLE_CALL (0, adapter_get_count);
}

bool BLELibBoard::simpleble_adapter_is_bluetooth_enabled (void)
{
    BLE_CALL (false, adapter_is_bluetooth_enabled);
}

simpleble_adapter_t BLELibBoard::simpleble_adapter_get_handle (size_t index)
{
    BLE_CALL (NULL, adapter_get_handle, index);
}

void BLELibBoard::simpleble_adapter_release_handle (simpleble_adapter_t handle)
{
    BLE_CALL (, adapter_release_handle, handle);
}

simpleble_err_t BLELibBoard::simpleble_adapter_scan_for (simpleble_adapter_t handle, int timeout_ms)
{
    BLE_CALL (SIMPLEBLE_FAILURE, adapter_scan_for, handle, timeout_ms);
}

simpleble_err_t BLELibBoard::simpleble_adapter_scan_start (simpleble_adapter_t handle)
{
    BLE_CALL (SIMPLEBLE_FAILURE, adapter_scan_start, handle);
}

simpleble_err_t BLELibBoard::simpleble_adapter_scan_stop (simpleble_adapter_t handle)
{
    BLE_CALL (SIMPLEBLE_FAILURE, adapter_scan_stop, handle);
}

simpleble_err_t BLELibBoard::simpleble_adapter_set_callback_on_scan_start (
    simpleble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata)
{
    BLE_CALL (SIMPLEBLE_FAILURE, adapter_set_callback_on_scan_start, handle, callback, userdata);
}

simpleble_err_t BLELibBoard::simpleble_adapter_set_callback_on_scan_stop (
    simpleble_adapter_t handle, bf_ble_on_scan_event_t callback, void *userdata)
{
    BLE_CALL (SIMPLEBLE_FAILURE, adapter_set_callback_on_scan_stop, handle, callback, userdata);
}

simpleble_err_t BLELibBoard::simpleble_adapter_set_callback_on_scan_updated (
    simpleble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata)
{
    BLE_CALL (SIMPLEBLE_FAILURE, adapter_set_callback_on_scan_updated, handle, callback, userdata);
}

simpleble_err_t BLELibBoard::simpleble_adapter_set_callback_on_scan_found (
    simpleble_adapter_t handle, bf_ble_on_scan_peripheral_t callback, void *userdata)
{
    BLE_CALL (SIMPLEBLE_FAILURE, adapter_set_callback_on_scan_found, handle, callback, userdata);
}

char *BLELibBoard::simpleble_peripheral_address (simpleble_peripheral_t handle)
{
    BLE_CALL (NULL, peripheral_address, handle);
}

char *BLELibBoard::simpleble_peripheral_identifier (simpleble_peripheral_t handle)
{
    BLE_CALL (NULL, peripheral_identifier, handle);
}

void BLELibBoard::simpleble_peripheral_release_handle (simpleble_peripheral_t handle)
{
    BLE_CALL (, peripheral_release_handle, handle);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_connect (simpleble_peripheral_t handle)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_connect, handle);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_disconnect (simpleble_peripheral_t handle)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_disconnect, handle);
}

size_t BLELibBoard::simpleble_peripheral_services_count (simpleble_peripheral_t handle)
{
    BLE_CALL (0, peripheral_services_count, handle);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_services_get (
    simpleble_peripheral_t handle, size_t index, simpleble_service_t *service)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_services_get, handle, index, service);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_write_request (simpleble_peripheral_t handle,
    simpleble_uuid_t service, simpleble_uuid_t characteristic, const uint8_t *data,
    size_t data_length)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_write_request, handle, service, characteristic, data,
        data_length);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_write_command (simpleble_peripheral_t handle,
    simpleble_uuid_t service, simpleble_uuid_t characteristic, const uint8_t *data,
    size_t data_length)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_write_command, handle, service, characteristic, data,
        data_length);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_notify (simpleble_peripheral_t handle,
    simpleble_uuid_t service, simpleble_uuid_t characteristic, bf_ble_on_notify_t callback,
    void *userdata)
{
    BLE_CALL (
        SIMPLEBLE_FAILURE, peripheral_notify, handle, service, characteristic, callback, userdata);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_indicate (simpleble_peripheral_t handle,
    simpleble_uuid_t service, simpleble_uuid_t characteristic, bf_ble_on_notify_t callback,
    void *userdata)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_indicate, handle, service, characteristic, callback,
        userdata);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_unsubscribe (
    simpleble_peripheral_t handle, simpleble_uuid_t service, simpleble_uuid_t characteristic)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_unsubscribe, handle, service, characteristic);
}

size_t BLELibBoard::simpleble_peripheral_manufacturer_data_count (simpleble_peripheral_t handle)
{
    BLE_CALL (0, peripheral_manufacturer_data_count, handle);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_manufacturer_data_get (
    simpleble_peripheral_t handle, size_t index, simpleble_manufacturer_data_t *manufacturer_data)
{
    BLE_CALL (
        SIMPLEBLE_FAILURE, peripheral_manufacturer_data_get, handle, index, manufacturer_data);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_read (simpleble_peripheral_t handle,
    simpleble_uuid_t service, simpleble_uuid_t characteristic, uint8_t **data, size_t *data_length)
{
    BLE_CALL (
        SIMPLEBLE_FAILURE, peripheral_read, handle, service, characteristic, data, data_length);
}

simpleble_err_t BLELibBoard::simpleble_peripheral_is_connected (
    simpleble_peripheral_t handle, bool *connected)
{
    BLE_CALL (SIMPLEBLE_FAILURE, peripheral_is_connected, handle, connected);
}

// simplecble/android.h compatibility: upstream board_controller.cpp calls this from JNI_OnLoad.
extern "C" void simpleble_android_set_jvm (void *java_vm)
{
    const BlePortApi *api = ble_port::get ();
    if ((api == NULL) || (api->android_set_jvm (java_vm) != BF_BLE_SUCCESS))
    {
        Board::board_logger->error ("failed to hand the JavaVM to the BLE adapter");
    }
}
