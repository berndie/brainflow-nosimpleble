//! BrainFlow BLE adapter backed by btleplug.
//!
//! Implements the C ABI declared in `src/ble/include/brainflow_ble/brainflow_ble.h` (the BLE
//! *port*). Every exported function is a blocking wrapper around btleplug's async API, driven by
//! a process-wide tokio runtime.
//!
//! Threading model:
//!   * btleplug futures run on the tokio runtime (`rt()`).
//!   * Callbacks into C/C++ never run on runtime threads. They are queued to one dedicated
//!     dispatcher thread, so callbacks can call back into this library (which uses `block_on`)
//!     and run in the order the events arrived.
//!   * Each adapter/peripheral handle has an `invoke_guard` that is held while one of its
//!     callbacks runs. Unsubscribe/release take it to guarantee that no callback is still running
//!     after they return (skipped when called from the dispatcher thread itself).

use std::collections::HashMap;
use std::ffi::{c_char, c_int, c_void, CStr};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::mpsc;
use std::sync::{Arc, Mutex, MutexGuard, OnceLock};
use std::thread::{self, ThreadId};
use std::time::Duration;

use btleplug::api::{
    BDAddr, Central, CentralEvent, CentralState, CharPropFlags, Characteristic, Manager as _,
    Peripheral as _, ScanFilter, WriteType,
};
use btleplug::platform::{Adapter, Manager, Peripheral, PeripheralId};
use futures::StreamExt;
use tokio::runtime::Runtime;
use tokio::task::JoinHandle;
use uuid::Uuid;

// ---------------------------------------------------------------------------------------------
// C ABI types (must match brainflow_ble.h)
// ---------------------------------------------------------------------------------------------

const BF_BLE_API_VERSION: c_int = 1;
const BF_BLE_UUID_STR_LEN: usize = 37;
const BF_BLE_CHARACTERISTIC_MAX_COUNT: usize = 16;
const BF_BLE_DESCRIPTOR_MAX_COUNT: usize = 16;
const BF_BLE_ADV_DATA_MAX_LEN: usize = 27;

