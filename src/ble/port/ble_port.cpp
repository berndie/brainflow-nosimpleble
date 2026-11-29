#include <cstdlib>
#include <mutex>
#include <string>

#include "ble_port.h"

#ifndef STATIC_BRAINFLOW_BLE
#include "get_dll_dir.h"
#include "runtime_dll_loader.h"
#endif

namespace
{
    std::once_flag bind_once;
    BlePortApi api_table;
    const BlePortApi *api = NULL;
    std::string bind_error;

#ifdef STATIC_BRAINFLOW_BLE
    bool bind_table (BlePortApi &t, std::string &error)
    {
        (void)error;
#define BF_BLE_BIND(field) t.field = &::bf_ble_##field
#include "ble_port_fields.inc"
#undef BF_BLE_BIND
        return true;
    }
#else
    DLLLoader *loader = NULL; // intentionally leaked: adapters own background threads

    std::string resolve_library_path ()
    {
        const char *override_path = std::getenv ("BRAINFLOW_BLE_LIB");
        if ((override_path != NULL) && (override_path[0] != '\0'))
        {
            return override_path;
        }
        char dll_dir[1024];
        std::string name = ble_port::default_library_name ();
        if (get_dll_path (dll_dir))
        {
            return std::string (dll_dir) + name;
        }
        return name;
    }

    bool bind_table (BlePortApi &t, std::string &error)
    {
        std::string path = resolve_library_path ();
        loader = new DLLLoader (path.c_str ());
        if (!loader->load_library ())
        {
            error = "failed to load BLE adapter library " + path;
            delete loader;
            loader = NULL;
            return false;
        }
        bool ok = true;
#define BF_BLE_BIND(field)                                                                         \
    do                                                                                             \
    {                                                                                              \
        void *sym = loader->get_address ("bf_ble_" #field);                                        \
        if (sym == NULL)                                                                           \
        {                                                                                          \
            error += std::string (error.empty () ? "" : ", ") + "missing symbol bf_ble_" #field;   \
            ok = false;                                                                            \
        }                                                                                          \
        *(void **)(&t.field) = sym;                                                                \
    } while (0)
#include "ble_port_fields.inc"
#undef BF_BLE_BIND
        if (!ok)
        {
            error = path + ": " + error;
        }
        return ok;
    }
#endif

    void bind_adapter ()
    {
        std::string error;
        if (!bind_table (api_table, error))
        {
            bind_error = error;
            return;
        }
        int version = api_table.get_api_version ();
        if (version != BF_BLE_API_VERSION)
        {
            bind_error = "BLE adapter API version " + std::to_string (version) +
                " does not match expected version " + std::to_string (BF_BLE_API_VERSION);
            return;
        }
        api = &api_table;
    }
}

std::string ble_port::default_library_name ()
{
#ifdef _WIN32
    return (sizeof (void *) == 4) ? "brainflow_ble32.dll" : "brainflow_ble.dll";
#elif defined(__APPLE__)
    return "libbrainflow_ble.dylib";
#else
    return "libbrainflow_ble.so";
#endif
}

const BlePortApi *ble_port::get (std::string *error)
{
    std::call_once (bind_once, bind_adapter);
    if ((api == NULL) && (error != NULL))
    {
        *error = bind_error;
    }
    return api;
}
