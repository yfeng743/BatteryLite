#include "providers/ble_sidechannel_provider.hpp"

#include "providers/xinput_provider.hpp"

#include <windows.h>
#include <bluetoothapis.h>
#include <devpropdef.h>
#include <setupapi.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>
#include <robuffer.h>
#include <eventtoken.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace bl::providers {

// 必须置于具名命名空间（外部链接），避免 GCC -O2 -fdevirtualize 误判 COM 虚表无外部实现
namespace winrt_abi {

// ---------------------------------------------------------------------------
// 1. 精简自包含 WinRT BLE COM ABI（规避 MinGW windows.foundation.h IReference<boolean> 重定义缺陷）
//    所有 IID 与虚表槽位均严格校验自 Windows.Devices.winmd 与 Windows SDK ABI
// ---------------------------------------------------------------------------
enum class BleAsyncStatus : int32_t { Started = 0, Completed = 1, Canceled = 2, Error = 3 };
enum class BleCacheMode : int32_t { Cached = 0, Uncached = 1 };
enum class BleGattStatus : int32_t { Success = 0, Unreachable = 1, ProtocolError = 2, AccessDenied = 3 };
enum class BleWriteOption : int32_t { WriteWithResponse = 0, WriteWithoutResponse = 1 };
enum class BleCccdValue : int32_t { None = 0, Notify = 1, Indicate = 2 };
enum class BleScanMode : int32_t { Passive = 0, Active = 1 };

constexpr GUID kIidUnknown             = {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID kIidAgileObject         = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};
constexpr GUID kIidClosable            = {0x30d5a829, 0x7fa4, 0x4026, {0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e}};
constexpr GUID kIidAsyncInfo           = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID kIidBuffer              = {0x905a0fe0, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
constexpr GUID kIidBufferByteAccess    = {0x905a0fef, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
constexpr GUID kIidBufferFactory       = {0x71af914d, 0xc10f, 0x484b, {0xbc, 0x50, 0x14, 0xbc, 0x62, 0x3b, 0x3a, 0x27}};
constexpr GUID kIidBleDeviceStatics    = {0xc8cf1a19, 0xf0b6, 0x4bf0, {0x86, 0x89, 0x41, 0x30, 0x3d, 0xe2, 0xd9, 0xf4}};
constexpr GUID kIidBleDevice3          = {0xaee9e493, 0x44ac, 0x40dc, {0xaf, 0x33, 0xb2, 0xc1, 0x3c, 0x01, 0xca, 0x46}};
constexpr GUID kIidGattService3        = {0xb293a950, 0x0c53, 0x437c, {0xa9, 0xb3, 0x5c, 0x32, 0x10, 0xc6, 0xe5, 0x69}};
constexpr GUID kIidAdvWatcher          = {0xa6ac336f, 0xf3d3, 0x4297, {0x8d, 0x6c, 0xc8, 0x1e, 0xa6, 0x62, 0x3f, 0x40}};

// Completed / Event handler IIDs
constexpr GUID kIidOpDoneBleDev        = {0x9156b79f, 0xc54a, 0x5277, {0x8f, 0x8b, 0xd2, 0xcc, 0x43, 0xc7, 0xe0, 0x04}};
constexpr GUID kIidOpDoneGattSvcs      = {0x74ab0892, 0xa631, 0x5d6c, {0xb1, 0xb4, 0xbd, 0x2e, 0x1a, 0x74, 0x1a, 0x9b}};
constexpr GUID kIidOpDoneGattChars     = {0xd6a15475, 0x1e72, 0x5c56, {0x98, 0xe8, 0x88, 0xf4, 0xbc, 0x3e, 0x03, 0x13}};
constexpr GUID kIidOpDoneGattRead      = {0xd8992aa0, 0xeac2, 0x55b7, {0x92, 0xc5, 0x89, 0x48, 0x86, 0xbe, 0xb0, 0xca}};
constexpr GUID kIidOpDoneGattStatus    = {0x2154117a, 0x978d, 0x59db, {0x99, 0xcf, 0x6b, 0x69, 0x0c, 0xb3, 0x38, 0x9b}};
constexpr GUID kIidEvtGattValChanged   = {0xc1f420f6, 0x6292, 0x5760, {0xa2, 0xc9, 0x9d, 0xdf, 0x98, 0x68, 0x3c, 0xfc}};
constexpr GUID kIidEvtAdvReceived      = {0x90eb4eca, 0xd465, 0x5ea0, {0xa6, 0x1c, 0x03, 0x3c, 0x8c, 0x5e, 0xce, 0xf2}};

struct IClosableAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

struct IAsyncInfoAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(BleAsyncStatus* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT* errorCode) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

template <typename TResult>
struct IAsyncOpAbi;

template <typename TResult>
struct IAsyncDoneAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(IAsyncOpAbi<TResult>* op, BleAsyncStatus status) = 0;
};

template <typename TResult>
struct IAsyncOpAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IAsyncDoneAbi<TResult>* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IAsyncDoneAbi<TResult>** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(TResult* results) = 0;
};

template <typename TSender, typename TArgs>
struct ITypedEvtAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(TSender* sender, TArgs* args) = 0;
};

template <typename TItem>
struct IVectorViewAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, TItem* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE IndexOf(TItem element, UINT32* index, boolean* found) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMany(UINT32 start, UINT32 cap, TItem* items, UINT32* actual) = 0;
};

struct IBufferAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Capacity(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Length(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Length(UINT32 value) = 0;
};

struct IBufferFactoryAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(UINT32 capacity, IBufferAbi** value) = 0;
};

struct IGattValueChangedEventArgsAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_CharacteristicValue(IBufferAbi** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Timestamp(INT64* value) = 0;
};

struct IGattReadResultAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Status(BleGattStatus* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Value(IBufferAbi** value) = 0;
};

