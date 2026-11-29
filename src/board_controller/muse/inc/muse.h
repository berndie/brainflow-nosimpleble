#pragma once

#include "ble_lib_board.h"
#include <condition_variable>
#include <mutex>
#include <string>
#include <utility>
#include <vector>


class Muse : public BLELibBoard
{

protected:
    volatile bf_ble_adapter_t muse_adapter;
    volatile bf_ble_peripheral_t muse_peripheral;
    bool initialized;
    bool is_streaming;
    std::mutex m;
    std::mutex callback_lock;
    std::condition_variable cv;
    std::vector<std::pair<bf_ble_uuid_t, bf_ble_uuid_t>> notified_characteristics;
    std::pair<bf_ble_uuid_t, bf_ble_uuid_t> control_characteristics;
    std::vector<std::vector<double>> current_default_buf;
    std::vector<std::vector<double>> current_aux_buf;
    std::vector<std::vector<double>> current_anc_buf;
    std::vector<bool> new_eeg_data;
    std::vector<bool> new_ppg_data;
    double last_fifth_chan_timestamp; // used to determine 4 or 5 channels used
    double last_ppg_timestamp;        // used for timestamp correction
    double last_eeg_timestamp;        // used for timestamp correction
    double last_aux_timestamp;        // used for timestamp correction
    std::string muse_preset;

public:
    Muse (int board_id, struct BrainFlowInputParams params);
    ~Muse () override;

    int prepare_session () override;
    int start_stream (int buffer_size, const char *streamer_params) override;
    int stop_stream () override;
    int release_session () override;
    int config_board (std::string config, std::string &response) override;
    int config_board (std::string config);

    void adapter_on_scan_found (bf_ble_adapter_t adapter, bf_ble_peripheral_t peripheral);
    void peripheral_on_eeg (bf_ble_peripheral_t peripheral, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t size, size_t channel_num);
    void peripheral_on_ppg (bf_ble_peripheral_t peripheral, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t size, size_t ppg_num);
    void peripheral_on_accel (bf_ble_peripheral_t peripheral, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t size);
    void peripheral_on_gyro (bf_ble_peripheral_t peripheral, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t size);
    void peripheral_on_status (bf_ble_peripheral_t peripheral, bf_ble_uuid_t service,
        bf_ble_uuid_t characteristic, const uint8_t *data, size_t size);
};
