#pragma once

// Source compatibility for upstream BrainFlow BLE drivers.
//
// Upstream drivers are written against SimpleBLE's C types (#include "simplecble/types.h").
// This fork does not ship SimpleBLE; this header maps those type names onto the BrainFlow BLE
// port (brainflow_ble.h), whose structs have the same layout. It lets driver files from
// upstream compile unchanged, which keeps merges from brainflow-dev/brainflow conflict free.
//
// It contains no SimpleBLE code. Do not add declarations here that the port does not provide.

#include "brainflow_ble/brainflow_ble.h"

#define SIMPLEBLE_UUID_STR_LEN BF_BLE_UUID_STR_LEN
#define SIMPLEBLE_CHARACTERISTIC_MAX_COUNT BF_BLE_CHARACTERISTIC_MAX_COUNT
#define SIMPLEBLE_DESCRIPTOR_MAX_COUNT BF_BLE_DESCRIPTOR_MAX_COUNT

typedef bf_ble_err_t simpleble_err_t;
#define SIMPLEBLE_SUCCESS BF_BLE_SUCCESS
#define SIMPLEBLE_FAILURE BF_BLE_FAILURE

typedef bf_ble_uuid_t simpleble_uuid_t;
typedef bf_ble_descriptor_t simpleble_descriptor_t;
typedef bf_ble_characteristic_t simpleble_characteristic_t;
typedef bf_ble_service_t simpleble_service_t;
typedef bf_ble_manufacturer_data_t simpleble_manufacturer_data_t;
typedef bf_ble_adapter_t simpleble_adapter_t;
typedef bf_ble_peripheral_t simpleble_peripheral_t;
