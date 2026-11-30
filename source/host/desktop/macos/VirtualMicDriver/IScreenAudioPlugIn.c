/* macOS AudioServerPlugIn: AUHAL writes the hidden feed; apps read the visible mic. */
#include <CoreAudio/AudioHardware.h>
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define BUNDLE_ID CFSTR("dev.iscreen.virtual-mic")
#define INPUT_UID CFSTR("dev.iscreen.virtual-mic.input.v1")
#define FEED_UID CFSTR("dev.iscreen.virtual-mic.feed.v1")
#define INPUT_NAME CFSTR("iScreen 麦克风")
#define FEED_NAME CFSTR("iScreen Microphone Feed")

enum {
    input_device = 2, input_stream, feed_device, feed_stream,
    sample_rate = 48000,
    timestamp_period = 16384, /* SDK minimum is 10923 frames. */
    input_delay = 4096,       /* 85.33 ms, independent of HAL's IO buffer size. */
    write_lateness = input_delay / 2,
    history_frames = 16384,
    ring_frames = 32768,
    future_frames = ring_frames - history_frames - 1
};

_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2 && ATOMIC_INT_LOCK_FREE == 2 &&
               ATOMIC_BOOL_LOCK_FREE == 2, "IO requires always-lock-free atomics");
_Static_assert(sizeof(unsigned long long) == sizeof(UInt64) &&
               sizeof(unsigned int) == sizeof(Float32), "unexpected native audio/atomic size");
_Static_assert((ring_frames & (ring_frames - 1)) == 0 &&
               ring_frames > history_frames + future_frames, "ring slots must cover the timing window");

struct client {
    UInt32 id;
    bool running;
    struct client *next;
};

struct device {
    AudioObjectID stream;
    AudioObjectPropertyScope scope;
    UInt32 operation;
    struct client *clients; /* control_lock only */
    atomic_uint running;
};

static struct device mic = {
    .stream = input_stream, .scope = kAudioObjectPropertyScopeInput,
    .operation = kAudioServerPlugInIOOperationReadInput
};
static struct device feed = {
    .stream = feed_stream, .scope = kAudioObjectPropertyScopeOutput,
    .operation = kAudioServerPlugInIOOperationWriteMix
};

static pthread_mutex_t control_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool initialized;
static AudioServerPlugInHostRef server;
static UInt64 epoch, ticks_numerator, ticks_denominator; /* immutable after Initialize */
static UInt64 next_session;                             /* control_lock only */
static atomic_ullong feed_session;                       /* zero when no producer is running */
static atomic_ullong feed_start_frame;

static UInt64 frame_at_host_time(UInt64 host, bool nearest);

/* One mixed writer, any number of readers. Each slot has a full frame and session tag.
 * Atomic payloads plus a sequentially consistent revision check allow a reader to drop
 * a slot being overwritten without tearing samples or spinning on the audio thread. */
struct slot {
    atomic_ullong revision;
    atomic_ullong frame;
    atomic_ullong session;
    atomic_uint bits;
};
static struct slot audio_ring[ring_frames];
static atomic_flag writing = ATOMIC_FLAG_INIT;

static AudioServerPlugInDriverInterface interface;
static AudioServerPlugInDriverInterface *driver_ptr = &interface;
static _Atomic ULONG references;

__attribute__((visibility("default")))
void *IScreenAudioPlugInFactory(CFAllocatorRef allocator, CFUUIDRef requested_type);

static ULONG add_ref(void *driver)
{
    if (driver != &driver_ptr) return 0;
    ULONG n = atomic_load(&references);
    while (n != UINT32_MAX && !atomic_compare_exchange_weak(&references, &n, n + 1)) {}
    return n == UINT32_MAX ? n : n + 1;
}

static ULONG release(void *driver)
{
    if (driver != &driver_ptr) return 0;
    ULONG n = atomic_load(&references);
    while (n != 0 && !atomic_compare_exchange_weak(&references, &n, n - 1)) {}
    return n == 0 ? 0 : n - 1;
}