struct IGattCharacteristicAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetDescriptors(GUID uuid, IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CharacteristicProperties(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ProtectionLevel(INT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ProtectionLevel(INT32 value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_UserDescription(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Uuid(GUID* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AttributeHandle(UINT16* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PresentationFormats(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReadValueAsync(IAsyncOpAbi<IGattReadResultAbi*>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReadValueWithCacheModeAsync(BleCacheMode mode, IAsyncOpAbi<IGattReadResultAbi*>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE WriteValueAsync(IBufferAbi* value, IAsyncOpAbi<BleGattStatus>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE WriteValueWithOptionAsync(IBufferAbi* value, BleWriteOption opt, IAsyncOpAbi<BleGattStatus>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReadClientCharacteristicConfigurationDescriptorAsync(IInspectable** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE WriteClientCharacteristicConfigurationDescriptorAsync(BleCccdValue val, IAsyncOpAbi<BleGattStatus>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ValueChanged(ITypedEvtAbi<IGattCharacteristicAbi, IGattValueChangedEventArgsAbi>* handler, EventRegistrationToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ValueChanged(EventRegistrationToken token) = 0;
};

struct IGattCharacteristicsResultAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Status(BleGattStatus* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ProtocolError(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Characteristics(IVectorViewAbi<IGattCharacteristicAbi*>** value) = 0;
};

struct IGattDeviceServiceAbi : public IInspectable {};

struct IGattDeviceServicesResultAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Status(BleGattStatus* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ProtocolError(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Services(IVectorViewAbi<IGattDeviceServiceAbi*>** value) = 0;
};

struct IGattDeviceService3Abi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DeviceAccessInformation(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Session(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_SharingMode(INT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(IInspectable** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE OpenAsync(INT32 mode, IInspectable** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCharacteristicsAsync(IAsyncOpAbi<IGattCharacteristicsResultAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCharacteristicsWithCacheModeAsync(BleCacheMode mode, IAsyncOpAbi<IGattCharacteristicsResultAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCharacteristicsForUuidAsync(GUID uuid, IAsyncOpAbi<IGattCharacteristicsResultAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCharacteristicsForUuidWithCacheModeAsync(GUID uuid, BleCacheMode mode, IAsyncOpAbi<IGattCharacteristicsResultAbi*>** async) = 0;
};

struct IBluetoothLEDeviceAbi : public IInspectable {};

struct IBluetoothLEDeviceStaticsAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE FromIdAsync(HSTRING id, IAsyncOpAbi<IBluetoothLEDeviceAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE FromBluetoothAddressAsync(UINT64 addr, IAsyncOpAbi<IBluetoothLEDeviceAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceSelector(HSTRING* result) = 0;
};

struct IBluetoothLEDevice3Abi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DeviceAccessInformation(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(IInspectable** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesAsync(IAsyncOpAbi<IGattDeviceServicesResultAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesWithCacheModeAsync(BleCacheMode mode, IAsyncOpAbi<IGattDeviceServicesResultAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesForUuidAsync(GUID uuid, IAsyncOpAbi<IGattDeviceServicesResultAbi*>** async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesForUuidWithCacheModeAsync(GUID uuid, BleCacheMode mode, IAsyncOpAbi<IGattDeviceServicesResultAbi*>** async) = 0;
};

struct IBluetoothLEManufacturerDataAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_CompanyId(UINT16* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_CompanyId(UINT16 value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Data(IBufferAbi** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Data(IBufferAbi* value) = 0;
};

struct IBluetoothLEAdvertisementDataSectionAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DataType(BYTE* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_DataType(BYTE value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Data(IBufferAbi** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Data(IBufferAbi* value) = 0;
};

struct IBluetoothLEAdvertisementAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Flags(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Flags(IInspectable* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_LocalName(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_LocalName(HSTRING value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ServiceUuids(IVectorViewAbi<GUID>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ManufacturerData(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DataSections(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetManufacturerDataByCompanyId(
        UINT16 id, IVectorViewAbi<IBluetoothLEManufacturerDataAbi*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSectionsByType(
        BYTE type, IVectorViewAbi<IBluetoothLEAdvertisementDataSectionAbi*>** value) = 0;
};

struct IBluetoothLEAdvReceivedArgsAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_RawSignalStrengthInDBm(INT16* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_BluetoothAddress(UINT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AdvertisementType(INT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Timestamp(INT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Advertisement(IBluetoothLEAdvertisementAbi** value) = 0;
};

struct IBluetoothLEAdvWatcherAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MinSamplingInterval(INT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MaxSamplingInterval(INT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MinOutOfRangeTimeout(INT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MaxOutOfRangeTimeout(INT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(INT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ScanningMode(BleScanMode* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ScanningMode(BleScanMode value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_SignalStrengthFilter(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_SignalStrengthFilter(IInspectable* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AdvertisementFilter(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AdvertisementFilter(IInspectable* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Start() = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop() = 0;
    virtual HRESULT STDMETHODCALLTYPE add_Received(ITypedEvtAbi<IBluetoothLEAdvWatcherAbi, IBluetoothLEAdvReceivedArgsAbi>* handler, EventRegistrationToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_Received(EventRegistrationToken token) = 0;
};

} // namespace winrt_abi

namespace {

using namespace winrt_abi;

// ---------------------------------------------------------------------------
// 2. 延迟加载 combase.dll（避免未配置 BLE 侧信道时加载 WinRT 运行时）
// ---------------------------------------------------------------------------
using FnRoInitialize = HRESULT(WINAPI*)(RO_INIT_TYPE);
using FnRoGetActivationFactory = HRESULT(WINAPI*)(HSTRING, REFIID, void**);
using FnRoActivateInstance = HRESULT(WINAPI*)(HSTRING, IInspectable**);
using FnWindowsCreateStringReference = HRESULT(WINAPI*)(PCWSTR, UINT32, HSTRING_HEADER*, HSTRING*);
using FnWindowsGetStringRawBuffer = PCWSTR(WINAPI*)(HSTRING, UINT32*);
using FnWindowsDeleteString = HRESULT(WINAPI*)(HSTRING);

struct WinRtApi {
    HMODULE combase = nullptr;
    FnRoInitialize ro_init = nullptr;
    FnRoGetActivationFactory get_factory = nullptr;
    FnRoActivateInstance activate_instance = nullptr;
    FnWindowsCreateStringReference create_str_ref = nullptr;
    FnWindowsGetStringRawBuffer get_str_buf = nullptr;
    FnWindowsDeleteString delete_str = nullptr;
    bool loaded = false;
    bool ready = false;
};

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

const WinRtApi& winrt_api() {
    static WinRtApi api;
    static WinMutex init_mtx;
    WinLockGuard lk(init_mtx);
    if (!api.loaded) {
        api.loaded = true;
        api.combase = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (api.combase) {
            api.ro_init = reinterpret_cast<FnRoInitialize>(
                reinterpret_cast<void*>(GetProcAddress(api.combase, "RoInitialize")));
            api.get_factory = reinterpret_cast<FnRoGetActivationFactory>(
                reinterpret_cast<void*>(GetProcAddress(api.combase, "RoGetActivationFactory")));
            api.activate_instance = reinterpret_cast<FnRoActivateInstance>(
                reinterpret_cast<void*>(GetProcAddress(api.combase, "RoActivateInstance")));
            api.create_str_ref = reinterpret_cast<FnWindowsCreateStringReference>(
                reinterpret_cast<void*>(GetProcAddress(api.combase, "WindowsCreateStringReference")));
            api.get_str_buf = reinterpret_cast<FnWindowsGetStringRawBuffer>(
                reinterpret_cast<void*>(GetProcAddress(api.combase, "WindowsGetStringRawBuffer")));
            api.delete_str = reinterpret_cast<FnWindowsDeleteString>(
                reinterpret_cast<void*>(GetProcAddress(api.combase, "WindowsDeleteString")));
            api.ready = (api.ro_init && api.get_factory && api.activate_instance &&
                         api.create_str_ref && api.get_str_buf && api.delete_str);
        }
    }
    return api;
}

bool ensure_winrt_thread() {
    const auto& api = winrt_api();
    if (!api.ready) return false;
    thread_local bool initialized = false;
    if (!initialized) {
        HRESULT hr = api.ro_init(RO_INIT_MULTITHREADED);
        if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
            initialized = true;
        }
    }
    return initialized;
}

class HStringRef {
public:
    explicit HStringRef(const wchar_t* s) {
        if (s && winrt_api().ready) {
            winrt_api().create_str_ref(s, static_cast<UINT32>(wcslen(s)), &hdr_, &hs_);
        }
    }
    HSTRING get() const { return hs_; }
private:
    HSTRING_HEADER hdr_{};
    HSTRING hs_ = nullptr;
};

#ifdef BL_BUILD_SETUP
std::string hstring_to_utf8(HSTRING hs) {
    if (!hs || !winrt_api().ready) return {};
    UINT32 len = 0;
    PCWSTR raw = winrt_api().get_str_buf(hs, &len);
    if (!raw || len == 0) return {};
    return wide_to_utf8(std::wstring(raw, len));
}
#endif

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    explicit ComPtr(T* p) : ptr_(p) {}
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& o) noexcept : ptr_(o.ptr_) { o.ptr_ = nullptr; }
    ComPtr& operator=(ComPtr&& o) noexcept {
        if (this != &o) { reset(); ptr_ = o.ptr_; o.ptr_ = nullptr; }
        return *this;
    }
    void reset() {
        if (ptr_) { ptr_->Release(); ptr_ = nullptr; }
    }
    T* get() const { return ptr_; }
    T** put() { reset(); return &ptr_; }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }
private:
    T* ptr_ = nullptr;
};

template <typename T>
bool qi_com(IUnknown* src, REFIID iid, ComPtr<T>& out) {
    out.reset();
    if (!src) return false;
    void* raw = nullptr;
    if (FAILED(src->QueryInterface(iid, &raw)) || !raw) return false;
    out = ComPtr<T>(static_cast<T*>(raw));
    return true;
}

template <typename T>
bool get_factory_com(HSTRING cls, REFIID iid, ComPtr<T>& out) {
    out.reset();
    void* raw = nullptr;
    if (FAILED(winrt_api().get_factory(cls, iid, &raw)) || !raw) return false;
    out = ComPtr<T>(static_cast<T*>(raw));
    return true;
}

void close_winrt_object(IUnknown* obj) {
    ComPtr<IClosableAbi> closable;
    if (qi_com(obj, kIidClosable, closable)) {
        closable->Close();
    }
}

// ---------------------------------------------------------------------------
// 3. 通用异步操作等待器（实现 IAgileObject，确保后台工作线程无消息循环不死锁）
// ---------------------------------------------------------------------------
template <typename TResult>
class AsyncWaitHandler final : public IAsyncDoneAbi<TResult> {
public:
    explicit AsyncWaitHandler(GUID expected_iid)
        : expected_iid_(expected_iid), evt_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~AsyncWaitHandler() { if (evt_) CloseHandle(evt_); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, kIidUnknown) ||
            IsEqualIID(riid, expected_iid_) ||
            IsEqualIID(riid, kIidAgileObject)) {
            *ppv = static_cast<IAsyncDoneAbi<TResult>*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(IAsyncOpAbi<TResult>*, BleAsyncStatus status) override {
        status_.store(status);
        if (evt_) SetEvent(evt_);
        return S_OK;
    }

    bool wait(DWORD timeout_ms) const {
        if (!evt_) return false;
        return WaitForSingleObject(evt_, timeout_ms) == WAIT_OBJECT_0;
    }
    BleAsyncStatus status() const { return status_.load(); }

private:
    GUID expected_iid_;
    std::atomic<ULONG> ref_{1};
    HANDLE evt_ = nullptr;
    std::atomic<BleAsyncStatus> status_{BleAsyncStatus::Started};
};

template <typename TInterface>
bool await_async_ptr(IAsyncOpAbi<TInterface*>* op, const GUID& handler_iid,
                     DWORD timeout_ms, ComPtr<TInterface>& out) {
    if (!op) return false;
    ComPtr<AsyncWaitHandler<TInterface*>> handler(new AsyncWaitHandler<TInterface*>(handler_iid));
    if (FAILED(op->put_Completed(handler.get()))) return false;
    if (!handler->wait(timeout_ms)) {
        ComPtr<IAsyncInfoAbi> info;
        if (qi_com(op, kIidAsyncInfo, info)) {
            info->Cancel();
        }
        return false;
    }
    if (handler->status() != BleAsyncStatus::Completed) return false;
    return SUCCEEDED(op->GetResults(out.put())) && static_cast<bool>(out);
}

template <typename TVal>
bool await_async_val(IAsyncOpAbi<TVal>* op, const GUID& handler_iid,
                     DWORD timeout_ms, TVal& out) {
    if (!op) return false;
    ComPtr<AsyncWaitHandler<TVal>> handler(new AsyncWaitHandler<TVal>(handler_iid));
    if (FAILED(op->put_Completed(handler.get()))) return false;
    if (!handler->wait(timeout_ms)) {
        ComPtr<IAsyncInfoAbi> info;
        if (qi_com(op, kIidAsyncInfo, info)) {
            info->Cancel();
        }
        return false;
    }
    if (handler->status() != BleAsyncStatus::Completed) return false;
    return SUCCEEDED(op->GetResults(&out));
}

// ---------------------------------------------------------------------------
// 4. IBuffer 字节读写辅助
// ---------------------------------------------------------------------------
bool read_ibuffer_bytes(IBufferAbi* buf, std::vector<uint8_t>& out) {
    out.clear();
    if (!buf) return false;
    UINT32 len = 0;
    if (FAILED(buf->get_Length(&len)) || len == 0) return false;
    ComPtr<Windows::Storage::Streams::IBufferByteAccess> access;
    if (!qi_com(buf, kIidBufferByteAccess, access)) {
        return false;
    }
    byte* raw = nullptr;
    if (FAILED(access->Buffer(&raw)) || !raw) return false;
    out.assign(raw, raw + len);
    return true;
}

bool make_ibuffer_from_bytes(const std::vector<uint8_t>& data, ComPtr<IBufferAbi>& out) {
    if (data.empty()) return false;
    HStringRef cls(L"Windows.Storage.Streams.Buffer");
    ComPtr<IBufferFactoryAbi> factory;
    if (!get_factory_com(cls.get(), kIidBufferFactory, factory)) {
        return false;
    }
    if (FAILED(factory->Create(static_cast<UINT32>(data.size()), out.put())) || !out) {
        return false;
    }
    if (FAILED(out->put_Length(static_cast<UINT32>(data.size())))) return false;

    ComPtr<Windows::Storage::Streams::IBufferByteAccess> access;
    if (!qi_com(out.get(), kIidBufferByteAccess, access)) {
        return false;
    }
    byte* raw = nullptr;
    if (FAILED(access->Buffer(&raw)) || !raw) return false;
    std::memcpy(raw, data.data(), data.size());
    return true;
}

// ---------------------------------------------------------------------------
// 5. 协议 UUID 常量与编解码（KRLY/QMacro + KeyLinker + 标准 0x180F/0x1800）
// ---------------------------------------------------------------------------
constexpr GUID make_sig_uuid(uint16_t short_id) {
    return GUID{static_cast<unsigned long>(short_id), 0x0000, 0x1000,
                {0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb}};
}

constexpr GUID kUuidGapService      = make_sig_uuid(0x1800);
constexpr GUID kUuidGapDeviceName   = make_sig_uuid(0x2A00);
constexpr GUID kUuidGapAppearance   = make_sig_uuid(0x2A01);
constexpr GUID kUuidHidService      = make_sig_uuid(0x1812);
constexpr GUID kUuidBattService     = make_sig_uuid(0x180F);
constexpr GUID kUuidBattLevelChar   = make_sig_uuid(0x2A19);

// KRLY / QMacro (EasySMX X5 Pro / X10 / GameMacro3)
constexpr GUID kUuidKrlyService     = make_sig_uuid(0xFF00);
constexpr GUID kUuidKrlyWrite       = make_sig_uuid(0xFF01);
constexpr GUID kUuidKrlyNotify      = make_sig_uuid(0xFF02);

// KeyLinker (EasySMX X20 / X05 / X15 / Xpert2 / Machenike / NYXI 等)
constexpr GUID kUuidKeyLinkerSvc    = {0xd7f010e0, 0x660d, 0x46e9, {0x96, 0xc3, 0x19, 0xc4, 0x14, 0x8b, 0xda, 0xb5}};
constexpr GUID kUuidKeyLinkerWrite  = {0xd7f010e1, 0x660d, 0x46e9, {0x96, 0xc3, 0x19, 0xc4, 0x14, 0x8b, 0xda, 0xb5}};
constexpr GUID kUuidKeyLinkerNotify = {0xd7f010e2, 0x660d, 0x46e9, {0x96, 0xc3, 0x19, 0xc4, 0x14, 0x8b, 0xda, 0xb5}};

#ifdef BL_BUILD_SETUP
std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
#endif

uint8_t kl_crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            if (crc & 1) crc = static_cast<uint8_t>((crc >> 1) ^ 0xEB);
            else crc >>= 1;
        }
    }
    return crc;
}

constexpr uint8_t kKlSendKey[15] = {
    51, 99, 157, 121, 242, 219, 162, 26, 170, 33, 139, 232, 116, 211, 88};
constexpr uint8_t kKlSerialKey[40] = {
    161, 82, 213, 163, 245, 137, 246, 143, 240, 157, 72, 147, 234, 52, 49, 186, 195, 77, 198, 235,
    73, 96, 216, 163, 218, 42, 83, 141, 244, 97, 24, 191, 174, 215, 111, 81, 228, 160, 217, 146};

std::vector<uint8_t> kl_build_packet(uint8_t opcode, const std::vector<uint8_t>& payload,
                                     uint8_t serial, uint8_t len_field, uint8_t nonce) {
    std::vector<uint8_t> plain;
    plain.reserve(5 + payload.size());
    plain.push_back(opcode);
    plain.push_back(len_field);
    plain.push_back(serial);
    plain.push_back(nonce);
    plain.insert(plain.end(), payload.begin(), payload.end());
    plain.push_back(kl_crc8(plain.data(), plain.size()));

    std::vector<uint8_t> out(plain.size(), 0);
    uint8_t b2 = plain[2];
    uint8_t b3 = plain[3];
    uint8_t sum = static_cast<uint8_t>(b2 + b3);

    out[0] = static_cast<uint8_t>(plain[0] ^ static_cast<uint8_t>(sum - 154));
    out[1] = static_cast<uint8_t>(plain[1] ^ static_cast<uint8_t>(sum + 155));
    out[2] = static_cast<uint8_t>(static_cast<uint8_t>(b2 - 173) ^ b3);
    out[3] = static_cast<uint8_t>(static_cast<uint8_t>(b3 + 191) ^ 219);
    for (size_t i = 4; i + 1 < plain.size(); ++i) {
        out[i] = static_cast<uint8_t>(plain[i] ^ static_cast<uint8_t>(sum - kKlSendKey[i - 4]));
    }
    out.back() = plain.back();

    size_t off = static_cast<size_t>(out[3] & 2) * 10;
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] ^= kKlSerialKey[off + i];
    }
    return out;
}

bool kl_unscramble_and_parse(const std::vector<uint8_t>& raw,
                             uint8_t& out_opcode, uint8_t& out_serial,
                             std::vector<uint8_t>& out_payload) {
    if (raw.size() < 5 || raw.size() > 20) return false;
    size_t off = (((raw[3] ^ kKlSerialKey[3]) & 2) != 0) ? 20 : 0;
    std::vector<uint8_t> d(raw.size(), 0);
    for (size_t i = 0; i < raw.size(); ++i) d[i] = static_cast<uint8_t>(raw[i] ^ kKlSerialKey[off + i]);

    uint8_t b3 = static_cast<uint8_t>((d[3] ^ 219) - 191);
    d[3] = b3;
    uint8_t b2 = static_cast<uint8_t>((d[2] ^ b3) + 173);
    d[2] = b2;
    uint8_t sum = static_cast<uint8_t>(b2 + b3);
    d[1] ^= static_cast<uint8_t>(sum + 155);
    d[0] ^= static_cast<uint8_t>(sum - 154);
    for (size_t i = 4; i + 1 < d.size(); ++i) {
        d[i] ^= static_cast<uint8_t>(sum - kKlSendKey[i - 4]);
    }

    uint8_t declared_len = static_cast<uint8_t>(d[1] & 0x1F);
    if (declared_len != d.size()) return false;
    if (kl_crc8(d.data(), d.size() - 1) != d.back()) return false;

    out_opcode = d[0];
    out_serial = d[2];
    out_payload.assign(d.begin() + 4, d.end() - 1);
    return true;
}

// ---------------------------------------------------------------------------
// 6. GATT Notification 回调捕获器（实现 IAgileObject）
// ---------------------------------------------------------------------------
class GattNotifyCollector final
    : public ITypedEvtAbi<IGattCharacteristicAbi, IGattValueChangedEventArgsAbi> {
public:
    GattNotifyCollector() : evt_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
    ~GattNotifyCollector() { if (evt_) CloseHandle(evt_); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, kIidUnknown) ||
            IsEqualIID(riid, kIidEvtGattValChanged) ||
            IsEqualIID(riid, kIidAgileObject)) {
            *ppv = static_cast<ITypedEvtAbi<IGattCharacteristicAbi, IGattValueChangedEventArgsAbi>*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(IGattCharacteristicAbi*, IGattValueChangedEventArgsAbi* args) override {
        if (!args) return S_OK;
        ComPtr<IBufferAbi> buf;
        if (SUCCEEDED(args->get_CharacteristicValue(buf.put())) && buf) {
            std::vector<uint8_t> bytes;
            if (read_ibuffer_bytes(buf.get(), bytes)) {
                {
                    WinLockGuard lk(mtx_);
                    packets_.push_back(std::move(bytes));
                }
                if (evt_) SetEvent(evt_);
            }
        }
        return S_OK;
    }

    bool pop_packet(std::vector<uint8_t>& out, DWORD timeout_ms) {
        {
            WinLockGuard lk(mtx_);
            if (!packets_.empty()) {
                out = std::move(packets_.front());
                packets_.erase(packets_.begin());
                return true;
            }
        }
        if (!evt_) return false;
        if (WaitForSingleObject(evt_, timeout_ms) != WAIT_OBJECT_0) return false;
        WinLockGuard lk(mtx_);
        if (packets_.empty()) return false;
        out = std::move(packets_.front());
        packets_.erase(packets_.begin());
        return true;
    }

private:
    std::atomic<ULONG> ref_{1};
    HANDLE evt_ = nullptr;
    WinMutex mtx_;
    std::vector<std::vector<uint8_t>> packets_;
};

// ---------------------------------------------------------------------------
// 7. GATT 底层读写封装（所有服务与设备对象严格 RAII Close + Release）
// ---------------------------------------------------------------------------
bool open_ble_device(uint64_t addr, ComPtr<IBluetoothLEDeviceAbi>& out_dev,
                     ComPtr<IBluetoothLEDevice3Abi>& out_dev3) {
    if (!ensure_winrt_thread()) return false;
    HStringRef cls(L"Windows.Devices.Bluetooth.BluetoothLEDevice");
    ComPtr<IBluetoothLEDeviceStaticsAbi> statics;
    if (!get_factory_com(cls.get(), kIidBleDeviceStatics, statics)) {
        return false;
    }
    ComPtr<IAsyncOpAbi<IBluetoothLEDeviceAbi*>> op;
    if (FAILED(statics->FromBluetoothAddressAsync(addr, op.put())) || !op) return false;
    if (!await_async_ptr(op.get(), kIidOpDoneBleDev, 4000, out_dev)) return false;

    if (!qi_com(out_dev.get(), kIidBleDevice3, out_dev3)) {
        close_winrt_object(out_dev.get());
        out_dev.reset();
        return false;
    }
    return true;
}

bool get_service_for_uuid(IBluetoothLEDevice3Abi* dev3, const GUID& svc_uuid,
                          ComPtr<IGattDeviceServiceAbi>& out_svc) {
    ComPtr<IAsyncOpAbi<IGattDeviceServicesResultAbi*>> op;
    if (FAILED(dev3->GetGattServicesForUuidWithCacheModeAsync(svc_uuid, BleCacheMode::Uncached, op.put())) || !op) {
        return false;
    }
    ComPtr<IGattDeviceServicesResultAbi> res;
    if (!await_async_ptr(op.get(), kIidOpDoneGattSvcs, 3500, res)) return false;

    BleGattStatus st = BleGattStatus::Unreachable;
    if (FAILED(res->get_Status(&st)) || st != BleGattStatus::Success) return false;

    ComPtr<IVectorViewAbi<IGattDeviceServiceAbi*>> list;
    if (FAILED(res->get_Services(list.put())) || !list) return false;
    UINT32 cnt = 0;
    if (FAILED(list->get_Size(&cnt)) || cnt == 0) return false;

    if (FAILED(list->GetAt(0, out_svc.put())) || !out_svc) return false;
    for (UINT32 i = 1; i < cnt; ++i) {
        ComPtr<IGattDeviceServiceAbi> extra;
        if (SUCCEEDED(list->GetAt(i, extra.put())) && extra) close_winrt_object(extra.get());
    }
    return true;
}

bool get_char_for_uuid(IGattDeviceServiceAbi* svc, const GUID& char_uuid,
                       ComPtr<IGattCharacteristicAbi>& out_ch) {
    ComPtr<IGattDeviceService3Abi> svc3;
    if (!qi_com(svc, kIidGattService3, svc3)) {
        return false;
    }
    ComPtr<IAsyncOpAbi<IGattCharacteristicsResultAbi*>> op;
    if (FAILED(svc3->GetCharacteristicsForUuidWithCacheModeAsync(char_uuid, BleCacheMode::Uncached, op.put())) || !op) {
        return false;
    }
    ComPtr<IGattCharacteristicsResultAbi> res;
    if (!await_async_ptr(op.get(), kIidOpDoneGattChars, 3000, res)) return false;

    BleGattStatus st = BleGattStatus::Unreachable;
    if (FAILED(res->get_Status(&st)) || st != BleGattStatus::Success) return false;

    ComPtr<IVectorViewAbi<IGattCharacteristicAbi*>> list;
    if (FAILED(res->get_Characteristics(list.put())) || !list) return false;
    UINT32 cnt = 0;
    if (FAILED(list->get_Size(&cnt)) || cnt == 0) return false;
    return SUCCEEDED(list->GetAt(0, out_ch.put())) && static_cast<bool>(out_ch);
}

bool read_gatt_char_bytes(IGattCharacteristicAbi* ch, std::vector<uint8_t>& out) {
    ComPtr<IAsyncOpAbi<IGattReadResultAbi*>> op;
    if (FAILED(ch->ReadValueWithCacheModeAsync(BleCacheMode::Uncached, op.put())) || !op) return false;
    ComPtr<IGattReadResultAbi> res;
    if (!await_async_ptr(op.get(), kIidOpDoneGattRead, 2500, res)) return false;
    BleGattStatus st = BleGattStatus::Unreachable;
    if (FAILED(res->get_Status(&st)) || st != BleGattStatus::Success) return false;
    ComPtr<IBufferAbi> buf;
    if (FAILED(res->get_Value(buf.put())) || !buf) return false;
    return read_ibuffer_bytes(buf.get(), out);
}

bool write_gatt_char_bytes(IGattCharacteristicAbi* ch, const std::vector<uint8_t>& data, BleWriteOption opt) {
    ComPtr<IBufferAbi> buf;
    if (!make_ibuffer_from_bytes(data, buf)) return false;
    ComPtr<IAsyncOpAbi<BleGattStatus>> op;
    if (FAILED(ch->WriteValueWithOptionAsync(buf.get(), opt, op.put())) || !op) return false;
    BleGattStatus st = BleGattStatus::Unreachable;
    return await_async_val(op.get(), kIidOpDoneGattStatus, 2500, st) && st == BleGattStatus::Success;
}

bool set_notify_cccd(IGattCharacteristicAbi* ch, BleCccdValue val) {
    ComPtr<IAsyncOpAbi<BleGattStatus>> op;
    if (FAILED(ch->WriteClientCharacteristicConfigurationDescriptorAsync(val, op.put())) || !op) return false;
    BleGattStatus st = BleGattStatus::Unreachable;
    return await_async_val(op.get(), kIidOpDoneGattStatus, 2500, st) && st == BleGattStatus::Success;
}

bool try_read_std_battery_on_dev(IBluetoothLEDevice3Abi* dev3, uint8_t& out_pct) {
    ComPtr<IGattDeviceServiceAbi> svc;
    if (!get_service_for_uuid(dev3, kUuidBattService, svc)) return false;
    bool ok = false;
    ComPtr<IGattCharacteristicAbi> ch;
    if (get_char_for_uuid(svc.get(), kUuidBattLevelChar, ch)) {
        std::vector<uint8_t> bytes;
        if (read_gatt_char_bytes(ch.get(), bytes) && !bytes.empty() && bytes[0] <= 100) {
            out_pct = bytes[0];
            ok = true;
        }
    }
    close_winrt_object(svc.get());
    return ok;
}

#ifdef BL_BUILD_SETUP
void try_read_gap_info(IBluetoothLEDevice3Abi* dev3, std::string& out_name, uint16_t& out_appearance) {
    out_appearance = 0;
    ComPtr<IGattDeviceServiceAbi> svc;
    if (!get_service_for_uuid(dev3, kUuidGapService, svc)) return;

    ComPtr<IGattCharacteristicAbi> ch_name;
    if (get_char_for_uuid(svc.get(), kUuidGapDeviceName, ch_name)) {
        std::vector<uint8_t> nb;
        if (read_gatt_char_bytes(ch_name.get(), nb) && !nb.empty()) {
            out_name.assign(reinterpret_cast<const char*>(nb.data()), nb.size());
        }
    }
    ComPtr<IGattCharacteristicAbi> ch_app;
    if (get_char_for_uuid(svc.get(), kUuidGapAppearance, ch_app)) {
        std::vector<uint8_t> ab;
        if (read_gatt_char_bytes(ch_app.get(), ab) && ab.size() >= 2) {
            out_appearance = static_cast<uint16_t>(ab[0] | (static_cast<uint16_t>(ab[1]) << 8));
        }
    }
    close_winrt_object(svc.get());
}
#endif

// ---------------------------------------------------------------------------
// 8. 协议 A：KRLY / QMacro 读电（0xFF00 -> FF01 写 [03 31 01] -> FF02 读 0x31 回包）
// ---------------------------------------------------------------------------
BleBatteryReading query_krly_on_dev(IBluetoothLEDevice3Abi* dev3, bool verbose) {
    BleBatteryReading res;
    ComPtr<IGattDeviceServiceAbi> svc;
    if (!get_service_for_uuid(dev3, kUuidKrlyService, svc)) return res;

    ComPtr<IGattCharacteristicAbi> wch, nch;
    if (get_char_for_uuid(svc.get(), kUuidKrlyWrite, wch) &&
        get_char_for_uuid(svc.get(), kUuidKrlyNotify, nch)) {
        ComPtr<GattNotifyCollector> collector(new GattNotifyCollector());
        EventRegistrationToken tok{};
        bool subscribed = false;

        if (SUCCEEDED(nch->add_ValueChanged(collector.get(), &tok))) {
            if (set_notify_cccd(nch.get(), BleCccdValue::Notify)) {
                subscribed = true;
                std::vector<uint8_t> query = {0x03, 0x31, 0x01};
                if (write_gatt_char_bytes(wch.get(), query, BleWriteOption::WriteWithoutResponse)) {
                    std::vector<uint8_t> stream_buf;
                    DWORD deadline = GetTickCount() + 1400;
                    while (GetTickCount() < deadline) {
                        DWORD rem = deadline - GetTickCount();
                        std::vector<uint8_t> pkt;
                        if (!collector->pop_packet(pkt, std::min<DWORD>(rem, 600))) break;

                        if (verbose) {
                            std::printf("[BLE-KRLY] notify len=%zu:", pkt.size());
                            for (uint8_t b : pkt) std::printf(" %02X", b);
                            std::printf("\n");
                        }

                        stream_buf.insert(stream_buf.end(), pkt.begin(), pkt.end());
                        while (!stream_buf.empty()) {
                            size_t flen = stream_buf[0];
                            if (flen < 3) {
                                stream_buf.erase(stream_buf.begin());
                                continue;
                            }
                            if (stream_buf.size() < flen) break;
                            if (flen >= 7 && stream_buf[1] == 0x31 && stream_buf[5] <= 100) {
                                res.ok = true;
                                res.percent = stream_buf[5];
                                res.charging = (stream_buf[3] != 0);
                                res.low_battery = (stream_buf[6] != 0);
                                break;
                            }
                            stream_buf.erase(stream_buf.begin(), stream_buf.begin() + flen);
                        }
                        if (res.ok) break;
                    }
                }
            }
            if (subscribed) {
                set_notify_cccd(nch.get(), BleCccdValue::None);
            }
            nch->remove_ValueChanged(tok);
        }
    }

    close_winrt_object(svc.get());

    if (!res.ok) {
        uint8_t pct = 0;
        if (try_read_std_battery_on_dev(dev3, pct)) {
            res.ok = true;
            res.percent = pct;
        }
    }
    return res;
}

// ---------------------------------------------------------------------------
// 9. 协议 B：KeyLinker 读电（优先 0x180F，其次 d7f010e0 0x1D 电源查询 + 强制 0x1E 还原正常模式）
// ---------------------------------------------------------------------------
BleBatteryReading query_keylinker_on_dev(IBluetoothLEDevice3Abi* dev3, bool verbose) {
    BleBatteryReading res;

    uint8_t std_pct = 0;
    if (try_read_std_battery_on_dev(dev3, std_pct)) {
        res.ok = true;
        res.percent = std_pct;
        if (verbose) std::printf("[BLE-KeyLinker] standard 0x180F battery = %u%%\n", std_pct);
        return res;
    }

    ComPtr<IGattDeviceServiceAbi> svc;
    if (!get_service_for_uuid(dev3, kUuidKeyLinkerSvc, svc)) return res;

    ComPtr<IGattCharacteristicAbi> wch, nch;
    if (get_char_for_uuid(svc.get(), kUuidKeyLinkerWrite, wch) &&
        get_char_for_uuid(svc.get(), kUuidKeyLinkerNotify, nch)) {
        ComPtr<GattNotifyCollector> collector(new GattNotifyCollector());
        EventRegistrationToken tok{};
        bool subscribed = false;

        if (SUCCEEDED(nch->add_ValueChanged(collector.get(), &tok))) {
            if (set_notify_cccd(nch.get(), BleCccdValue::Notify)) {
                subscribed = true;

                const std::vector<uint8_t> power_payload = {0x02, 0xDF, 0xAB};
                const uint8_t serial_q = 0x01;
                const uint8_t nonce_q  = 0x5A;
                auto query_pkt = kl_build_packet(0x1D, power_payload, serial_q, 8, nonce_q);

                bool wrote = write_gatt_char_bytes(wch.get(), query_pkt, BleWriteOption::WriteWithResponse);
                if (!wrote) {
                    wrote = write_gatt_char_bytes(wch.get(), query_pkt, BleWriteOption::WriteWithoutResponse);
                }

                if (wrote) {
                    DWORD deadline = GetTickCount() + 1800;
                    while (GetTickCount() < deadline) {
                        DWORD rem = deadline - GetTickCount();
                        std::vector<uint8_t> pkt;
                        if (!collector->pop_packet(pkt, std::min<DWORD>(rem, 600))) break;

                        uint8_t op = 0, ser = 0;
                        std::vector<uint8_t> pl;
                        if (kl_unscramble_and_parse(pkt, op, ser, pl)) {
                            if (verbose) {
                                std::printf("[BLE-KeyLinker] rx op=0x%02X ser=%u len=%zu\n", op, ser, pl.size());
                            }
                            if (op == 0x19 && ser == serial_q &&
                                pl.size() >= 5 && pl[0] == pl.size() - 1 &&
                                pl[1] == 0xDF && pl[2] == 0xAA) {
                                uint8_t status = pl[4];
                                res.charging = (status & 0x10) != 0;
                                uint8_t level = 1;
                                if (status & 0x80) level = 4;
                                else if (status & 0x40) level = 3;
                                else if (status & 0x20) level = 2;
                                res.percent = static_cast<uint8_t>(level * 25);
                                res.ok = true;
                                break;
                            }
                        }
                    }

                    // 无条件发 Op::NormalMode (0x1E) 还原手柄常规模式
                    auto norm_pkt = kl_build_packet(0x1E, power_payload, 0x02, 8, 0xA5);
                    if (!write_gatt_char_bytes(wch.get(), norm_pkt, BleWriteOption::WriteWithResponse)) {
                        write_gatt_char_bytes(wch.get(), norm_pkt, BleWriteOption::WriteWithoutResponse);
                    }
                    std::vector<uint8_t> drain;
                    collector->pop_packet(drain, 250);
                }
            }
            if (subscribed) {
                set_notify_cccd(nch.get(), BleCccdValue::None);
            }
            nch->remove_ValueChanged(tok);
        }
    }

    close_winrt_object(svc.get());
    return res;
}

// ---------------------------------------------------------------------------
// 10. Apple Continuity (0x004C) W1/H1/H2 耳机 BLE 广播解析（Beats Solo 3 / AirPods 等）
//     纯被动监听（不建连接、不发主动扫描请求），按型号码匹配以兼容 Apple 随机 MAC 轮换
// ---------------------------------------------------------------------------
struct AppleModelMeta {
    uint16_t model_be;
    const char* name;
    bool single_battery;
};

const AppleModelMeta* find_apple_audio_model(uint16_t model_be) {
    static constexpr AppleModelMeta kModels[] = {
        {0x0620, "Beats Solo 3", true},
        {0x0920, "Beats Studio 3", true},
        {0x0C20, "Beats Solo Pro", true},
        {0x2520, "Beats Solo 4", true},
        {0x1720, "Beats Studio Pro", true},
        {0x1A20, "Beats Pill", true},
        {0x0520, "Beats X", true},
        {0x1020, "Beats Flex", true},
        {0x0320, "Powerbeats 3", true},
        {0x0D20, "Powerbeats 4", true},
        {0x0A20, "AirPods Max", true},
        {0x1F20, "AirPods Max (USB-C)", true},
        {0x2D20, "AirPods Max 2", true},
        {0x0220, "AirPods 1", false},
        {0x0F20, "AirPods 2", false},
        {0x1320, "AirPods 3", false},
        {0x1920, "AirPods 4", false},
        {0x1B20, "AirPods 4 (ANC)", false},
        {0x0E20, "AirPods Pro", false},
        {0x1420, "AirPods Pro 2", false},
        {0x2420, "AirPods Pro 2 (USB-C)", false},
        {0x2720, "AirPods Pro 3", false},
        {0x0B20, "Powerbeats Pro", false},
        {0x1D20, "Powerbeats Pro 2", false},
        {0x1120, "Beats Studio Buds", false},
        {0x1220, "Beats Fit Pro", false},
        {0x1620, "Beats Studio Buds +", false},
        {0x2620, "Beats Solo Buds", false},
    };
    for (const auto& m : kModels) {
        if (m.model_be == model_be) return &m;
    }
    return nullptr;
}

uint16_t apple_model_be_to_pnp_pid(uint16_t model_be) {
    return static_cast<uint16_t>((model_be >> 8) | ((model_be & 0xFFu) << 8));
}

struct ConnectedAppleState {
    // key = PnP PID（如 0x2006 = Beats Solo 3），val = 友好名称（UTF-8）
    std::unordered_map<uint16_t, std::string> pids;
    // 若某台已连接蓝牙设备名为 Beats/AirPods/Powerbeats 但 Windows 未暴露 PnP PID，仍允许匹配广播
    bool has_generic_apple_audio = false;
};

// 查询当前已连接至本机 Windows 的 Apple / Beats 蓝牙音频设备：
// 关键：Windows 把 IsConnected 挂在父节点 BTHENUM\DEV_<MAC>，把 VID&...004C_PID&20xx 挂在子 Profile 节点，
// 因此必须按 ContainerId 聚合全容器节点，并用全部蓝牙 Radio 的实时 fConnected 校准！
ConnectedAppleState query_connected_apple_devices() {
    ConnectedAppleState state;

    constexpr DEVPROPKEY kPkeyConnected = {
        {0x83DA6326, 0x97A6, 0x4088, {0x94, 0x53, 0xA1, 0x92, 0x3F, 0x57, 0x3B, 0x29}}, 15};
    constexpr DEVPROPKEY kPkeyContainerId = {
        {0x8C7ED206, 0x3F8A, 0x4827, {0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C}}, 2};
    constexpr DEVPROPKEY kPkeyFriendlyName = {
        {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};

    auto parse_hex_n = [](const char* s, size_t n, uint32_t& out) -> bool {
        uint32_t v = 0;
        for (size_t i = 0; i < n; ++i) {
            char c = s[i];
            uint32_t d = 0;
            if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
            else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
            else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
            else return false;
            v = (v << 4) | d;
        }
        out = v;
        return true;
    };

    auto to_upper = [](std::string s) {
        for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return s;
    };

    auto looks_like_apple_audio_name = [&](const std::string& name) -> bool {
        std::string u = to_upper(name);
        return u.find("BEATS") != std::string::npos ||
               u.find("AIRPODS") != std::string::npos ||
               u.find("POWERBEATS") != std::string::npos;
    };

    // 1. 收集全部蓝牙 Radio 的实时连接状态（MAC -> {connected, name}）
    struct RadioRec { bool connected = false; std::string name; };
    std::unordered_map<std::string, RadioRec> radio_by_mac;
    {
        std::vector<HANDLE> radios;
        HANDLE hr = nullptr;
        BLUETOOTH_FIND_RADIO_PARAMS rp{sizeof(BLUETOOTH_FIND_RADIO_PARAMS)};
        HBLUETOOTH_RADIO_FIND rf = BluetoothFindFirstRadio(&rp, &hr);
        if (rf) {
            do {
                if (hr) radios.push_back(hr);
                hr = nullptr;
            } while (BluetoothFindNextRadio(rf, &hr));
            BluetoothFindRadioClose(rf);
        }
        if (radios.empty()) radios.push_back(nullptr);

        for (HANDLE hrad : radios) {
            BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
            sp.dwSize = sizeof(sp);
            sp.fReturnAuthenticated = TRUE;
            sp.fReturnRemembered = TRUE;
            sp.fReturnConnected = TRUE;
            sp.hRadio = hrad;
            BLUETOOTH_DEVICE_INFO btdi{};
            btdi.dwSize = sizeof(btdi);
            HBLUETOOTH_DEVICE_FIND hf = BluetoothFindFirstDevice(&sp, &btdi);
            if (hf) {
                do {
                    BluetoothGetDeviceInfo(hrad, &btdi);
                    char mbuf[16]{};
                    std::snprintf(mbuf, sizeof(mbuf), "%02X%02X%02X%02X%02X%02X",
                                  btdi.Address.rgBytes[5], btdi.Address.rgBytes[4], btdi.Address.rgBytes[3],
                                  btdi.Address.rgBytes[2], btdi.Address.rgBytes[1], btdi.Address.rgBytes[0]);
                    auto& rec = radio_by_mac[mbuf];
                    if (btdi.fConnected != FALSE) rec.connected = true;
                    if (rec.name.empty() && btdi.szName[0]) rec.name = wide_to_utf8(btdi.szName);
                } while (BluetoothFindNextDevice(hf, &btdi));
                BluetoothFindDeviceClose(hf);
            }
            if (hrad) CloseHandle(hrad);
        }
    }

    // 2. 扫描 BTHENUM / BTHLE 并按 ContainerId 合并连接态、MAC、名称与 Apple VID/PID
    struct ContainerRec {
        bool connected = false;
        bool apple_vid = false;
        uint16_t pid = 0;
        std::string mac;
        std::string name;
    };
    std::unordered_map<std::string, ContainerRec> containers;

    auto extract_mac = [](const std::string& upper_inst) -> std::string {
        auto is_h12 = [&](size_t pos) {
            if (pos + 12 > upper_inst.size()) return false;
            for (size_t i = 0; i < 12; ++i) {
                char c = upper_inst[pos + i];
                if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
            }
            return true;
        };
        size_t dp = upper_inst.find("DEV_");
        if (dp != std::string::npos && is_h12(dp + 4)) return upper_inst.substr(dp + 4, 12);
        for (size_t i = upper_inst.size(); i >= 12; --i) {
            size_t st = i - 12;
            if (is_h12(st)) {
                char prev = (st > 0) ? upper_inst[st - 1] : '&';
                char next = (st + 12 < upper_inst.size()) ? upper_inst[st + 12] : '_';
                if ((prev == '&' || prev == '_') && (next == '_' || next == '\\' || next == '\0')) {
                    std::string cand = upper_inst.substr(st, 12);
                    if (cand != "000000000000" && cand != "00805F9B34FB") return cand;
                }
            }
            if (i == 12) break;
        }
        return {};
    };

    const wchar_t* enums[] = {L"BTHENUM", L"BTHLE"};
    for (const wchar_t* en : enums) {
        HDEVINFO dev_info = SetupDiGetClassDevsW(nullptr, en, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
        if (dev_info == INVALID_HANDLE_VALUE) continue;
        SP_DEVINFO_DATA dev_data{};
        dev_data.cbSize = sizeof(dev_data);
        for (DWORD idx = 0; SetupDiEnumDeviceInfo(dev_info, idx, &dev_data); ++idx) {
            DEVPROPTYPE ctype = 0;
            GUID cid{};
            DWORD cneed = 0;
            if (!SetupDiGetDevicePropertyW(dev_info, &dev_data, &kPkeyContainerId, &ctype,
                                           reinterpret_cast<PBYTE>(&cid), sizeof(cid), &cneed, 0) ||
                ctype != DEVPROP_TYPE_GUID) {
                continue;
            }
            char cbuf[48]{};
            std::snprintf(cbuf, sizeof(cbuf), "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                          cid.Data1, cid.Data2, cid.Data3,
                          cid.Data4[0], cid.Data4[1], cid.Data4[2], cid.Data4[3],
                          cid.Data4[4], cid.Data4[5], cid.Data4[6], cid.Data4[7]);
            auto& cr = containers[cbuf];

            DEVPROPTYPE btype = 0;
            BYTE bval[4]{};
            DWORD bneed = 0;
            if (SetupDiGetDevicePropertyW(dev_info, &dev_data, &kPkeyConnected, &btype,
                                          bval, sizeof(bval), &bneed, 0) && bneed >= 1) {
                if ((btype == DEVPROP_TYPE_BOOLEAN && bval[0] != 0) ||
                    (btype == DEVPROP_TYPE_UINT32 && (bval[0] | bval[1] | bval[2] | bval[3]) != 0)) {
                    cr.connected = true;
                }
            }

            wchar_t inst_w[256]{};
            if (!SetupDiGetDeviceInstanceIdW(dev_info, &dev_data, inst_w, 256, nullptr)) continue;
            std::string inst = to_upper(wide_to_utf8(inst_w));

            if (cr.mac.empty()) cr.mac = extract_mac(inst);

            // 解析任意 8 位 (如 0001004C / 0002004C) 或 4 位 (004C) Apple VID 与 PID
            size_t vp = inst.find("VID&");
            if (vp != std::string::npos) {
                uint32_t raw_vid = 0;
                bool vid_ok = false;
                if (vp + 12 <= inst.size() && parse_hex_n(inst.data() + vp + 4, 8, raw_vid)) {
                    vid_ok = true;
                } else if (vp + 8 <= inst.size() && parse_hex_n(inst.data() + vp + 4, 4, raw_vid)) {
                    vid_ok = true;
                }
                if (vid_ok && (raw_vid & 0xFFFFu) == 0x004Cu) {
                    cr.apple_vid = true;
                    size_t pp = inst.find("PID&", vp);
                    uint32_t raw_pid = 0;
                    if (pp != std::string::npos && pp + 8 <= inst.size() &&
                        parse_hex_n(inst.data() + pp + 4, 4, raw_pid)) {
                        cr.pid = static_cast<uint16_t>(raw_pid);
                    }
                }
            }

            // 从父节点 DEV_ 读取干净友好名称
            if (inst.find("BTHENUM\\DEV_") == 0 || cr.name.empty()) {
                DEVPROPTYPE ntype = 0;
                wchar_t nbuf[256]{};
                DWORD nneed = 0;
                if (SetupDiGetDevicePropertyW(dev_info, &dev_data, &kPkeyFriendlyName, &ntype,
                                              reinterpret_cast<PBYTE>(nbuf), sizeof(nbuf) - sizeof(wchar_t), &nneed, 0) &&
                    ntype == DEVPROP_TYPE_STRING && nbuf[0]) {
                    if (inst.find("BTHENUM\\DEV_") == 0 || cr.name.empty()) {
                        cr.name = wide_to_utf8(nbuf);
                    }
                }
            }
        }
        SetupDiDestroyDeviceInfoList(dev_info);
    }

    // 3. 融合 Radio 连接态并筛选已连接的 Apple / Beats 音频设备
    for (auto& [_, cr] : containers) {
        if (!cr.mac.empty()) {
            auto it = radio_by_mac.find(cr.mac);
            if (it != radio_by_mac.end()) {
                if (it->second.connected) cr.connected = true;
                if (!it->second.name.empty()) cr.name = it->second.name;
            }
        }
        if (!cr.connected) continue;
        const bool apple_audio_pid = cr.apple_vid && (((cr.pid & 0xFF00u) == 0x2000u) || cr.pid == 0x2600u);
        if (apple_audio_pid) {
            state.pids[cr.pid] = cr.name;
        } else if (looks_like_apple_audio_name(cr.name)) {
            state.has_generic_apple_audio = true;
        }
    }
    // 兜底：若 Radio 报告某 Beats/AirPods 已连接但尚未出现在 BTHENUM 容器
    for (const auto& [_, rr] : radio_by_mac) {
        if (rr.connected && looks_like_apple_audio_name(rr.name)) {
            state.has_generic_apple_audio = true;
        }
    }
    return state;
}

struct AppleContinuityReading {
    bool valid = false;
    uint16_t model_be = 0;
    const char* name = nullptr;
    uint8_t percent = 0;
    bool charging = false;
    int16_t rssi = -127;
};

std::optional<uint8_t> apple_nibble_pct(uint8_t n) {
    // nibble 0x0 与 0xF 均代表未报告/不在位（不能当作 0%）
    if (n == 0x00u || n == 0x0Fu || n > 10u) return std::nullopt;
    return static_cast<uint8_t>(n * 10u);
}

AppleContinuityReading parse_apple_continuity_payload(const std::vector<uint8_t>& raw, int16_t rssi) {
    AppleContinuityReading out;
    // 遍历 Apple Continuity TLV 链（兼容前导 0x10 Nearby Info 等其他 TLV）
    size_t pos = 0;
    while (pos + 2 <= raw.size()) {
        const uint8_t tlv_type = raw[pos];
        const uint8_t tlv_len  = raw[pos + 1];
        if (pos + 2 + tlv_len > raw.size()) break;

        if (tlv_type == 0x07 && tlv_len >= 9) {
            const uint8_t* body = raw.data() + pos + 2; // 对应原 p[2..]
            if (body[0] != 0x00 && body[0] != 0x01) {
                pos += 2 + tlv_len;
                continue;
            }
            const uint16_t model_be = static_cast<uint16_t>((static_cast<uint16_t>(body[1]) << 8) | body[2]);
            const AppleModelMeta* meta = find_apple_audio_model(model_be);
            if (!meta) {
                pos += 2 + tlv_len;
                continue;
            }

            if (meta->single_battery) {
                const uint8_t low = body[4] & 0x0Fu;
                const uint8_t high = (body[4] >> 4) & 0x0Fu;
                uint8_t band = 0xFFu;
                bool chg = false;
                if (low == 0u && high >= 1u && high <= 10u) {
                    band = high;
                    chg = (body[5] & 0x20u) != 0;
                } else if (low <= 10u) {
                    band = low;
                    chg = (body[5] & 0x10u) != 0;
                } else if (high <= 10u) {
                    band = high;
                    chg = (body[5] & 0x20u) != 0;
                } else {
                    return out;
                }
                out.valid = true;
                out.model_be = model_be;
                out.name = meta->name;
                out.percent = static_cast<uint8_t>(band * 10u);
                out.charging = chg;
                out.rssi = rssi;
                return out;
            }

            const bool left_primary = (body[3] & 0x20u) != 0;
            auto primary = apple_nibble_pct(body[4] & 0x0Fu);
            auto other   = apple_nibble_pct((body[4] >> 4) & 0x0Fu);
            auto left    = left_primary ? primary : other;
            auto right   = left_primary ? other : primary;
            auto case_pct = apple_nibble_pct(body[5] & 0x0Fu);
            const uint8_t flags = (body[5] >> 4) & 0x0Fu;
            const bool pri_chg = (flags & 0x01u) != 0;
            const bool oth_chg = (flags & 0x02u) != 0;
            const bool l_chg   = left_primary ? pri_chg : oth_chg;
            const bool r_chg   = left_primary ? oth_chg : pri_chg;
            const bool c_chg   = (flags & 0x04u) != 0;

            if (left.has_value() && right.has_value()) {
                out.valid = true;
                // 若仅单耳在用（未充电）而另一耳在盒充电，优先展示在用耳机的电量；否则取较低值
                if (l_chg != r_chg) {
                    out.percent = l_chg ? *right : *left;
                    out.charging = false;
                } else {
                    out.percent = std::min(*left, *right);
                    out.charging = (*left <= *right) ? l_chg : r_chg;
                }
            } else if (left.has_value()) {
                out.valid = true;
                out.percent = *left;
                out.charging = l_chg;
            } else if (right.has_value()) {
                out.valid = true;
                out.percent = *right;
                out.charging = r_chg;
            } else if (case_pct.has_value()) {
                out.valid = true;
                out.percent = *case_pct;
                out.charging = c_chg;
            }
            if (out.valid) {
                out.model_be = model_be;
                out.name = meta->name;
                out.rssi = rssi;
            }
            return out;
        }
        pos += 2 + tlv_len;
    }
    return out;
}

struct FastPairReading {
    bool valid = false;
    uint64_t addr = 0;
    uint8_t percent = 0;
    bool charging = false;
    int16_t rssi = -127;
};

// 解析 Google Fast Pair 0xFE2C Service Data（AD Type 0x16，前两字节为 LE UUID 2C FE）
FastPairReading parse_fastpair_service_data(const std::vector<uint8_t>& section, uint64_t addr, int16_t rssi) {
    FastPairReading out;
    if (section.size() < 6 || section[0] != 0x2C || section[1] != 0xFE) return out;
    const uint8_t* data = section.data() + 2;
    const size_t len = section.size() - 2;
    if (len <= 3 || (data[0] >> 4) != 0) return out;

    const uint8_t* bat_ptr = nullptr;
    size_t bat_len = 0;
    size_t i = 1;
    while (i < len) {
        size_t flen = (data[i] >> 4) & 0x0Fu;
        uint8_t fkind = data[i] & 0x0Fu;
        size_t end = i + 1 + flen;
        if (end > len) return out;
        if ((fkind == 0x03 || fkind == 0x04) && flen > 0) {
            bat_ptr = data + i + 1;
            bat_len = flen;
        }
        i = end;
    }
    if (!bat_ptr || bat_len == 0) return out;

    auto decode = [](uint8_t b, std::optional<uint8_t>& pct, bool& chg) {
        uint8_t v = b & 0x7Fu;
        if (v <= 100) {
            pct = v;
            chg = (b & 0x80u) != 0;
        }
    };

    if (bat_len == 1) {
        std::optional<uint8_t> p;
        bool c = false;
        decode(bat_ptr[0], p, c);
        if (p.has_value()) {
            out.valid = true; out.addr = addr; out.percent = *p;
            out.charging = c && (*p < 100); out.rssi = rssi;
        }
        return out;
    }

    std::optional<uint8_t> lp, rp, cp;
    bool lc = false, rc = false, cc = false;
    decode(bat_ptr[0], lp, lc);
    decode(bat_ptr[1], rp, rc);
    if (bat_len >= 3) decode(bat_ptr[2], cp, cc);

    if (lp.has_value() && rp.has_value()) {
        out.valid = true;
        if (lc != rc) {
            out.percent = lc ? *rp : *lp;
            out.charging = false;
        } else {
            out.percent = std::min(*lp, *rp);
            out.charging = (lc && rc) && (out.percent < 100);
        }
    } else if (lp.has_value()) {
        out.valid = true; out.percent = *lp; out.charging = lc && (*lp < 100);
    } else if (rp.has_value()) {
        out.valid = true; out.percent = *rp; out.charging = rc && (*rp < 100);
    } else if (cp.has_value()) {
        out.valid = true; out.percent = *cp; out.charging = cc && (*cp < 100);
    }
    if (out.valid) {
        out.addr = addr;
        out.rssi = rssi;
    }
    return out;
}

class AppleAdvCollector final
    : public ITypedEvtAbi<IBluetoothLEAdvWatcherAbi, IBluetoothLEAdvReceivedArgsAbi> {
public:
    explicit AppleAdvCollector(int16_t min_rssi) : min_rssi_(min_rssi) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, kIidUnknown) ||
            IsEqualIID(riid, kIidEvtAdvReceived) ||
            IsEqualIID(riid, kIidAgileObject)) {
            *ppv = static_cast<ITypedEvtAbi<IBluetoothLEAdvWatcherAbi, IBluetoothLEAdvReceivedArgsAbi>*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(IBluetoothLEAdvWatcherAbi*,
                                     IBluetoothLEAdvReceivedArgsAbi* args) override {
        if (!args) return S_OK;
        INT16 rssi = -127;
        args->get_RawSignalStrengthInDBm(&rssi);
        if (rssi < min_rssi_) return S_OK;

        ComPtr<IBluetoothLEAdvertisementAbi> adv;
        if (FAILED(args->get_Advertisement(adv.put())) || !adv) return S_OK;

        UINT64 addr = 0;
        args->get_BluetoothAddress(&addr);

        // A. Apple Continuity (0x004C)
        ComPtr<IVectorViewAbi<IBluetoothLEManufacturerDataAbi*>> mfr_list;
        if (SUCCEEDED(adv->GetManufacturerDataByCompanyId(0x004Cu, mfr_list.put())) && mfr_list) {
            UINT32 cnt = 0;
            if (SUCCEEDED(mfr_list->get_Size(&cnt))) {
                std::vector<uint8_t> bytes;
                for (UINT32 i = 0; i < cnt; ++i) {
                    ComPtr<IBluetoothLEManufacturerDataAbi> item;
                    if (FAILED(mfr_list->GetAt(i, item.put())) || !item) continue;
                    ComPtr<IBufferAbi> buf;
                    if (FAILED(item->get_Data(buf.put())) || !buf) continue;
                    if (!read_ibuffer_bytes(buf.get(), bytes)) continue;

                    auto parsed = parse_apple_continuity_payload(bytes, rssi);
                    if (parsed.valid) {
                        WinLockGuard lk(mtx_);
                        auto it = readings_.find(parsed.model_be);
                        if (it == readings_.end() || parsed.rssi >= it->second.rssi) {
                            readings_[parsed.model_be] = parsed;
                        }
                    }
                }
            }
        }

        // B. Google Fast Pair Service Data (0x16 -> 0xFE2C)
        if (collect_fastpair_) {
            ComPtr<IVectorViewAbi<IBluetoothLEAdvertisementDataSectionAbi*>> sec_list;
            if (SUCCEEDED(adv->GetSectionsByType(0x16, sec_list.put())) && sec_list) {
                UINT32 cnt = 0;
                if (SUCCEEDED(sec_list->get_Size(&cnt))) {
                    std::vector<uint8_t> bytes;
                    for (UINT32 i = 0; i < cnt; ++i) {
                        ComPtr<IBluetoothLEAdvertisementDataSectionAbi> item;
                        if (FAILED(sec_list->GetAt(i, item.put())) || !item) continue;
                        ComPtr<IBufferAbi> buf;
                        if (FAILED(item->get_Data(buf.put())) || !buf) continue;
                        if (!read_ibuffer_bytes(buf.get(), bytes)) continue;
                        auto fp = parse_fastpair_service_data(bytes, addr, rssi);
                        if (fp.valid) {
                            WinLockGuard lk(mtx_);
                            auto it = fp_readings_.find(fp.addr);
                            if (it == fp_readings_.end() || fp.rssi >= it->second.rssi) {
                                fp_readings_[fp.addr] = fp;
                            }
                        }
                    }
                }
            }
        }
        return S_OK;
    }

    void enable_fastpair(bool on) { collect_fastpair_ = on; }

    std::map<uint16_t, AppleContinuityReading> snapshot() {
        WinLockGuard lk(mtx_);
        return readings_;
    }

    std::map<uint64_t, FastPairReading> fastpair_snapshot() {
        WinLockGuard lk(mtx_);
        return fp_readings_;
    }

private:
    int16_t min_rssi_ = -74;
    bool collect_fastpair_ = false;
    std::atomic<ULONG> ref_{1};
    WinMutex mtx_;
    std::map<uint16_t, AppleContinuityReading> readings_;
    std::map<uint64_t, FastPairReading> fp_readings_;
};

struct PassiveAdvBatch {
    std::map<uint16_t, AppleContinuityReading> apple;
    std::map<uint64_t, FastPairReading> fastpair;
};

PassiveAdvBatch listen_passive_advertisements(uint32_t listen_ms, int16_t min_rssi, bool include_fastpair) {
    PassiveAdvBatch out;
    if (!ensure_winrt_thread()) return out;

    HStringRef cls(L"Windows.Devices.Bluetooth.Advertisement.BluetoothLEAdvertisementWatcher");
    ComPtr<IInspectable> insp;
    if (FAILED(winrt_api().activate_instance(cls.get(), insp.put())) || !insp) return out;

    ComPtr<IBluetoothLEAdvWatcherAbi> watcher;
    if (!qi_com(insp.get(), kIidAdvWatcher, watcher)) return out;

    watcher->put_ScanningMode(BleScanMode::Passive);
    ComPtr<AppleAdvCollector> collector(new AppleAdvCollector(min_rssi));
    collector->enable_fastpair(include_fastpair);
    EventRegistrationToken tok{};
    if (FAILED(watcher->add_Received(collector.get(), &tok))) return out;

    if (SUCCEEDED(watcher->Start())) {
        Sleep(listen_ms);
        watcher->Stop();
    }
    watcher->remove_Received(tok);
    out.apple = collector->snapshot();
    if (include_fastpair) out.fastpair = collector->fastpair_snapshot();
    return out;
}

#ifdef BL_BUILD_SETUP
// ---------------------------------------------------------------------------
// 10b. BLE 广播扫描收集器（用于 Setup-BLE 同时发现手柄侧信道 + Apple W1/H1 耳机广播）
// ---------------------------------------------------------------------------
struct AdvCandidate {
    uint64_t addr = 0;
    int16_t rssi = -127;
    std::string local_name;
    bool has_hid_uuid = false;
    bool has_krly_uuid = false;
    bool has_keylinker_uuid = false;
    bool has_batt_uuid = false;
};

class BleAdvCollector final
    : public ITypedEvtAbi<IBluetoothLEAdvWatcherAbi, IBluetoothLEAdvReceivedArgsAbi> {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, kIidUnknown) ||
            IsEqualIID(riid, kIidEvtAdvReceived) ||
            IsEqualIID(riid, kIidAgileObject)) {
            *ppv = static_cast<ITypedEvtAbi<IBluetoothLEAdvWatcherAbi, IBluetoothLEAdvReceivedArgsAbi>*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(IBluetoothLEAdvWatcherAbi*,
                                     IBluetoothLEAdvReceivedArgsAbi* args) override {
        if (!args) return S_OK;
        UINT64 addr = 0;
        INT16 rssi = -127;
        if (FAILED(args->get_BluetoothAddress(&addr)) || addr == 0) return S_OK;
        args->get_RawSignalStrengthInDBm(&rssi);

        std::string local_name;
        bool has_hid = false, has_krly = false, has_kl = false, has_batt = false;

        ComPtr<IBluetoothLEAdvertisementAbi> adv;
        if (SUCCEEDED(args->get_Advertisement(adv.put())) && adv) {
            HSTRING hs = nullptr;
            if (SUCCEEDED(adv->get_LocalName(&hs)) && hs) {
                local_name = hstring_to_utf8(hs);
                winrt_api().delete_str(hs);
            }
            ComPtr<IVectorViewAbi<GUID>> uuids;
            if (SUCCEEDED(adv->get_ServiceUuids(uuids.put())) && uuids) {
                UINT32 cnt = 0;
                if (SUCCEEDED(uuids->get_Size(&cnt))) {
                    for (UINT32 i = 0; i < cnt; ++i) {
                        GUID g{};
                        if (SUCCEEDED(uuids->GetAt(i, &g))) {
                            if (IsEqualGUID(g, kUuidHidService)) has_hid = true;
                            else if (IsEqualGUID(g, kUuidKrlyService)) has_krly = true;
                            else if (IsEqualGUID(g, kUuidKeyLinkerSvc)) has_kl = true;
                            else if (IsEqualGUID(g, kUuidBattService)) has_batt = true;
                        }
                    }
                }
            }

            // 同步解析 Apple Continuity (0x004C) 音频设备广播（已由本机连接容器门控过滤邻居设备，放宽至 -90 dBm）
            if (rssi >= -90) {
                ComPtr<IVectorViewAbi<IBluetoothLEManufacturerDataAbi*>> mfr_list;
                if (SUCCEEDED(adv->GetManufacturerDataByCompanyId(0x004Cu, mfr_list.put())) && mfr_list) {
                    UINT32 cnt = 0;
                    if (SUCCEEDED(mfr_list->get_Size(&cnt))) {
                        std::vector<uint8_t> bytes;
                        for (UINT32 i = 0; i < cnt; ++i) {
                            ComPtr<IBluetoothLEManufacturerDataAbi> item;
                            if (FAILED(mfr_list->GetAt(i, item.put())) || !item) continue;
                            ComPtr<IBufferAbi> buf;
                            if (FAILED(item->get_Data(buf.put())) || !buf) continue;
                            if (!read_ibuffer_bytes(buf.get(), bytes)) continue;
                            auto parsed = parse_apple_continuity_payload(bytes, rssi);
                            if (parsed.valid) {
                                WinLockGuard lk(mtx_);
                                auto it = apple_items_.find(parsed.model_be);
                                if (it == apple_items_.end() || parsed.rssi >= it->second.rssi) {
                                    apple_items_[parsed.model_be] = parsed;
                                }
                            }
                        }
                    }
                }
            }
        }

        WinLockGuard lk(mtx_);
        auto& c = items_[addr];
        c.addr = addr;
        if (rssi > c.rssi) c.rssi = rssi;
        if (!local_name.empty()) c.local_name = local_name;
        c.has_hid_uuid |= has_hid;
        c.has_krly_uuid |= has_krly;
        c.has_keylinker_uuid |= has_kl;
        c.has_batt_uuid |= has_batt;
        return S_OK;
    }

    std::vector<AdvCandidate> snapshot() {
        WinLockGuard lk(mtx_);
        std::vector<AdvCandidate> out;
        out.reserve(items_.size());
        for (const auto& [_, c] : items_) out.push_back(c);
        return out;
    }

    std::vector<AppleContinuityReading> apple_snapshot() {
        WinLockGuard lk(mtx_);
        std::vector<AppleContinuityReading> out;
        out.reserve(apple_items_.size());
        for (const auto& [_, a] : apple_items_) out.push_back(a);
        return out;
    }

private:
    std::atomic<ULONG> ref_{1};
    WinMutex mtx_;
    std::map<uint64_t, AdvCandidate> items_;
    std::map<uint16_t, AppleContinuityReading> apple_items_;
};

bool is_keylinker_mac_prefix(uint64_t addr) {
    uint32_t oui = static_cast<uint32_t>((addr >> 24) & 0xFFFFFF);
    return oui == 0x98B6E9 || oui == 0x98B6EA || oui == 0x98B6EC || oui == 0x98B6ED;
}
#endif

} // namespace

// ---------------------------------------------------------------------------
// 11. 对外导出 API 实现
// ---------------------------------------------------------------------------
BleBatteryReading query_ble_sidechannel_battery(const std::string& engine,
                                                uint64_t ble_addr,
                                                bool verbose) {
    BleBatteryReading res;
    if (ble_addr == 0) return res;

    ComPtr<IBluetoothLEDeviceAbi> dev;
    ComPtr<IBluetoothLEDevice3Abi> dev3;
    if (!open_ble_device(ble_addr, dev, dev3)) {
        if (verbose) std::printf("[BLE] Failed to open %012llX\n", static_cast<unsigned long long>(ble_addr));
        return res;
    }

    if (engine == "ble_krly") {
        res = query_krly_on_dev(dev3.get(), verbose);
    } else if (engine == "ble_keylinker") {
        res = query_keylinker_on_dev(dev3.get(), verbose);
    } else if (engine == "ble_gatt_batt") {
        uint8_t pct = 0;
        if (try_read_std_battery_on_dev(dev3.get(), pct)) {
            res.ok = true;
            res.percent = pct;
        }
    }

    dev3.reset();
    close_winrt_object(dev.get());
    dev.reset();
    return res;
}

#ifdef BL_BUILD_SETUP
std::vector<BleSideChannelMatch> scan_ble_sidechannel_gamepads(uint32_t scan_ms, bool verbose) {
    std::vector<BleSideChannelMatch> matches;
    if (!ensure_winrt_thread()) return matches;

    HStringRef cls(L"Windows.Devices.Bluetooth.Advertisement.BluetoothLEAdvertisementWatcher");
    ComPtr<IInspectable> insp;
    if (FAILED(winrt_api().activate_instance(cls.get(), insp.put())) || !insp) return matches;

    ComPtr<IBluetoothLEAdvWatcherAbi> watcher;
    if (!qi_com(insp.get(), kIidAdvWatcher, watcher)) {
        return matches;
    }

    watcher->put_ScanningMode(BleScanMode::Active);
    ComPtr<BleAdvCollector> collector(new BleAdvCollector());
    EventRegistrationToken tok{};
    if (FAILED(watcher->add_Received(collector.get(), &tok))) return matches;

    if (SUCCEEDED(watcher->Start())) {
        Sleep(scan_ms);
        watcher->Stop();
    }
    watcher->remove_Received(tok);

    auto cands = collector->snapshot();
    std::sort(cands.begin(), cands.end(), [](const AdvCandidate& a, const AdvCandidate& b) {
        return a.rssi > b.rssi;
    });

    for (const auto& c : cands) {
        std::string low = to_lower_ascii(c.local_name);

        bool maybe_krly = c.has_krly_uuid ||
                          low.find("qmacro") != std::string::npos ||
                          low.find("gamemacro") != std::string::npos ||
                          low.find("easysmx x10") != std::string::npos;

        bool maybe_kl = c.has_keylinker_uuid ||
                        is_keylinker_mac_prefix(c.addr) ||
                        low.find("xpert2") != std::string::npos ||
                        low.find("keylinker") != std::string::npos ||
                        (low.find("easysmx") != std::string::npos && !maybe_krly);

        bool maybe_hid_pad = c.has_hid_uuid && c.rssi >= -78;

        if (!maybe_krly && !maybe_kl && !maybe_hid_pad) continue;

        if (verbose) {
            std::printf("[BLE-Scan] Probing %012llX ('%s' RSSI=%d)\n",
                        static_cast<unsigned long long>(c.addr), c.local_name.c_str(), c.rssi);
        }

        ComPtr<IBluetoothLEDeviceAbi> dev;
        ComPtr<IBluetoothLEDevice3Abi> dev3;
        if (!open_ble_device(c.addr, dev, dev3)) continue;

        std::string gap_name;
        uint16_t appearance = 0;
        try_read_gap_info(dev3.get(), gap_name, appearance);

        BleSideChannelMatch m;
        m.ble_addr = c.addr;
        m.rssi = c.rssi;

        bool found = false;

        // 1. 优先尝试 KRLY / QMacro
        if (maybe_krly || (maybe_hid_pad && !maybe_kl)) {
            auto r = query_krly_on_dev(dev3.get(), verbose);
            if (r.ok && r.percent.has_value()) {
                m.engine = "ble_krly";
                m.percent = *r.percent;
                m.charging = r.charging;
                found = true;
            }
        }

        // 2. 尝试 KeyLinker
        if (!found && maybe_kl) {
            auto r = query_keylinker_on_dev(dev3.get(), verbose);
            if (r.ok && r.percent.has_value()) {
                m.engine = "ble_keylinker";
                m.percent = *r.percent;
                m.charging = r.charging;
                found = true;
            }
        }

        // 3. 标准 0x180F 电池服务：严格限定 GAP Appearance 为 Gamepad(0x03C4) / Joystick(0x03C3)，杜绝误报手表/手机
        if (!found && maybe_hid_pad && (appearance == 0x03C4 || appearance == 0x03C3)) {
            uint8_t pct = 0;
            if (try_read_std_battery_on_dev(dev3.get(), pct)) {
                m.engine = "ble_gatt_batt";
                m.percent = pct;
                m.charging = false;
                found = true;
            }
        }

        dev3.reset();
        close_winrt_object(dev.get());
        dev.reset();

        if (found) {
            if (m.engine == "ble_krly" && (low == "qmacro" || low.empty())) {
                m.name = "2.4G Gamepad (QMacro)";
            } else if (!c.local_name.empty()) {
                m.name = c.local_name;
            } else if (!gap_name.empty()) {
                m.name = gap_name;
            } else {
                m.name = "2.4G Gamepad";
            }
            matches.push_back(std::move(m));
        }
    }

    auto connected_apple = query_connected_apple_devices();
    auto apple_cands = collector->apple_snapshot();
    std::unordered_set<uint16_t> matched_models;
    for (const auto& a : apple_cands) {
        if (!a.valid || !a.name) continue;
        const uint16_t pnp_pid = apple_model_be_to_pnp_pid(a.model_be);
        auto it_pnp = connected_apple.pids.find(pnp_pid);
        // 仅收录已连接本机 Windows 蓝牙的 Apple / Beats 耳机，杜绝扫入邻居设备
        if (it_pnp == connected_apple.pids.end() && !connected_apple.has_generic_apple_audio) continue;
        matched_models.insert(a.model_be);
        BleSideChannelMatch m;
        m.engine = "ble_apple";
        m.ble_addr = 0;
        m.model_id = a.model_be;
        m.kind = DeviceKind::Headset;
        m.name = (it_pnp != connected_apple.pids.end() && !it_pnp->second.empty()) ? it_pnp->second : a.name;
        m.rssi = a.rssi;
        m.percent = a.percent;
        m.charging = a.charging;
        m.live_battery = true;
        matches.push_back(std::move(m));
    }

    // 若本机 Windows 蓝牙已确认连接了已知 Apple/Beats 音频设备（如 Beats Solo 3 PID 2006），
    // 但短窗 4s 扫描内恰好未等到首帧 BLE 广播，依然自动为其建规，主程序后台将持续被动捕获电量
    for (const auto& [pnp_pid, dev_name] : connected_apple.pids) {
        const uint16_t model_be = apple_model_be_to_pnp_pid(pnp_pid);
        if (matched_models.contains(model_be)) continue;
        const AppleModelMeta* meta = find_apple_audio_model(model_be);
        if (!meta) continue;
        BleSideChannelMatch m;
        m.engine = "ble_apple";
        m.ble_addr = 0;
        m.model_id = model_be;
        m.kind = DeviceKind::Headset;
        m.name = !dev_name.empty() ? dev_name : meta->name;
        m.rssi = -80;
        m.percent = 0;
        m.charging = false;
        m.live_battery = false;
        matches.push_back(std::move(m));
    }

    return matches;
}
#endif

BleSideChannelProvider::BleSideChannelProvider(std::wstring config_path)
    : config_path_(std::move(config_path)) {}

void BleSideChannelProvider::reload_rules_if_changed() {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    const bool exists = (GetFileAttributesExW(config_path_.c_str(), GetFileExInfoStandard, &fad) != FALSE) &&
                        ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
    {
        WinLockGuard lk(mtx_);
        if (file_checked_) {
            if (!exists && !file_exists_) return;
            if (exists && file_exists_ &&
                fad.ftLastWriteTime.dwLowDateTime == last_write_time_.dwLowDateTime &&
                fad.ftLastWriteTime.dwHighDateTime == last_write_time_.dwHighDateTime &&
                fad.nFileSizeLow == last_size_low_ &&
                fad.nFileSizeHigh == last_size_high_) {
                return;
            }
        }
    }

    std::vector<DeviceProtocolRule> filtered;
    if (exists) {
        auto all = load_protocol_rules(config_path_);
        for (auto& r : all) {
            if (r.is_ble_sidechannel() &&
                (r.ble_addr != 0 || (r.engine == "ble_apple" && r.pid != 0) || r.engine == "ble_fastpair")) {
                filtered.push_back(std::move(r));
            }
        }
    }

    WinLockGuard lk(mtx_);
    file_checked_ = true;
    file_exists_ = exists;
    if (exists) {
        last_write_time_ = fad.ftLastWriteTime;
        last_size_low_ = fad.nFileSizeLow;
        last_size_high_ = fad.nFileSizeHigh;
    } else {
        last_write_time_ = {};
        last_size_low_ = 0;
        last_size_high_ = 0;
    }
    ble_rules_ = std::move(filtered);
}

std::vector<DeviceBattery> BleSideChannelProvider::poll(bool verbose) {
    reload_rules_if_changed();

    std::vector<DeviceProtocolRule> rules;
    {
        WinLockGuard lk(mtx_);
        rules = ble_rules_;
    }

    std::vector<DeviceBattery> out;
    if (rules.empty()) return out;

    const uint64_t now_ms = GetTickCount64();
    constexpr uint64_t kBlePollIntervalMs = 55000;
    constexpr uint64_t kAppleGraceMs = 300000; // 5 分钟广播保活窗口

    // 1. 被动广播监听：同时服务 Apple Continuity (ble_apple) 与 Google Fast Pair 0xFE2C (ble_fastpair)
    bool has_apple_rule = false;
    bool has_fastpair_rule = false;
    for (const auto& r : rules) {
        if (r.engine == "ble_apple" && r.pid != 0) has_apple_rule = true;
        if (r.engine == "ble_fastpair") has_fastpair_rule = true;
    }

    ConnectedAppleState connected_apple;
    bool any_apple_connected = false;
    auto is_apple_rule_connected = [&](uint16_t model_be) -> bool {
        return connected_apple.pids.contains(apple_model_be_to_pnp_pid(model_be)) ||
               connected_apple.has_generic_apple_audio;
    };
    if (has_apple_rule) {
        connected_apple = query_connected_apple_devices();
        WinLockGuard lk(mtx_);
        for (const auto& r : rules) {
            if (r.engine != "ble_apple" || r.pid == 0) continue;
            if (is_apple_rule_connected(r.pid)) {
                any_apple_connected = true;
            } else {
                apple_cache_[r.pid].last_ok = false;
            }
        }
    }

    bool need_apple_scan = any_apple_connected && verbose;
    bool need_fp_scan = has_fastpair_rule && verbose;
    {
        WinLockGuard lk(mtx_);
        if (any_apple_connected && !need_apple_scan &&
            (last_apple_scan_ms_ == 0 || (now_ms - last_apple_scan_ms_) >= kBlePollIntervalMs)) {
            need_apple_scan = true;
        }
        if (has_fastpair_rule && !need_fp_scan &&
            (last_fastpair_scan_ms_ == 0 || (now_ms - last_fastpair_scan_ms_) >= kBlePollIntervalMs)) {
            need_fp_scan = true;
        }
    }

    if (need_apple_scan || need_fp_scan) {
        auto batch = listen_passive_advertisements(3600, -90, has_fastpair_rule);
        WinLockGuard lk(mtx_);
        if (need_apple_scan) {
            last_apple_scan_ms_ = now_ms;
            for (const auto& r : rules) {
                if (r.engine != "ble_apple" || r.pid == 0) continue;
                if (!is_apple_rule_connected(r.pid)) {
                    apple_cache_[r.pid].last_ok = false;
                    continue;
                }
                auto& c = apple_cache_[r.pid];
                c.last_poll_ms = now_ms;
                auto it = batch.apple.find(r.pid);
                if (it != batch.apple.end() && it->second.valid) {
                    c.last_ok = true;
                    c.last_seen_ms = now_ms;
                    c.last_percent = it->second.percent;
                    c.last_charging = it->second.charging;
                    if (verbose) {
                        std::printf("[Apple-BLE] model=%04X (%s) -> %u%% chg=%d rssi=%d\n",
                                    r.pid, it->second.name ? it->second.name : "",
                                    it->second.percent, it->second.charging ? 1 : 0, it->second.rssi);
                    }
                } else if (c.last_seen_ms == 0 || (now_ms - c.last_seen_ms) > kAppleGraceMs) {
                    c.last_ok = false;
                }
            }
        }
        if (need_fp_scan) {
            last_fastpair_scan_ms_ = now_ms;
            for (const auto& r : rules) {
                if (r.engine != "ble_fastpair") continue;
                auto& c = fastpair_cache_[r.ble_addr];
                c.last_poll_ms = now_ms;
                const FastPairReading* best = nullptr;
                if (r.ble_addr != 0) {
                    auto it = batch.fastpair.find(r.ble_addr);
                    if (it != batch.fastpair.end() && it->second.valid) best = &it->second;
                } else {
                    for (const auto& [_, fp] : batch.fastpair) {
                        if (fp.valid && fp.rssi >= -65 && (!best || fp.rssi > best->rssi)) best = &fp;
                    }
                }
                if (best) {
                    c.last_ok = true;
                    c.last_seen_ms = now_ms;
                    c.last_percent = best->percent;
                    c.last_charging = best->charging;
                    if (verbose) {
                        std::printf("[FastPair-BLE] addr=%012llX -> %u%% chg=%d rssi=%d\n",
                                    static_cast<unsigned long long>(best->addr),
                                    best->percent, best->charging ? 1 : 0, best->rssi);
                    }
                } else if (c.last_seen_ms == 0 || (now_ms - c.last_seen_ms) > kAppleGraceMs) {
                    c.last_ok = false;
                }
            }
        }
    }

    bool xinput_checked = false;
    bool xinput_online = false;

    for (const auto& r : rules) {
        if (r.engine == "ble_apple") {
            CachedState prev;
            {
                WinLockGuard lk(mtx_);
                prev = apple_cache_[r.pid];
            }
            DeviceBattery item;
            item.id = r.id;
            item.name = r.name.empty() ? L"Apple/Beats Headset" : utf8_to_wide(r.name);
            item.provider_name = "ble_apple";
            item.kind = DeviceKind::Headset;
            item.connection = ConnectionType::Bluetooth;
            item.online = prev.last_ok;
            item.percent = prev.last_percent;
            item.charging = prev.last_ok && prev.last_charging;
            out.push_back(std::move(item));
            continue;
        }
        if (r.engine == "ble_fastpair") {
            CachedState prev;
            {
                WinLockGuard lk(mtx_);
                prev = fastpair_cache_[r.ble_addr];
            }
            DeviceBattery item;
            item.id = r.id;
            item.name = r.name.empty() ? L"Fast Pair Earbuds" : utf8_to_wide(r.name);
            item.provider_name = "ble_fastpair";
            item.kind = DeviceKind::Headset;
            item.connection = ConnectionType::Bluetooth;
            item.online = prev.last_ok;
            item.percent = prev.last_percent;
            item.charging = prev.last_ok && prev.last_charging;
            out.push_back(std::move(item));
            continue;
        }

        DeviceBattery item;
        item.id = r.id;
        item.name = r.name.empty() ? L"2.4G Gamepad" : utf8_to_wide(r.name);
        item.provider_name = r.engine;
        item.kind = (r.kind == DeviceKind::Generic) ? DeviceKind::Gamepad : r.kind;
        item.connection = ConnectionType::Wireless24G;

        bool gate_ok = true;
        if (r.xinput_gate) {
            if (!xinput_checked) {
                xinput_online = XInputProvider::is_any_connected();
                xinput_checked = true;
            }
            gate_ok = xinput_online;
        }

        CachedState prev;
        {
            WinLockGuard lk(mtx_);
            prev = cache_[r.ble_addr];
        }

        if (!gate_ok) {
            item.online = false;
            item.percent = prev.last_percent;
            item.charging = false;
            {
                WinLockGuard lk(mtx_);
                cache_[r.ble_addr].last_gate_online = false;
            }
            out.push_back(std::move(item));
            continue;
        }

        bool just_woke = (!prev.last_gate_online && gate_ok);
        bool cache_expired = (prev.last_poll_ms == 0) || ((now_ms - prev.last_poll_ms) >= kBlePollIntervalMs);
        bool need_live = verbose || just_woke || !prev.last_ok || cache_expired;

        if (need_live) {
            auto reading = query_ble_sidechannel_battery(r.engine, r.ble_addr, verbose);
            WinLockGuard lk(mtx_);
            auto& c = cache_[r.ble_addr];
            c.last_gate_online = gate_ok;
            c.last_poll_ms = now_ms;
            if (reading.ok && reading.percent.has_value()) {
                c.last_ok = true;
                c.last_percent = reading.percent;
                c.last_charging = reading.charging;
            } else {
                c.last_ok = false;
            }
            prev = c;
        }

        item.online = prev.last_ok;
        item.percent = prev.last_percent;
        item.charging = prev.last_ok && prev.last_charging;
        out.push_back(std::move(item));
    }

    return out;
}

} // namespace bl::providers
