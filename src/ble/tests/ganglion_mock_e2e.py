"""End-to-end check of a BLE board driver through the BrainFlow BLE port.

Runs GANGLION_NATIVE_BOARD through the Python binding with the mock BLE adapter, which
simulates a Ganglion (firmware 3). Exercises: adapter loading, scan + match by name, connect,
service discovery, firmware autodetect (characteristic read), notify, write command
(start/stop), and teardown.

    BRAINFLOW_BLE_LIB=compiled/libbrainflow_ble_mock.so python3 src/ble/tests/ganglion_mock_e2e.py
"""
import os
import sys
import time

from brainflow.board_shim import BoardIds, BoardShim, BrainFlowInputParams


def main():
    if not os.environ.get('BRAINFLOW_BLE_LIB'):
        sys.exit('set BRAINFLOW_BLE_LIB to the mock adapter library')
    BoardShim.enable_dev_board_logger()
    params = BrainFlowInputParams()
    params.timeout = 5
    params.other_info = 'fw:auto'
    board_id = BoardIds.GANGLION_NATIVE_BOARD.value
    board = BoardShim(board_id, params)
    board.prepare_session()
    try:
        assert board.config_board('get_firmware_version') == '3', 'firmware autodetect failed'
        board.start_stream()
        time.sleep(2)
        data = board.get_board_data()
        board.stop_stream()
    finally:
        board.release_session()

    samples = data.shape[1]
    package_ids = data[BoardShim.get_package_num_channel(board_id)]
    print('samples received: %d' % samples)
    # mock sends 100 packets/s with 2 samples each
    assert samples >= 200, 'expected >= 200 samples in 2 s, got %d' % samples
    assert set(package_ids[:20]).issubset(set(range(1, 101))), 'unexpected package ids'
    print('OK')


if __name__ == '__main__':
    main()