static HRESULT query_interface(void *driver, REFIID iid, LPVOID *out)
{
    if (out == NULL) return E_POINTER;
    *out = NULL;
    if (driver != &driver_ptr) return E_NOINTERFACE;
    const CFUUIDBytes unknown = CFUUIDGetUUIDBytes(IUnknownUUID);
    const CFUUIDBytes audio = CFUUIDGetUUIDBytes(kAudioServerPlugInDriverInterfaceUUID);
    if (memcmp(&iid, &unknown, sizeof(iid)) != 0 && memcmp(&iid, &audio, sizeof(iid)) != 0)
        return E_NOINTERFACE;
    add_ref(driver);
    *out = driver;
    return S_OK;
}

void *IScreenAudioPlugInFactory(CFAllocatorRef allocator, CFUUIDRef requested_type)
{
    (void)allocator;
    if (requested_type == NULL || !CFEqual(requested_type, kAudioServerPlugInTypeUUID)) return NULL;
    add_ref(&driver_ptr);
    return &driver_ptr;
}

static OSStatus initialize(AudioServerPlugInDriverRef driver, AudioServerPlugInHostRef host)
{
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    if (host == NULL) return kAudioHardwareIllegalOperationError;
    pthread_mutex_lock(&control_lock);
    OSStatus result = noErr;
    if (!atomic_load_explicit(&initialized, memory_order_relaxed)) {
        mach_timebase_info_data_t base;
        if (mach_timebase_info(&base) != KERN_SUCCESS || base.numer == 0 || base.denom == 0) {
            result = kAudioHardwareUnspecifiedError;
        } else {
            ticks_numerator = (UInt64)base.denom * 1000000000;
            ticks_denominator = (UInt64)base.numer * sample_rate;
            /* Touch the static ring's pages before the first real-time callback. */
            for (size_t i = 0; i < ring_frames; ++i)
                atomic_store_explicit(&audio_ring[i].revision, 0, memory_order_relaxed);
            epoch = mach_absolute_time();
            server = host;
            atomic_store_explicit(&initialized, true, memory_order_release);
        }
    } else if (server != host) {
        result = kAudioHardwareIllegalOperationError;
    }
    pthread_mutex_unlock(&control_lock);
    return result;
}

static struct device *find_device(AudioObjectID object)
{
    if (object == input_device) return &mic;
    if (object == feed_device) return &feed;
    return NULL;
}

static OSStatus create_device(AudioServerPlugInDriverRef driver, CFDictionaryRef description,
                              const AudioServerPlugInClientInfo *client, AudioObjectID *out)
{
    (void)description;
    (void)client;
    if (out) *out = kAudioObjectUnknown;
    return driver == &driver_ptr ? kAudioHardwareUnsupportedOperationError : kAudioHardwareBadObjectError;
}

static OSStatus destroy_device(AudioServerPlugInDriverRef driver, AudioObjectID object)
{
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    return find_device(object) ? kAudioHardwareUnsupportedOperationError : kAudioHardwareBadDeviceError;
}

static OSStatus configuration_change(AudioServerPlugInDriverRef driver, AudioObjectID object,
                                     UInt64 action, void *info)
{
    (void)action;
    (void)info;
    return destroy_device(driver, object); /* no mutable IO configuration */
}

static struct client **find_client(struct device *device, UInt32 id)
{
    struct client **link = &device->clients;
    while (*link && (*link)->id != id) link = &(*link)->next;
    return link;
}

static OSStatus add_client(AudioServerPlugInDriverRef driver, AudioObjectID object,
                           const AudioServerPlugInClientInfo *info)
{
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    struct device *device = find_device(object);
    if (!device) return kAudioHardwareBadDeviceError;
    if (info == NULL || info->mClientID == kAudioServerPlugInHostClientID)
        return kAudioHardwareIllegalOperationError;
    /* Only the ID is needed; no host-owned pointer escapes this call. */
    struct client *entry = malloc(sizeof(*entry));
    if (!entry) return kAudioHardwareUnspecifiedError;
    *entry = (struct client){.id = info->mClientID};
    pthread_mutex_lock(&control_lock);
    struct client **link = find_client(device, entry->id);
    bool duplicate = *link != NULL;
    if (!duplicate) *link = entry;
    pthread_mutex_unlock(&control_lock);
    if (duplicate) free(entry);
    return duplicate ? kAudioHardwareIllegalOperationError : noErr;
}