#[repr(C)]
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum BfBleErr {
    Success = 0,
    Failure = 1,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct BfBleUuid {
    pub value: [c_char; BF_BLE_UUID_STR_LEN],
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct BfBleDescriptor {
    pub uuid: BfBleUuid,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct BfBleCharacteristic {
    pub uuid: BfBleUuid,
    pub can_read: bool,
    pub can_write_request: bool,
    pub can_write_command: bool,
    pub can_notify: bool,
    pub can_indicate: bool,
    pub descriptor_count: usize,
    pub descriptors: [BfBleDescriptor; BF_BLE_DESCRIPTOR_MAX_COUNT],
}

#[repr(C)]
pub struct BfBleService {
    pub uuid: BfBleUuid,
    pub data_length: usize,
    pub data: [u8; BF_BLE_ADV_DATA_MAX_LEN],
    pub characteristic_count: usize,
    pub characteristics: [BfBleCharacteristic; BF_BLE_CHARACTERISTIC_MAX_COUNT],
}

#[repr(C)]
pub struct BfBleManufacturerData {
    pub manufacturer_id: u16,
    pub data_length: usize,
    pub data: [u8; BF_BLE_ADV_DATA_MAX_LEN],
}

type OnScanEvent = extern "C" fn(*mut c_void, *mut c_void);
type OnScanPeripheral = extern "C" fn(*mut c_void, *mut c_void, *mut c_void);
type OnNotify = extern "C" fn(*mut c_void, BfBleUuid, BfBleUuid, *const u8, usize, *mut c_void);

// ---------------------------------------------------------------------------------------------
// Runtime, manager, dispatcher, logging
// ---------------------------------------------------------------------------------------------

const OP_TIMEOUT: Duration = Duration::from_secs(10);
const CONNECT_TIMEOUT: Duration = Duration::from_secs(15);

fn rt() -> &'static Runtime {
    static RT: OnceLock<Runtime> = OnceLock::new();
    RT.get_or_init(|| {
        tokio::runtime::Builder::new_multi_thread()
            .worker_threads(2)
            .thread_name("brainflow-ble-rt")
            .enable_all()
            .build()
            .expect("failed to create tokio runtime")
    })
}

fn debug_enabled() -> bool {
    static ON: OnceLock<bool> = OnceLock::new();
    *ON.get_or_init(|| std::env::var_os("BRAINFLOW_BLE_DEBUG").is_some())
}

macro_rules! log_debug {
    ($($arg:tt)*) => {
        if debug_enabled() {
            eprintln!("[brainflow_ble/btleplug] {}", format!($($arg)*));
        }
    };
}

/// Runs a future on the runtime with a timeout and flattens the result.
fn block_on_timeout<T, F>(what: &str, timeout: Duration, fut: F) -> Option<T>
where
    F: std::future::Future<Output = btleplug::Result<T>>,
{
    match rt().block_on(async { tokio::time::timeout(timeout, fut).await }) {
        Ok(Ok(v)) => Some(v),
        Ok(Err(e)) => {
            log_debug!("{} failed: {}", what, e);
            None
        }
        Err(_) => {
            log_debug!("{} timed out after {:?}", what, timeout);
            None
        }
    }
}

fn manager() -> Option<Manager> {
    // Manager creation can fail transiently (no BlueZ / D-Bus yet), so retry on every call
    // until it succeeds once.
    static MANAGER: Mutex<Option<Manager>> = Mutex::new(None);
    let mut guard = lock(&MANAGER);
    if guard.is_none() {
        *guard = block_on_timeout("Manager::new", OP_TIMEOUT, Manager::new());
    }
    guard.clone()
}

fn adapters() -> Vec<Adapter> {
    match manager() {
        Some(m) => block_on_timeout("Manager::adapters", OP_TIMEOUT, m.adapters()).unwrap_or_default(),
        None => Vec::new(),
    }
}

type Job = Box<dyn FnOnce() + Send + 'static>;

struct Dispatcher {
    tx: Mutex<mpsc::Sender<Job>>,
    thread_id: ThreadId,
}

fn dispatcher() -> &'static Dispatcher {
    static D: OnceLock<Dispatcher> = OnceLock::new();
    D.get_or_init(|| {
        let (tx, rx) = mpsc::channel::<Job>();
        let handle = thread::Builder::new()
            .name("brainflow-ble-callbacks".into())
            .spawn(move || {
                for job in rx {
                    if catch_unwind(AssertUnwindSafe(job)).is_err() {
                        log_debug!("panic inside callback job");
                    }
                }
            })
            .expect("failed to spawn dispatcher thread");
        Dispatcher { tx: Mutex::new(tx), thread_id: handle.thread().id() }
    })
}

fn dispatch(job: Job) {
    let _ = lock(&dispatcher().tx).send(job);
}

fn on_dispatcher_thread() -> bool {
    thread::current().id() == dispatcher().thread_id
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}

/// Raw pointers/userdata crossing into the dispatcher thread.
#[derive(Clone, Copy)]
struct SendPtr(*mut c_void);
unsafe impl Send for SendPtr {}
unsafe impl Sync for SendPtr {}

// ---------------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------------

fn uuid_to_c(u: &Uuid) -> BfBleUuid {
    let mut out = BfBleUuid { value: [0; BF_BLE_UUID_STR_LEN] };
    let s = u.hyphenated().to_string();
    for (i, b) in s.bytes().take(BF_BLE_UUID_STR_LEN - 1).enumerate() {
        out.value[i] = b as c_char;
    }
    out
}

fn uuid_from_c(u: &BfBleUuid) -> Option<Uuid> {
    let bytes: Vec<u8> = u.value.iter().take_while(|c| **c != 0).map(|c| *c as u8).collect();
    let s = std::str::from_utf8(&bytes).ok()?;
    Uuid::parse_str(s).ok()
}

fn malloc_bytes(data: &[u8], nul_terminate: bool) -> *mut u8 {
    let len = data.len() + usize::from(nul_terminate);
    unsafe {
        let p = libc::malloc(len.max(1)) as *mut u8;
        if p.is_null() {
            return p;
        }
        std::ptr::copy_nonoverlapping(data.as_ptr(), p, data.len());
        if nul_terminate {
            *p.add(data.len()) = 0;
        }
        p
    }
}

fn malloc_string(s: &str) -> *mut c_char {
    malloc_bytes(s.as_bytes(), true) as *mut c_char
}

fn copy_adv(src: &[u8], dst: &mut [u8; BF_BLE_ADV_DATA_MAX_LEN]) -> usize {
    let n = src.len().min(BF_BLE_ADV_DATA_MAX_LEN);
    dst[..n].copy_from_slice(&src[..n]);
    n
}

fn ffi<T>(default: T, f: impl FnOnce() -> T) -> T {
    catch_unwind(AssertUnwindSafe(f)).unwrap_or_else(|_| {
        log_debug!("panic caught at FFI boundary");
        default
    })
}

fn err(ok: bool) -> BfBleErr {
    if ok {
        BfBleErr::Success
    } else {
        BfBleErr::Failure
    }
}

// ---------------------------------------------------------------------------------------------
// Adapter handle
// ---------------------------------------------------------------------------------------------

#[derive(Default)]
struct ScanCallbacks {
    on_start: Option<(OnScanEvent, SendPtr)>,
    on_stop: Option<(OnScanEvent, SendPtr)>,
    on_found: Option<(OnScanPeripheral, SendPtr)>,
    on_updated: Option<(OnScanPeripheral, SendPtr)>,
}

struct AdapterInner {
    adapter: Adapter,
    callbacks: Mutex<ScanCallbacks>,
    invoke_guard: Mutex<()>,
    scan_task: Mutex<Option<JoinHandle<()>>>,
    scanning: AtomicBool,
    scan_generation: AtomicU64,
    released: AtomicBool,
}

impl AdapterInner {
    fn handle_ptr(self: &Arc<Self>) -> *mut c_void {
        Arc::as_ptr(self) as *mut c_void
    }
}

/// Borrow the adapter behind a C handle without taking ownership.
unsafe fn adapter_ref(handle: *mut c_void) -> Option<Arc<AdapterInner>> {
    if handle.is_null() {
        return None;
    }
    let ptr = handle as *const AdapterInner;
    Arc::increment_strong_count(ptr);
    Some(Arc::from_raw(ptr))
}

fn dispatch_scan_event(inner: &Arc<AdapterInner>, start: bool) {
    let inner = inner.clone();
    dispatch(Box::new(move || {
        if inner.released.load(Ordering::SeqCst) {
            return;
        }
        let _g = lock(&inner.invoke_guard);
        let cb = {
            let cbs = lock(&inner.callbacks);
            if start { cbs.on_start } else { cbs.on_stop }
        };
        if let Some((f, ud)) = cb {
            f(inner.handle_ptr(), ud.0);
        }
    }));
}

fn dispatch_scan_peripheral(
    inner: &Arc<AdapterInner>,
    generation: u64,
    peripheral: Peripheral,
    found: bool,
) {
    let inner = inner.clone();
    dispatch(Box::new(move || {
        if inner.released.load(Ordering::SeqCst)
            || !inner.scanning.load(Ordering::SeqCst)
            || inner.scan_generation.load(Ordering::SeqCst) != generation
        {
            return;
        }
        let _g = lock(&inner.invoke_guard);
        let cb = {
            let cbs = lock(&inner.callbacks);
            if found { cbs.on_found } else { cbs.on_updated }
        };
        if let Some((f, ud)) = cb {
            let p = PeripheralInner::new(peripheral);
            f(inner.handle_ptr(), Arc::into_raw(p) as *mut c_void, ud.0);
        }
    }));
}

async fn peripheral_name(p: &Peripheral) -> String {
    match p.properties().await {
        Ok(Some(props)) => props.local_name.or(props.advertisement_name).unwrap_or_default(),
        _ => String::new(),
    }
}

async fn scan_loop(
    inner: Arc<AdapterInner>,
    generation: u64,
    mut events: std::pin::Pin<Box<dyn futures::Stream<Item = CentralEvent> + Send>>,
) {
    // value: whether the peripheral had a name when it was reported as found
    let mut seen: HashMap<PeripheralId, bool> = HashMap::new();
    while let Some(event) = events.next().await {
        if !inner.scanning.load(Ordering::SeqCst)
            || inner.scan_generation.load(Ordering::SeqCst) != generation
        {
            break;
        }
        let id = match event {
            CentralEvent::DeviceDiscovered(id)
            | CentralEvent::DeviceUpdated(id)
            | CentralEvent::ManufacturerDataAdvertisement { id, .. }
            | CentralEvent::ServiceDataAdvertisement { id, .. }
            | CentralEvent::ServicesAdvertisement { id, .. }
            | CentralEvent::RssiUpdate { id, .. } => id,
            _ => continue,
        };
        let peripheral = match inner.adapter.peripheral(&id).await {
            Ok(p) => p,
            Err(_) => continue,
        };
        let has_name = !peripheral_name(&peripheral).await.is_empty();
        let found = match seen.get(&id) {
            None => true,
            Some(false) if has_name => true,
            Some(_) => false,
        };
        if found {
            seen.insert(id, has_name);
        }
        dispatch_scan_peripheral(&inner, generation, peripheral, found);
    }
}

fn scan_start(inner: &Arc<AdapterInner>) -> bool {
    if inner.scanning.load(Ordering::SeqCst) {
        return true;
    }
    let adapter = inner.adapter.clone();
    let events = match block_on_timeout("Central::events", OP_TIMEOUT, adapter.events()) {
        Some(e) => e,
        None => return false,
    };
    if block_on_timeout("Central::start_scan", OP_TIMEOUT, adapter.start_scan(ScanFilter::default()))
        .is_none()
    {
        return false;
    }
    let generation = inner.scan_generation.fetch_add(1, Ordering::SeqCst) + 1;
    inner.scanning.store(true, Ordering::SeqCst);
    let task = rt().spawn(scan_loop(inner.clone(), generation, events));
    if let Some(old) = lock(&inner.scan_task).replace(task) {
        old.abort();
    }
    dispatch_scan_event(inner, true);
    true
}

fn scan_stop(inner: &Arc<AdapterInner>) -> bool {
    let was_scanning = inner.scanning.swap(false, Ordering::SeqCst);
    inner.scan_generation.fetch_add(1, Ordering::SeqCst);
    if let Some(task) = lock(&inner.scan_task).take() {
        task.abort();
    }
    if !was_scanning {
        return true;
    }
    let adapter = inner.adapter.clone();
    let ok = block_on_timeout("Central::stop_scan", OP_TIMEOUT, adapter.stop_scan()).is_some();
    dispatch_scan_event(inner, false);
    ok
}

// ---------------------------------------------------------------------------------------------
// Peripheral handle
// ---------------------------------------------------------------------------------------------

#[derive(Clone, Copy)]
struct Subscription {
    service: Uuid,
    callback: OnNotify,
    userdata: SendPtr,
}

struct PeripheralInner {
    peripheral: Peripheral,
    subs: Mutex<HashMap<(Uuid, Uuid), Subscription>>,
    invoke_guard: Mutex<()>,
    notify_task: Mutex<Option<JoinHandle<()>>>,
    released: AtomicBool,
}

impl PeripheralInner {
    fn new(peripheral: Peripheral) -> Arc<Self> {
        Arc::new(PeripheralInner {
            peripheral,
            subs: Mutex::new(HashMap::new()),
            invoke_guard: Mutex::new(()),
            notify_task: Mutex::new(None),
            released: AtomicBool::new(false),
        })
    }

    fn handle_ptr(self: &Arc<Self>) -> *mut c_void {
        Arc::as_ptr(self) as *mut c_void
    }

    fn find_characteristic(&self, service: &Uuid, characteristic: &Uuid) -> Option<Characteristic> {
        self.peripheral
            .characteristics()
            .into_iter()
            .find(|c| c.uuid == *characteristic && c.service_uuid == *service)
    }

    fn wait_for_running_callbacks(&self) {
        if !on_dispatcher_thread() {
            drop(lock(&self.invoke_guard));
        }
    }
}

unsafe fn peripheral_ref(handle: *mut c_void) -> Option<Arc<PeripheralInner>> {
    if handle.is_null() {
        return None;
    }
    let ptr = handle as *const PeripheralInner;
    Arc::increment_strong_count(ptr);
    Some(Arc::from_raw(ptr))
}

fn ensure_notification_task(inner: &Arc<PeripheralInner>) -> bool {
    let mut task = lock(&inner.notify_task);
    if task.is_some() {
        return true;
    }
    let p = inner.peripheral.clone();
    let mut stream = match block_on_timeout("Peripheral::notifications", OP_TIMEOUT, p.notifications())
    {
        Some(s) => s,
        None => return false,
    };
    let weak = Arc::downgrade(inner);
    *task = Some(rt().spawn(async move {
        while let Some(n) = stream.next().await {
            let inner = match weak.upgrade() {
                Some(i) => i,
                None => break,
            };
            dispatch(Box::new(move || {
                if inner.released.load(Ordering::SeqCst) {
                    return;
                }
                let _g = lock(&inner.invoke_guard);
                let sub = {
                    let subs = lock(&inner.subs);
                    subs.get(&(n.service_uuid, n.uuid)).copied().or_else(|| {
                        // Some backends do not fill service_uuid reliably; fall back to the
                        // characteristic UUID alone.
                        subs.iter().find(|((_, c), _)| *c == n.uuid).map(|(_, s)| *s)
                    })
                };
                if let Some(sub) = sub {
                    (sub.callback)(
                        inner.handle_ptr(),
                        uuid_to_c(&sub.service),
                        uuid_to_c(&n.uuid),
                        n.value.as_ptr(),
                        n.value.len(),
                        sub.userdata.0,
                    );
                }
            }));
        }
    }));
    true
}

fn subscribe(
    handle: *mut c_void,
    service: &BfBleUuid,
    characteristic: &BfBleUuid,
    callback: Option<OnNotify>,
    userdata: *mut c_void,
) -> BfBleErr {
    let inner = match unsafe { peripheral_ref(handle) } {
        Some(i) => i,
        None => return BfBleErr::Failure,
    };
    let (callback, service, characteristic) =
        match (callback, uuid_from_c(service), uuid_from_c(characteristic)) {
            (Some(cb), Some(s), Some(c)) => (cb, s, c),
            _ => return BfBleErr::Failure,
        };
    let ch = match inner.find_characteristic(&service, &characteristic) {
        Some(c) => c,
        None => {
            log_debug!("characteristic {} / {} not found", service, characteristic);
            return BfBleErr::Failure;
        }
    };
    if !ensure_notification_task(&inner) {
        return BfBleErr::Failure;
    }
    lock(&inner.subs).insert(
        (service, characteristic),
        Subscription { service, callback, userdata: SendPtr(userdata) },
    );
    let p = inner.peripheral.clone();
    if block_on_timeout("Peripheral::subscribe", OP_TIMEOUT, p.subscribe(&ch)).is_none() {
        lock(&inner.subs).remove(&(service, characteristic));
        return BfBleErr::Failure;
    }
    BfBleErr::Success
}

fn write(
    handle: *mut c_void,
    service: &BfBleUuid,
    characteristic: &BfBleUuid,
    data: *const u8,
    len: usize,
    kind: WriteType,
) -> BfBleErr {
    let inner = match unsafe { peripheral_ref(handle) } {
        Some(i) => i,
        None => return BfBleErr::Failure,
    };
    if data.is_null() && len > 0 {
        return BfBleErr::Failure;
    }
    let ch = match (uuid_from_c(service), uuid_from_c(characteristic)) {
        (Some(s), Some(c)) => inner.find_characteristic(&s, &c),
        _ => None,
    };
    let ch = match ch {
        Some(c) => c,
        None => return BfBleErr::Failure,
    };
    let buf: Vec<u8> =
        if len == 0 { Vec::new() } else { unsafe { std::slice::from_raw_parts(data, len) }.to_vec() };
    let p = inner.peripheral.clone();
    err(block_on_timeout("Peripheral::write", OP_TIMEOUT, async move { p.write(&ch, &buf, kind).await })
        .is_some())
}

fn display_address(p: &Peripheral) -> String {
    let addr = p.address();
    if addr == BDAddr::default() {
        // CoreBluetooth hides MAC addresses; the OS identifier is the stable handle there.
        p.id().to_string()
    } else {
        addr.to_string()
    }
}

// ---------------------------------------------------------------------------------------------
// Exported C ABI
// ---------------------------------------------------------------------------------------------

#[no_mangle]
pub extern "C" fn bf_ble_get_api_version() -> c_int {
    BF_BLE_API_VERSION
}

#[no_mangle]
pub extern "C" fn bf_ble_get_backend_name() -> *const c_char {
    static NAME: &CStr = c"btleplug";
    NAME.as_ptr()
}

#[no_mangle]
pub extern "C" fn bf_ble_free(handle: *mut c_void) {
    if !handle.is_null() {
        unsafe { libc::free(handle) };
    }
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_get_count() -> usize {
    ffi(0, || adapters().len())
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_is_bluetooth_enabled() -> bool {
    ffi(false, || {
        adapters().iter().any(|a| {
            matches!(
                block_on_timeout("Central::adapter_state", OP_TIMEOUT, a.adapter_state()),
                Some(CentralState::PoweredOn)
            )
        })
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_get_handle(index: usize) -> *mut c_void {
    ffi(std::ptr::null_mut(), || match adapters().into_iter().nth(index) {
        Some(adapter) => {
            let inner = Arc::new(AdapterInner {
                adapter,
                callbacks: Mutex::new(ScanCallbacks::default()),
                invoke_guard: Mutex::new(()),
                scan_task: Mutex::new(None),
                scanning: AtomicBool::new(false),
                scan_generation: AtomicU64::new(0),
                released: AtomicBool::new(false),
            });
            Arc::into_raw(inner) as *mut c_void
        }
        None => std::ptr::null_mut(),
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_release_handle(handle: *mut c_void) {
    if handle.is_null() {
        return;
    }
    ffi((), || {
        let inner = unsafe { Arc::from_raw(handle as *const AdapterInner) };
        scan_stop(&inner);
        inner.released.store(true, Ordering::SeqCst);
        *lock(&inner.callbacks) = ScanCallbacks::default();
        if !on_dispatcher_thread() {
            drop(lock(&inner.invoke_guard));
        }
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_scan_for(handle: *mut c_void, timeout_ms: c_int) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        let inner = match unsafe { adapter_ref(handle) } {
            Some(i) => i,
            None => return BfBleErr::Failure,
        };
        if !scan_start(&inner) {
            return BfBleErr::Failure;
        }
        thread::sleep(Duration::from_millis(timeout_ms.max(0) as u64));
        err(scan_stop(&inner))
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_scan_start(handle: *mut c_void) -> BfBleErr {
    ffi(BfBleErr::Failure, || match unsafe { adapter_ref(handle) } {
        Some(inner) => err(scan_start(&inner)),
        None => BfBleErr::Failure,
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_scan_stop(handle: *mut c_void) -> BfBleErr {
    ffi(BfBleErr::Failure, || match unsafe { adapter_ref(handle) } {
        Some(inner) => err(scan_stop(&inner)),
        None => BfBleErr::Failure,
    })
}

fn set_scan_callback(handle: *mut c_void, f: impl FnOnce(&mut ScanCallbacks)) -> BfBleErr {
    match unsafe { adapter_ref(handle) } {
        Some(inner) => {
            f(&mut lock(&inner.callbacks));
            BfBleErr::Success
        }
        None => BfBleErr::Failure,
    }
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_set_callback_on_scan_start(
    handle: *mut c_void,
    callback: Option<OnScanEvent>,
    userdata: *mut c_void,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        set_scan_callback(handle, |c| c.on_start = callback.map(|f| (f, SendPtr(userdata))))
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_set_callback_on_scan_stop(
    handle: *mut c_void,
    callback: Option<OnScanEvent>,
    userdata: *mut c_void,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        set_scan_callback(handle, |c| c.on_stop = callback.map(|f| (f, SendPtr(userdata))))
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_set_callback_on_scan_updated(
    handle: *mut c_void,
    callback: Option<OnScanPeripheral>,
    userdata: *mut c_void,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        set_scan_callback(handle, |c| c.on_updated = callback.map(|f| (f, SendPtr(userdata))))
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_adapter_set_callback_on_scan_found(
    handle: *mut c_void,
    callback: Option<OnScanPeripheral>,
    userdata: *mut c_void,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        set_scan_callback(handle, |c| c.on_found = callback.map(|f| (f, SendPtr(userdata))))
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_address(handle: *mut c_void) -> *mut c_char {
    ffi(std::ptr::null_mut(), || match unsafe { peripheral_ref(handle) } {
        Some(inner) => malloc_string(&display_address(&inner.peripheral)),
        None => std::ptr::null_mut(),
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_identifier(handle: *mut c_void) -> *mut c_char {
    ffi(std::ptr::null_mut(), || match unsafe { peripheral_ref(handle) } {
        Some(inner) => malloc_string(&rt().block_on(peripheral_name(&inner.peripheral))),
        None => std::ptr::null_mut(),
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_release_handle(handle: *mut c_void) {
    if handle.is_null() {
        return;
    }
    ffi((), || {
        let inner = unsafe { Arc::from_raw(handle as *const PeripheralInner) };
        inner.released.store(true, Ordering::SeqCst);
        if let Some(task) = lock(&inner.notify_task).take() {
            task.abort();
        }
        lock(&inner.subs).clear();
        inner.wait_for_running_callbacks();
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_connect(handle: *mut c_void) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        let inner = match unsafe { peripheral_ref(handle) } {
            Some(i) => i,
            None => return BfBleErr::Failure,
        };
        let p = inner.peripheral.clone();
        let ok = block_on_timeout("Peripheral::connect", CONNECT_TIMEOUT, async move {
            if !p.is_connected().await.unwrap_or(false) {
                p.connect().await?;
            }
            p.discover_services().await
        })
        .is_some();
        err(ok)
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_disconnect(handle: *mut c_void) -> BfBleErr {
    ffi(BfBleErr::Failure, || match unsafe { peripheral_ref(handle) } {
        Some(inner) => {
            let p = inner.peripheral.clone();
            err(block_on_timeout("Peripheral::disconnect", OP_TIMEOUT, async move {
                p.disconnect().await
            })
            .is_some())
        }
        None => BfBleErr::Failure,
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_is_connected(
    handle: *mut c_void,
    connected: *mut bool,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        if connected.is_null() {
            return BfBleErr::Failure;
        }
        match unsafe { peripheral_ref(handle) } {
            Some(inner) => {
                let p = inner.peripheral.clone();
                match block_on_timeout("Peripheral::is_connected", OP_TIMEOUT, async move {
                    p.is_connected().await
                }) {
                    Some(v) => {
                        unsafe { *connected = v };
                        BfBleErr::Success
                    }
                    None => BfBleErr::Failure,
                }
            }
            None => BfBleErr::Failure,
        }
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_services_count(handle: *mut c_void) -> usize {
    ffi(0, || match unsafe { peripheral_ref(handle) } {
        Some(inner) => inner.peripheral.services().len(),
        None => 0,
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_services_get(
    handle: *mut c_void,
    index: usize,
    service: *mut BfBleService,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        if service.is_null() {
            return BfBleErr::Failure;
        }
        let inner = match unsafe { peripheral_ref(handle) } {
            Some(i) => i,
            None => return BfBleErr::Failure,
        };
        let svc = match inner.peripheral.services().into_iter().nth(index) {
            Some(s) => s,
            None => return BfBleErr::Failure,
        };
        let service_data = {
            let p = inner.peripheral.clone();
            rt().block_on(async move { p.properties().await })
                .ok()
                .flatten()
                .and_then(|props| props.service_data.get(&svc.uuid).cloned())
                .unwrap_or_default()
        };
        let out = unsafe { &mut *service };
        // zero the whole struct first so unused slots are deterministic
        unsafe { std::ptr::write_bytes(service, 0, 1) };
        out.uuid = uuid_to_c(&svc.uuid);
        out.data_length = copy_adv(&service_data, &mut out.data);
        let mut count = 0;
        for ch in svc.characteristics.iter().take(BF_BLE_CHARACTERISTIC_MAX_COUNT) {
            let dst = &mut out.characteristics[count];
            dst.uuid = uuid_to_c(&ch.uuid);
            dst.can_read = ch.properties.contains(CharPropFlags::READ);
            dst.can_write_request = ch.properties.contains(CharPropFlags::WRITE);
            dst.can_write_command = ch.properties.contains(CharPropFlags::WRITE_WITHOUT_RESPONSE);
            dst.can_notify = ch.properties.contains(CharPropFlags::NOTIFY);
            dst.can_indicate = ch.properties.contains(CharPropFlags::INDICATE);
            let mut dcount = 0;
            for d in ch.descriptors.iter().take(BF_BLE_DESCRIPTOR_MAX_COUNT) {
                dst.descriptors[dcount].uuid = uuid_to_c(&d.uuid);
                dcount += 1;
            }
            dst.descriptor_count = dcount;
            count += 1;
        }
        if svc.characteristics.len() > BF_BLE_CHARACTERISTIC_MAX_COUNT {
            log_debug!(
                "service {} has {} characteristics, only the first {} are reported",
                svc.uuid,
                svc.characteristics.len(),
                BF_BLE_CHARACTERISTIC_MAX_COUNT
            );
        }
        out.characteristic_count = count;
        BfBleErr::Success
    })
}

fn sorted_manufacturer_data(inner: &PeripheralInner) -> Vec<(u16, Vec<u8>)> {
    let p = inner.peripheral.clone();
    let mut v: Vec<(u16, Vec<u8>)> = rt()
        .block_on(async move { p.properties().await })
        .ok()
        .flatten()
        .map(|props| props.manufacturer_data.into_iter().collect())
        .unwrap_or_default();
    v.sort_by_key(|(id, _)| *id);
    v
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_manufacturer_data_count(handle: *mut c_void) -> usize {
    ffi(0, || match unsafe { peripheral_ref(handle) } {
        Some(inner) => sorted_manufacturer_data(&inner).len(),
        None => 0,
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_manufacturer_data_get(
    handle: *mut c_void,
    index: usize,
    manufacturer_data: *mut BfBleManufacturerData,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        if manufacturer_data.is_null() {
            return BfBleErr::Failure;
        }
        let inner = match unsafe { peripheral_ref(handle) } {
            Some(i) => i,
            None => return BfBleErr::Failure,
        };
        match sorted_manufacturer_data(&inner).into_iter().nth(index) {
            Some((id, data)) => {
                let out = unsafe { &mut *manufacturer_data };
                out.manufacturer_id = id;
                out.data = [0; BF_BLE_ADV_DATA_MAX_LEN];
                out.data_length = copy_adv(&data, &mut out.data);
                BfBleErr::Success
            }
            None => BfBleErr::Failure,
        }
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_read(
    handle: *mut c_void,
    service: BfBleUuid,
    characteristic: BfBleUuid,
    data: *mut *mut u8,
    data_length: *mut usize,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        if data.is_null() || data_length.is_null() {
            return BfBleErr::Failure;
        }
        unsafe {
            *data = std::ptr::null_mut();
            *data_length = 0;
        }
        let inner = match unsafe { peripheral_ref(handle) } {
            Some(i) => i,
            None => return BfBleErr::Failure,
        };
        let ch = match (uuid_from_c(&service), uuid_from_c(&characteristic)) {
            (Some(s), Some(c)) => inner.find_characteristic(&s, &c),
            _ => None,
        };
        let ch = match ch {
            Some(c) => c,
            None => return BfBleErr::Failure,
        };
        let p = inner.peripheral.clone();
        match block_on_timeout("Peripheral::read", OP_TIMEOUT, async move { p.read(&ch).await }) {
            Some(bytes) => {
                let buf = malloc_bytes(&bytes, false);
                if buf.is_null() {
                    return BfBleErr::Failure;
                }
                unsafe {
                    *data = buf;
                    *data_length = bytes.len();
                }
                BfBleErr::Success
            }
            None => BfBleErr::Failure,
        }
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_write_request(
    handle: *mut c_void,
    service: BfBleUuid,
    characteristic: BfBleUuid,
    data: *const u8,
    data_length: usize,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        write(handle, &service, &characteristic, data, data_length, WriteType::WithResponse)
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_write_command(
    handle: *mut c_void,
    service: BfBleUuid,
    characteristic: BfBleUuid,
    data: *const u8,
    data_length: usize,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        write(handle, &service, &characteristic, data, data_length, WriteType::WithoutResponse)
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_notify(
    handle: *mut c_void,
    service: BfBleUuid,
    characteristic: BfBleUuid,
    callback: Option<OnNotify>,
    userdata: *mut c_void,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || subscribe(handle, &service, &characteristic, callback, userdata))
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_indicate(
    handle: *mut c_void,
    service: BfBleUuid,
    characteristic: BfBleUuid,
    callback: Option<OnNotify>,
    userdata: *mut c_void,
) -> BfBleErr {
    // btleplug picks notify vs. indicate from the characteristic properties.
    ffi(BfBleErr::Failure, || subscribe(handle, &service, &characteristic, callback, userdata))
}

#[no_mangle]
pub extern "C" fn bf_ble_peripheral_unsubscribe(
    handle: *mut c_void,
    service: BfBleUuid,
    characteristic: BfBleUuid,
) -> BfBleErr {
    ffi(BfBleErr::Failure, || {
        let inner = match unsafe { peripheral_ref(handle) } {
            Some(i) => i,
            None => return BfBleErr::Failure,
        };
        let (s, c) = match (uuid_from_c(&service), uuid_from_c(&characteristic)) {
            (Some(s), Some(c)) => (s, c),
            _ => return BfBleErr::Failure,
        };
        let removed = lock(&inner.subs).remove(&(s, c)).is_some();
        inner.wait_for_running_callbacks();
        if !removed {
            return BfBleErr::Failure;
        }
        let ch = match inner.find_characteristic(&s, &c) {
            Some(ch) => ch,
            None => return BfBleErr::Failure,
        };
        let p = inner.peripheral.clone();
        err(block_on_timeout("Peripheral::unsubscribe", OP_TIMEOUT, async move {
            p.unsubscribe(&ch).await
        })
        .is_some())
    })
}

#[no_mangle]
pub extern "C" fn bf_ble_android_set_jvm(_java_vm: *mut c_void) -> BfBleErr {
    #[cfg(target_os = "android")]
    {
        // TODO(android): attach the JavaVM, obtain a JNIEnv and call btleplug::platform::init.
        // btleplug's droidplug also needs its Java support classes packaged into the AAR.
        log_debug!("Android initialisation is not implemented yet");
        return BfBleErr::Failure;
    }
    #[cfg(not(target_os = "android"))]
    BfBleErr::Success
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn uuid_roundtrip_is_lowercase_hyphenated() {
        let u = Uuid::parse_str("2D30C082-F39F-4CE6-923F-3484EA480596").unwrap();
        let c = uuid_to_c(&u);
        let s = unsafe { CStr::from_ptr(c.value.as_ptr()) }.to_str().unwrap();
        assert_eq!(s, "2d30c082-f39f-4ce6-923f-3484ea480596");
        assert_eq!(uuid_from_c(&c), Some(u));
    }

    #[test]
    fn invalid_uuid_is_rejected() {
        let mut c = BfBleUuid { value: [0; BF_BLE_UUID_STR_LEN] };
        for (i, b) in b"not-a-uuid".iter().enumerate() {
            c.value[i] = *b as c_char;
        }
        assert!(uuid_from_c(&c).is_none());
    }

    #[test]
    fn null_handles_fail_cleanly() {
        let mut connected = false;
        assert_eq!(bf_ble_adapter_scan_start(std::ptr::null_mut()), BfBleErr::Failure);
        assert_eq!(
            bf_ble_peripheral_is_connected(std::ptr::null_mut(), &mut connected),
            BfBleErr::Failure
        );
        assert!(bf_ble_peripheral_address(std::ptr::null_mut()).is_null());
        bf_ble_adapter_release_handle(std::ptr::null_mut());
        bf_ble_peripheral_release_handle(std::ptr::null_mut());
    }

    #[test]
    fn malloc_string_is_nul_terminated_and_freeable() {
        let p = malloc_string("Ganglion-1234");
        let s = unsafe { CStr::from_ptr(p) }.to_str().unwrap().to_owned();
        bf_ble_free(p as *mut c_void);
        assert_eq!(s, "Ganglion-1234");
    }
}
