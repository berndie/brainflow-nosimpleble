#pragma once

// Source compatibility for upstream board_controller.cpp, which hands the JavaVM to the BLE
// stack on Android. Forwards to the BrainFlow BLE port; see simplecble/types.h.

#ifdef __cplusplus
extern "C"
{
#endif

    void simpleble_android_set_jvm (void *java_vm);

#ifdef __cplusplus
}
#endif