static void notify_running(AudioObjectID object)
{
    /* A host callback can re-enter property lookup; never hold control_lock here. */
    if (atomic_load_explicit(&initialized, memory_order_acquire) && server->PropertiesChanged) {
        const AudioObjectPropertyAddress address = {kAudioDevicePropertyDeviceIsRunning,
            kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
        server->PropertiesChanged(server, object, 1, &address);
    }
}

/* Called with control_lock held and only for a running client. */
static bool stop_client(struct device *device, struct client *entry)
{
    entry->running = false;
    const unsigned int remaining = atomic_load(&device->running) - 1;
    if (device == &feed && remaining == 0) atomic_store(&feed_session, 0);
    atomic_store(&device->running, remaining);
    return remaining == 0;
}

static OSStatus remove_client(AudioServerPlugInDriverRef driver, AudioObjectID object,
                              const AudioServerPlugInClientInfo *info)
{
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    struct device *device = find_device(object);
    if (!device) return kAudioHardwareBadDeviceError;
    if (info == NULL) return kAudioHardwareIllegalOperationError;
    pthread_mutex_lock(&control_lock);
    struct client **link = find_client(device, info->mClientID);
    struct client *entry = *link;
    bool changed = false;
    if (entry) {
        changed = entry->running && stop_client(device, entry);
        *link = entry->next;
    }
    pthread_mutex_unlock(&control_lock);
    if (!entry) return kAudioHardwareIllegalOperationError;
    free(entry);
    if (changed) notify_running(object);
    return noErr;
}

static OSStatus start_io(AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client)
{
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    struct device *device = find_device(object);
    if (!device) return kAudioHardwareBadDeviceError;
    if (!atomic_load_explicit(&initialized, memory_order_acquire))
        return kAudioHardwareNotReadyError;
    pthread_mutex_lock(&control_lock);
    struct client *entry = *find_client(device, client);
    OSStatus result = noErr;
    bool changed = false;
    if (!entry) {
        result = kAudioHardwareIllegalOperationError;
    } else if (!entry->running) {
        const unsigned int count = atomic_load(&device->running);
        if (count == UINT_MAX || (device == &feed && count == 0 && next_session == UINT64_MAX)) {
            result = kAudioHardwareIllegalOperationError;
        } else {
            entry->running = true;
            changed = count == 0;
            if (device == &feed && changed) {
                atomic_store(&feed_start_frame, frame_at_host_time(mach_absolute_time(), false));
                atomic_store(&feed_session, ++next_session);
            }
            atomic_store(&device->running, count + 1);
        }
    }
    pthread_mutex_unlock(&control_lock);
    if (changed) notify_running(object);
    return result;
}

static OSStatus stop_io(AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client)
{
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    struct device *device = find_device(object);
    if (!device) return kAudioHardwareBadDeviceError;
    pthread_mutex_lock(&control_lock);
    struct client *entry = *find_client(device, client);
    bool running = entry && entry->running;
    bool changed = running && stop_client(device, entry);
    pthread_mutex_unlock(&control_lock);
    if (changed) notify_running(object);
    return running ? noErr : kAudioHardwareIllegalOperationError;
}

static const AudioStreamBasicDescription mono_pcm = {
    .mSampleRate = sample_rate, .mFormatID = kAudioFormatLinearPCM,
    .mFormatFlags = kAudioFormatFlagsNativeFloatPacked,
    .mBytesPerPacket = sizeof(Float32), .mFramesPerPacket = 1,
    .mBytesPerFrame = sizeof(Float32), .mChannelsPerFrame = 1, .mBitsPerChannel = 32
};

/* Get/Size/Has all use the same selector, scope and element dispatch. */
struct property {
    enum { absent, fixed, id_array, array, cf_string } kind;
    UInt32 size;
    union {
        UInt32 u32;
        AudioObjectID ids[2];
        Float64 f64;
        CFStringRef string;
        AudioValueRange range;
        AudioStreamBasicDescription format;
        AudioStreamRangedDescription ranged;
        AudioBufferList buffers;
        AudioChannelLayout layout;
    } data;
};

static struct property u32(UInt32 n)
{
    return (struct property){fixed, sizeof(n), {.u32 = n}};
}

static struct property string(CFStringRef s)
{
    return (struct property){cf_string, sizeof(s), {.string = s}};
}

static struct property id_list(AudioObjectID item)
{
    return (struct property){id_array, item == kAudioObjectUnknown ? 0 : sizeof(item), {.ids = {item}}};
}

static struct property plugin_property(AudioObjectPropertySelector selector)
{
    switch (selector) {
        case kAudioObjectPropertyClass: return u32(kAudioPlugInClassID);
        case kAudioObjectPropertyOwner: return u32(kAudioObjectSystemObject);
        case kAudioObjectPropertyName:
        case kAudioObjectPropertyManufacturer: return string(CFSTR("iScreen"));
        case kAudioPlugInPropertyBundleID: return string(BUNDLE_ID);
        case kAudioPlugInPropertyResourceBundle: return string(CFSTR(""));
        case kAudioObjectPropertyOwnedObjects:
        case kAudioPlugInPropertyDeviceList:
            /* Publish both to the host. IsHidden keeps the feed out of the
             * system's normal device list, not out of the host object graph. */
            return (struct property){id_array, 2 * sizeof(AudioObjectID), {.ids = {input_device, feed_device}}};
        case kAudioPlugInPropertyTranslateUIDToDevice: return u32(kAudioObjectUnknown);
        case kAudioPlugInPropertyBoxList:
        case kAudioPlugInPropertyClockDeviceList: return id_list(kAudioObjectUnknown);
        default: return (struct property){0};
    }
}

static struct property device_property(AudioObjectID object, struct device *device,
                                       AudioObjectPropertySelector selector, AudioObjectPropertyScope scope)
{
    const bool input = device == &mic;
    const bool global = scope == kAudioObjectPropertyScopeGlobal;
    const bool directional = scope == kAudioObjectPropertyScopeInput || scope == kAudioObjectPropertyScopeOutput;
    if (global || directional) {
        switch (selector) {
            case kAudioDevicePropertyStreams:
                return id_list(global || scope == device->scope ? device->stream : kAudioObjectUnknown);
            case kAudioObjectPropertyControlList: return id_list(kAudioObjectUnknown);
            case kAudioDevicePropertyDeviceCanBeDefaultDevice:
                /* Sound settings lists eligible default devices. Only the
                 * public microphone may be selected, and only for input. */
                return u32(input && scope == kAudioObjectPropertyScopeInput);
            case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice: return u32(0);
            default: break;
        }
    }
    if (directional) {
        switch (selector) {
            case kAudioDevicePropertyLatency: return u32(input && scope == device->scope ? input_delay : 0);
            case kAudioDevicePropertySafetyOffset: return u32(0);
            case kAudioDevicePropertyStreamConfiguration: {
                const UInt32 n = scope == device->scope ? 1 : 0;
                return (struct property){fixed, offsetof(AudioBufferList, mBuffers) + n * sizeof(AudioBuffer),
                                         {.buffers = {.mNumberBuffers = n, .mBuffers = {{1, 0, NULL}}}}};
            }
            case kAudioDevicePropertyPreferredChannelLayout:
                if (scope == device->scope)
                    return (struct property){fixed, offsetof(AudioChannelLayout, mChannelDescriptions),
                                             {.layout = {.mChannelLayoutTag = kAudioChannelLayoutTag_Mono}}};
                break;
            default: break;
        }
    }
    if (!global) return (struct property){0};
    switch (selector) {
        case kAudioObjectPropertyClass: return u32(kAudioDeviceClassID);
        case kAudioObjectPropertyOwner: return u32(kAudioObjectPlugInObject);
        case kAudioObjectPropertyName: return string(input ? INPUT_NAME : FEED_NAME);
        case kAudioObjectPropertyManufacturer: return string(CFSTR("iScreen"));
        case kAudioObjectPropertyOwnedObjects: return id_list(device->stream);
        case kAudioDevicePropertyDeviceUID: return string(input ? INPUT_UID : FEED_UID);
        case kAudioDevicePropertyModelUID: return string(input ? INPUT_UID : FEED_UID);
        case kAudioDevicePropertyTransportType: return u32(kAudioDeviceTransportTypeVirtual);
        case kAudioDevicePropertyRelatedDevices: return id_list(object);
        case kAudioDevicePropertyClockDomain: return u32('iScr'); /* one shared nonzero domain */
        case kAudioDevicePropertyDeviceIsAlive: return u32(1);
        case kAudioDevicePropertyDeviceIsRunning: return u32(atomic_load(&device->running) != 0);
        case kAudioDevicePropertyIsHidden: return u32(!input);
        case kAudioDevicePropertyZeroTimeStampPeriod: return u32(timestamp_period);
        case kAudioDevicePropertyClockAlgorithm: return u32(kAudioDeviceClockAlgorithmRaw);
        case kAudioDevicePropertyClockIsStable: return u32(1);
        case kAudioDevicePropertyNominalSampleRate:
            return (struct property){fixed, sizeof(Float64), {.f64 = sample_rate}};
        case kAudioDevicePropertyAvailableNominalSampleRates:
            return (struct property){array, sizeof(AudioValueRange), {.range = {sample_rate, sample_rate}}};
        default: return (struct property){0};
    }
}

static struct property stream_property(AudioObjectID stream, AudioObjectPropertySelector selector)
{
    const bool input = stream == input_stream;
    switch (selector) {
        case kAudioObjectPropertyClass: return u32(kAudioStreamClassID);
        case kAudioObjectPropertyOwner: return u32(input ? input_device : feed_device);
        case kAudioObjectPropertyName: return string(input ? INPUT_NAME : FEED_NAME);
        case kAudioObjectPropertyOwnedObjects: return id_list(kAudioObjectUnknown);
        case kAudioStreamPropertyIsActive: return u32(1);
        case kAudioStreamPropertyDirection: return u32(input);
        case kAudioStreamPropertyTerminalType:
            return u32(input ? kAudioStreamTerminalTypeMicrophone : kAudioStreamTerminalTypeLine);
        case kAudioStreamPropertyStartingChannel: return u32(1);
        case kAudioStreamPropertyLatency: return u32(0); /* delay reported by the mic device */
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat:
            return (struct property){fixed, sizeof(mono_pcm), {.format = mono_pcm}};
        case kAudioStreamPropertyAvailableVirtualFormats:
        case kAudioStreamPropertyAvailablePhysicalFormats:
            return (struct property){array, sizeof(AudioStreamRangedDescription),
                                     {.ranged = {mono_pcm, {sample_rate, sample_rate}}}};
        default: return (struct property){0};
    }
}

static OSStatus lookup(AudioServerPlugInDriverRef driver, AudioObjectID object,
                       const AudioObjectPropertyAddress *address, struct property *out)
{
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    struct device *device = find_device(object);
    const bool stream = object == input_stream || object == feed_stream;
    if (object != kAudioObjectPlugInObject && !device && !stream) return kAudioHardwareBadObjectError;
    if (address == NULL) return kAudioHardwareIllegalOperationError;
    if (address->mElement != kAudioObjectPropertyElementMain) return kAudioHardwareUnknownPropertyError;
    if (address->mScope == kAudioObjectPropertyScopeGlobal &&
        address->mSelector == kAudioObjectPropertyBaseClass) {
        *out = u32(kAudioObjectClassID);
    } else if (device) {
        *out = device_property(object, device, address->mSelector, address->mScope);
    } else if (address->mScope != kAudioObjectPropertyScopeGlobal) {
        return kAudioHardwareUnknownPropertyError;
    } else if (stream) {
        *out = stream_property(object, address->mSelector);
    } else {
        *out = plugin_property(address->mSelector);
    }
    return out->kind == absent ? kAudioHardwareUnknownPropertyError : noErr;
}

static Boolean has_property(AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t process,
                            const AudioObjectPropertyAddress *address)
{
    (void)process;
    struct property p;
    return lookup(driver, object, address, &p) == noErr;
}

static OSStatus is_settable(AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t process,
                            const AudioObjectPropertyAddress *address, Boolean *out)
{
    (void)process;
    if (out == NULL) return kAudioHardwareIllegalOperationError;
    *out = false;
    struct property p;
    return lookup(driver, object, address, &p);
}

static OSStatus qualify(AudioObjectID object, AudioObjectPropertySelector selector,
                        UInt32 size, const void *qualifier, bool getting_value, struct property *p)
{
    if (selector == kAudioPlugInPropertyTranslateUIDToDevice) {
        CFStringRef uid;
        if (!getting_value && size == 0) return noErr; /* fixed result size */
        if (size != sizeof(uid)) return kAudioHardwareBadPropertySizeError;
        if (qualifier == NULL) return kAudioHardwareIllegalOperationError;
        memcpy(&uid, qualifier, sizeof(uid));
        if (uid == NULL || CFGetTypeID(uid) != CFStringGetTypeID()) return kAudioHardwareIllegalOperationError;
        if (CFEqual(uid, INPUT_UID)) p->data.u32 = input_device;
        else if (CFEqual(uid, FEED_UID)) p->data.u32 = feed_device;
    } else if (selector == kAudioObjectPropertyOwnedObjects && size != 0) {
        if (size % sizeof(AudioClassID) != 0) return kAudioHardwareBadPropertySizeError;
        if (qualifier == NULL) return kAudioHardwareIllegalOperationError;
        if (p->size != 0) {
            const AudioClassID child = object == kAudioObjectPlugInObject ? kAudioDeviceClassID : kAudioStreamClassID;
            const unsigned char *bytes = qualifier;
            for (size_t i = 0; i < size; i += sizeof(AudioClassID)) {
                AudioClassID filter;
                memcpy(&filter, bytes + i, sizeof(filter));
                if (filter == child || filter == kAudioObjectClassID) return noErr;
            }
            p->size = 0;
        }
    } else if (size != 0) {
        return kAudioHardwareBadPropertySizeError;
    }
    return noErr;
}

static OSStatus get_size(AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t process,
                         const AudioObjectPropertyAddress *address, UInt32 qualifier_size,
                         const void *qualifier, UInt32 *out_size)
{
    (void)process;
    if (out_size == NULL) return kAudioHardwareIllegalOperationError;
    *out_size = 0;
    struct property p;
    OSStatus result = lookup(driver, object, address, &p);
    if (result != noErr) return result;
    result = qualify(object, address->mSelector, qualifier_size, qualifier, false, &p);
    if (result == noErr) *out_size = p.size;
    return result;
}

static OSStatus get_data(AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t process,
                         const AudioObjectPropertyAddress *address, UInt32 qualifier_size,
                         const void *qualifier, UInt32 capacity, UInt32 *out_size, void *out)
{
    (void)process;
    if (out_size == NULL) return kAudioHardwareIllegalOperationError;
    *out_size = 0;
    struct property p;
    OSStatus result = lookup(driver, object, address, &p);
    if (result != noErr) return result;
    result = qualify(object, address->mSelector, qualifier_size, qualifier, true, &p);
    if (result != noErr) return result;
    if (capacity < p.size) {
        if (p.kind == id_array) p.size = capacity / sizeof(AudioObjectID) * sizeof(AudioObjectID);
        else if (p.kind == array) p.size = 0; /* only one range; never copy a partial item */
        else return kAudioHardwareBadPropertySizeError;
    }
    if (p.size != 0) {
        if (out == NULL) return kAudioHardwareIllegalOperationError;
        if (p.kind == cf_string) CFRetain(p.data.string);
        memcpy(out, &p.data, p.size);
    }
    *out_size = p.size;
    return noErr;
}

static OSStatus set_data(AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t process,
                         const AudioObjectPropertyAddress *address, UInt32 qualifier_size,
                         const void *qualifier, UInt32 size, const void *data)
{
    (void)process;
    (void)qualifier_size;
    (void)qualifier;
    (void)size;
    (void)data;
    struct property p;
    OSStatus result = lookup(driver, object, address, &p);
    return result == noErr ? kAudioHardwareIllegalOperationError : result;
}

/* Both endpoints share this epoch and rational mach-tick rate; stopping an endpoint
 * does not reset the clock or shift the sample times of the other endpoint. */
static UInt64 frame_at_host_time(UInt64 host, bool nearest)
{
    if (host < epoch) return 0;
    __uint128_t scaled = (__uint128_t)(host - epoch) * ticks_denominator;
    if (nearest) scaled += ticks_numerator / 2;
    const __uint128_t frames = scaled / ticks_numerator;
    return frames > UINT64_MAX ? UINT64_MAX : (UInt64)frames;
}

static OSStatus zero_timestamp(AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client,
                              Float64 *sample, UInt64 *host, UInt64 *seed)
{
    (void)client;
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    if (!find_device(object)) return kAudioHardwareBadDeviceError;
    if (sample == NULL || host == NULL || seed == NULL) return kAudioHardwareIllegalOperationError;
    if (!atomic_load_explicit(&initialized, memory_order_acquire)) return kAudioHardwareNotReadyError;
    const UInt64 frame = frame_at_host_time(mach_absolute_time(), false) / timestamp_period * timestamp_period;
    const __uint128_t offset = ((__uint128_t)frame * ticks_numerator + ticks_denominator - 1) / ticks_denominator;
    *sample = (Float64)frame;
    *host = epoch + (UInt64)offset;
    *seed = 1;
    return noErr;
}

static OSStatus will_do(AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client,
                        UInt32 operation, Boolean *will, Boolean *in_place)
{
    (void)client;
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    struct device *device = find_device(object);
    if (!device) return kAudioHardwareBadDeviceError;
    if (will == NULL || in_place == NULL) return kAudioHardwareIllegalOperationError;
    *will = operation == device->operation;
    *in_place = *will;
    return noErr;
}

static OSStatus io_boundary(AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client,
                            UInt32 operation, UInt32 frames, const AudioServerPlugInIOCycleInfo *cycle)
{
    (void)client;
    (void)operation;
    (void)frames;
    (void)cycle;
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    return find_device(object) ? noErr : kAudioHardwareBadDeviceError;
}

static bool cycle_frame(const AudioTimeStamp *stamp, UInt64 *frame)
{
    /* HAL supplies positions on the device timeline. A host-time-only stamp can
     * be put on the same timeline using the shared epoch. */
    if ((stamp->mFlags & kAudioTimeStampSampleTimeValid) != 0) {
        const Float64 value = stamp->mSampleTime;
        if (!(value >= 0 && value < 0x1p53)) return false;
        const UInt64 whole = (UInt64)value;
        *frame = whole + (value - (Float64)whole >= 0.5);
    } else if ((stamp->mFlags & kAudioTimeStampHostTimeValid) != 0 && stamp->mHostTime >= epoch) {
        *frame = frame_at_host_time(stamp->mHostTime, true);
    } else {
        return false;
    }
    return true;
}

static void write_mix(const unsigned char *buffer, UInt32 frames, UInt64 first, UInt64 now, UInt64 session)
{
    /* Only visit the bounded ring window, even if HAL supplies a larger operation.
     * Never discard the useful prefix because the block ends beyond that window. */
    const UInt64 oldest = now >= write_lateness ? now - write_lateness + 1 : 0;
    const UInt64 newest = now > UINT64_MAX - future_frames ? UINT64_MAX : now + future_frames;
    if (first > newest) return;
    const UInt64 begin = first < oldest ? oldest - first : 0;
    const UInt64 end = newest - first < frames - 1 ? newest - first + 1 : frames;
    if (begin >= end) return;
    /* HAL supplies the device-wide mix, not one block per output client. Do not
     * wait even if callbacks overlap at a device/engine transition. */
    if (atomic_flag_test_and_set_explicit(&writing, memory_order_acquire)) return;
    const UInt64 start = atomic_load(&feed_start_frame);
    if (atomic_load(&feed_session) == session) {
        for (UInt64 i = begin; i < end; ++i) {
            const UInt64 frame = first + i;
            if (frame < start) continue;
            struct slot *s = &audio_ring[frame & (ring_frames - 1)];
            if (atomic_load_explicit(&s->session, memory_order_relaxed) == session &&
                atomic_load_explicit(&s->frame, memory_order_relaxed) == frame) continue;
            unsigned int bits;
            memcpy(&bits, buffer + i * sizeof(Float32), sizeof(bits));
            if ((bits & 0x7f800000U) == 0x7f800000U) bits = 0; /* silence non-finite PCM */
            const unsigned long long revision = atomic_load_explicit(&s->revision, memory_order_relaxed);
            atomic_store(&s->revision, revision + 1);
            atomic_store(&s->bits, bits);
            atomic_store(&s->frame, frame);
            atomic_store(&s->session, session);
            atomic_store(&s->revision, revision + 2);
        }
    }
    atomic_flag_clear_explicit(&writing, memory_order_release);
}

static unsigned int read_sample(UInt64 frame, UInt64 session)
{
    const struct slot *s = &audio_ring[frame & (ring_frames - 1)];
    const unsigned long long revision = atomic_load(&s->revision);
    if ((revision & 1) != 0 || atomic_load(&s->session) != session || atomic_load(&s->frame) != frame) return 0;
    const unsigned int bits = atomic_load(&s->bits);
    return atomic_load(&s->revision) == revision ? bits : 0;
}

static void read_input(unsigned char *buffer, UInt32 frames, UInt64 first, UInt64 now, UInt64 session)
{
    for (UInt32 i = 0; i < frames; ++i) {
        const UInt64 time = first + i;
        if (time < input_delay) continue;
        const UInt64 frame = time - input_delay;
        if (frame > now || now - frame < write_lateness || now - frame > history_frames) continue;
        const unsigned int bits = read_sample(frame, session);
        memcpy(buffer + i * sizeof(Float32), &bits, sizeof(bits));
    }
    /* If a stop/restart raced the read, discard any in-flight old-session audio. */
    if (atomic_load(&feed_session) != session) memset(buffer, 0, frames * sizeof(Float32));
}

static OSStatus do_io(AudioServerPlugInDriverRef driver, AudioObjectID object, AudioObjectID stream,
                      UInt32 client, UInt32 operation, UInt32 frames, const AudioServerPlugInIOCycleInfo *cycle,
                      void *main_buffer, void *secondary)
{
    (void)client;
    (void)secondary;
    if (driver != &driver_ptr) return kAudioHardwareBadObjectError;
    struct device *device = find_device(object);
    if (!device) return kAudioHardwareBadDeviceError;
    if (stream != device->stream) return kAudioHardwareBadStreamError;
    if (operation != device->operation) return kAudioHardwareUnsupportedOperationError;
    if (frames > (UINT32_MAX / sizeof(Float32))) return kAudioHardwareBadPropertySizeError;
    if (frames == 0) return noErr;
    if (main_buffer == NULL || cycle == NULL) return kAudioHardwareIllegalOperationError;

    const bool input = device == &mic;
    const UInt64 session = atomic_load(&feed_session);
    if (input) memset(main_buffer, 0, frames * sizeof(Float32));
    if (session == 0 || (input && atomic_load(&mic.running) == 0)) return noErr;
    if (!atomic_load_explicit(&initialized, memory_order_acquire)) return kAudioHardwareNotReadyError;
    UInt64 first;
    if (!cycle_frame(input ? &cycle->mInputTime : &cycle->mOutputTime, &first) ||
        first > UINT64_MAX - (frames - 1)) return noErr;
    const UInt64 now = frame_at_host_time(mach_absolute_time(), false);
    if (input) read_input(main_buffer, frames, first, now, session);
    else write_mix(main_buffer, frames, first, now, session);
    return noErr;
}

static AudioServerPlugInDriverInterface interface = {
    .QueryInterface = query_interface, .AddRef = add_ref, .Release = release,
    .Initialize = initialize, .CreateDevice = create_device, .DestroyDevice = destroy_device,
    .AddDeviceClient = add_client, .RemoveDeviceClient = remove_client,
    .PerformDeviceConfigurationChange = configuration_change,
    .AbortDeviceConfigurationChange = configuration_change,
    .HasProperty = has_property, .IsPropertySettable = is_settable,
    .GetPropertyDataSize = get_size, .GetPropertyData = get_data, .SetPropertyData = set_data,
    .StartIO = start_io, .StopIO = stop_io, .GetZeroTimeStamp = zero_timestamp,
    .WillDoIOOperation = will_do, .BeginIOOperation = io_boundary,
    .DoIOOperation = do_io, .EndIOOperation = io_boundary
};
