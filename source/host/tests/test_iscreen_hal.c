/* Fake AudioServerPlugIn host; no HAL client calls or installed driver needed.
 * Compile both this file and IScreenAudioPlugIn.c with
 * -Dmach_absolute_time=iscreen_test_mach_time -framework CoreFoundation -pthread . */
#include <CoreAudio/AudioHardware.h>
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <assert.h>
#include <mach/mach_time.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *IScreenAudioPlugInFactory(CFAllocatorRef allocator, CFUUIDRef requested_type);

static AudioServerPlugInDriverRef driver;
static AudioObjectID mic, feed, mic_stream, feed_stream;
static UInt32 delay;
static unsigned int notifications;
static atomic_ullong fake_ticks = 1000000000;
static UInt64 epoch;
static mach_timebase_info_data_t base;

UInt64 mach_absolute_time(void)
{
    return atomic_load(&fake_ticks);
}

static UInt64 ticks_for_frame(UInt64 frame)
{
    const UInt64 num = (UInt64)base.denom * 1000000000;
    const UInt64 den = (UInt64)base.numer * 48000;
    return epoch + (UInt64)(((__uint128_t)frame * num + den - 1) / den);
}

static AudioObjectPropertyAddress address(AudioObjectPropertySelector selector, AudioObjectPropertyScope scope)
{
    return (AudioObjectPropertyAddress){selector, scope, kAudioObjectPropertyElementMain};
}

#define GLOBAL kAudioObjectPropertyScopeGlobal
#define INPUT kAudioObjectPropertyScopeInput
#define OUTPUT kAudioObjectPropertyScopeOutput
#define PLUGIN kAudioObjectPlugInObject

static UInt32 get(AudioObjectID object, AudioObjectPropertySelector selector, AudioObjectPropertyScope scope,
                  UInt32 qsize, const void *qualifier, UInt32 capacity, void *out)
{
    AudioObjectPropertyAddress a = address(selector, scope);
    UInt32 used = UINT32_MAX;
    assert((*driver)->HasProperty(driver, object, 0, &a));
    assert((*driver)->GetPropertyData(driver, object, 0, &a, qsize, qualifier, capacity, &used, out) == noErr);
    return used;
}

static UInt32 get_u32(AudioObjectID object, AudioObjectPropertySelector selector, AudioObjectPropertyScope scope)
{
    UInt32 value;
    assert(get(object, selector, scope, 0, NULL, sizeof(value), &value) == sizeof(value));
    return value;
}

static void expect_string(AudioObjectID object, AudioObjectPropertySelector selector, CFStringRef expected)
{
    CFStringRef text;
    assert(get(object, selector, GLOBAL, 0, NULL, sizeof(text), &text) == sizeof(text));
    assert(CFEqual(text, expected));
    CFRelease(text);
}

static AudioObjectID translate(CFStringRef uid)
{
    AudioObjectID object;
    assert(get(PLUGIN, kAudioPlugInPropertyTranslateUIDToDevice, GLOBAL, sizeof(uid), &uid,
               sizeof(object), &object) == sizeof(object));
    return object;
}

static OSStatus host_changed(AudioServerPlugInHostRef host, AudioObjectID object, UInt32 count,
                             const AudioObjectPropertyAddress *addresses)
{
    (void)host;
    assert(object == mic || object == feed);
    assert(count == 1 && addresses[0].mSelector == kAudioDevicePropertyDeviceIsRunning);
    assert(addresses[0].mScope == GLOBAL && addresses[0].mElement == kAudioObjectPropertyElementMain);
    assert(get_u32(object, kAudioDevicePropertyDeviceIsRunning, GLOBAL) <= 1);
    ++notifications;
    return noErr;
}

static const AudioServerPlugInHostInterface host = {.PropertiesChanged = host_changed};

static void test_properties(void)
{
    expect_string(PLUGIN, kAudioPlugInPropertyBundleID, CFSTR("dev.iscreen.virtual-mic"));
    const CFStringRef mic_uid = CFSTR("dev.iscreen.virtual-mic.input.v1");
    const CFStringRef feed_uid = CFSTR("dev.iscreen.virtual-mic.feed.v1");
    mic = translate(mic_uid);
    feed = translate(feed_uid);
    assert(mic != kAudioObjectUnknown && feed != kAudioObjectUnknown && mic != feed);
    assert(translate(CFSTR("dev.iscreen.virtual-mic.not-here")) == kAudioObjectUnknown);
    expect_string(mic, kAudioDevicePropertyDeviceUID, mic_uid);
    expect_string(feed, kAudioDevicePropertyDeviceUID, feed_uid);
    expect_string(mic, kAudioObjectPropertyName, CFSTR("iScreen 麦克风"));

    /* The host sees both objects; Core Audio normally filters on IsHidden. */
    AudioObjectID list[2];
    assert(get(PLUGIN, kAudioPlugInPropertyDeviceList, GLOBAL, 0, NULL, sizeof(list), list) == sizeof(list));
    assert(list[0] == mic && list[1] == feed);
    assert(get(PLUGIN, kAudioPlugInPropertyDeviceList, GLOBAL, 0, NULL, sizeof(list[0]) + 1, list) == sizeof(list[0]));
    AudioClassID filters[] = {kAudioControlClassID, kAudioDeviceClassID};
    assert(get(PLUGIN, kAudioObjectPropertyOwnedObjects, GLOBAL, sizeof(filters), filters, sizeof(list), list) == sizeof(list));
    assert(get(PLUGIN, kAudioObjectPropertyOwnedObjects, GLOBAL, sizeof(filters[0]), filters, 0, NULL) == 0);

    for (unsigned int is_input = 0; is_input <= 1; ++is_input) {
        const AudioObjectID device = is_input ? mic : feed;
        const AudioObjectPropertyScope direction = is_input ? INPUT : OUTPUT;
        const AudioObjectPropertyScope other = is_input ? OUTPUT : INPUT;
        assert(get_u32(device, kAudioDevicePropertyDeviceIsAlive, GLOBAL) == 1);
        assert(get_u32(device, kAudioDevicePropertyTransportType, GLOBAL) == kAudioDeviceTransportTypeVirtual);
        assert(get_u32(device, kAudioDevicePropertyIsHidden, GLOBAL) == 1 - is_input);
        /* The visible mic must be selectable in Sound settings. The private
         * producer feed must never be a default input or speaker output. */
        assert(get_u32(device, kAudioDevicePropertyDeviceCanBeDefaultDevice, direction) == is_input);
        assert(get_u32(device, kAudioDevicePropertyDeviceCanBeDefaultDevice, other) == 0);
        assert(get_u32(device, kAudioDevicePropertyDeviceCanBeDefaultDevice, GLOBAL) == 0);
        assert(get_u32(device, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, direction) == 0);
        assert(get_u32(device, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, other) == 0);
        assert(get_u32(device, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, GLOBAL) == 0);
        assert(get_u32(device, kAudioDevicePropertyRelatedDevices, GLOBAL) == device);
        const AudioObjectID stream = get_u32(device, kAudioDevicePropertyStreams, direction);
        assert(get_u32(device, kAudioDevicePropertyStreams, GLOBAL) == stream);
        assert(get(device, kAudioDevicePropertyStreams, other, 0, NULL, 0, NULL) == 0);
        assert(get_u32(stream, kAudioObjectPropertyOwner, GLOBAL) == device);
        assert(get_u32(stream, kAudioStreamPropertyDirection, GLOBAL) == is_input);
        if (is_input) mic_stream = stream;
        else feed_stream = stream;

        Float64 rate;
        assert(get(device, kAudioDevicePropertyNominalSampleRate, GLOBAL, 0, NULL, sizeof(rate), &rate) == sizeof(rate));
        assert(rate == 48000);
        AudioStreamBasicDescription format;
        assert(get(stream, kAudioStreamPropertyPhysicalFormat, GLOBAL, 0, NULL, sizeof(format), &format) == sizeof(format));
        assert(format.mSampleRate == 48000 && format.mFormatID == kAudioFormatLinearPCM);
        assert(format.mFormatFlags == kAudioFormatFlagsNativeFloatPacked && format.mBitsPerChannel == 32);
        assert(format.mChannelsPerFrame == 1 && format.mBytesPerFrame == 4 &&
               format.mFramesPerPacket == 1 && format.mBytesPerPacket == 4);
        AudioStreamRangedDescription ranged;
        assert(get(stream, kAudioStreamPropertyAvailableVirtualFormats, GLOBAL, 0, NULL,
                   sizeof(ranged), &ranged) == sizeof(ranged));
        assert(memcmp(&format, &ranged.mFormat, sizeof(format)) == 0);
        assert(ranged.mSampleRateRange.mMinimum == rate && ranged.mSampleRateRange.mMaximum == rate);
        AudioBufferList buffers;
        assert(get(device, kAudioDevicePropertyStreamConfiguration, direction, 0, NULL,
                   sizeof(buffers), &buffers) == sizeof(buffers));
        assert(buffers.mNumberBuffers == 1 && buffers.mBuffers[0].mNumberChannels == 1 &&
               buffers.mBuffers[0].mDataByteSize == 0 && buffers.mBuffers[0].mData == NULL);
        assert(get(device, kAudioDevicePropertyStreamConfiguration, other, 0, NULL,
                   sizeof(buffers), &buffers) == offsetof(AudioBufferList, mBuffers));
        assert(buffers.mNumberBuffers == 0);
    }
    delay = get_u32(mic, kAudioDevicePropertyLatency, INPUT);
    assert(delay >= 4000 && delay <= 4200);
    assert(get_u32(feed, kAudioDevicePropertyLatency, OUTPUT) == 0);

    AudioObjectPropertyAddress a = address(kAudioDevicePropertyNominalSampleRate, GLOBAL);
    UInt32 used = UINT32_MAX;
    Boolean writable = true;
    Float64 rate = 44100;
    assert((*driver)->IsPropertySettable(driver, mic, 0, &a, &writable) == noErr && !writable);
    assert((*driver)->SetPropertyData(driver, mic, 0, &a, 0, NULL, sizeof(rate), &rate) == kAudioHardwareIllegalOperationError);
    assert((*driver)->GetPropertyData(driver, mic, 0, &a, 0, NULL, sizeof(UInt32), &used, &rate) == kAudioHardwareBadPropertySizeError);
    assert(used == 0 && rate == 44100);
    a.mSelector = 'bad!';
    assert(!(*driver)->HasProperty(driver, mic, 0, &a));
    assert((*driver)->GetPropertyDataSize(driver, mic, 0, &a, 0, NULL, &used) == kAudioHardwareUnknownPropertyError);
    assert((*driver)->GetPropertyDataSize(driver, 999, 0, &a, 0, NULL, &used) == kAudioHardwareBadObjectError);
    a = address(kAudioDevicePropertyDeviceUID, OUTPUT);
    assert(!(*driver)->HasProperty(driver, mic, 0, &a));
    a.mScope = GLOBAL;
    a.mElement = 1;
    assert(!(*driver)->HasProperty(driver, mic, 0, &a));

    a = address(kAudioPlugInPropertyTranslateUIDToDevice, GLOBAL);
    AudioObjectID id = 999;
    const CFTypeRef wrong = kCFBooleanTrue;
    assert((*driver)->GetPropertyDataSize(driver, PLUGIN, 0, &a, 0, NULL, &used) == noErr && used == sizeof(id));
    assert((*driver)->GetPropertyData(driver, PLUGIN, 0, &a, 0, NULL, sizeof(id), &used, &id) == kAudioHardwareBadPropertySizeError);
    assert((*driver)->GetPropertyData(driver, PLUGIN, 0, &a, sizeof(wrong), NULL, sizeof(id), &used, &id) == kAudioHardwareIllegalOperationError);
    assert((*driver)->GetPropertyData(driver, PLUGIN, 0, &a, sizeof(wrong), &wrong, sizeof(id), &used, &id) == kAudioHardwareIllegalOperationError);
    assert(id == 999);
}

static void test_clock(void)
{
    UInt64 host_time, seed, feed_host, feed_seed;
    Float64 mic_sample, feed_sample;
    assert(get_u32(mic, kAudioDevicePropertyClockDomain, GLOBAL) != 0);
    assert(get_u32(mic, kAudioDevicePropertyClockDomain, GLOBAL) == get_u32(feed, kAudioDevicePropertyClockDomain, GLOBAL));
    const UInt32 period = get_u32(mic, kAudioDevicePropertyZeroTimeStampPeriod, GLOBAL);
    assert(period >= 10923 && period == get_u32(feed, kAudioDevicePropertyZeroTimeStampPeriod, GLOBAL));
    atomic_store(&fake_ticks, ticks_for_frame((UInt64)period * 3 + 173));
    assert((*driver)->GetZeroTimeStamp(driver, mic, 0, &mic_sample, &host_time, &seed) == noErr);
    assert((*driver)->GetZeroTimeStamp(driver, feed, 0, &feed_sample, &feed_host, &feed_seed) == noErr);
    assert(mic_sample == period * 3 && host_time == ticks_for_frame(period * 3));
    assert(mic_sample == feed_sample && host_time == feed_host && seed == feed_seed);
    atomic_store(&fake_ticks, ticks_for_frame((UInt64)period * 4 + 12));
    assert((*driver)->GetZeroTimeStamp(driver, feed, 0, &feed_sample, &feed_host, &feed_seed) == noErr);
    assert(feed_sample - mic_sample == period && feed_host > host_time && feed_seed == seed);
}

#define READ kAudioServerPlugInIOOperationReadInput
#define WRITE kAudioServerPlugInIOOperationWriteMix

static OSStatus transfer(bool input, UInt32 client, AudioTimeStamp stamp, float *samples, UInt32 count)
{
    /* Set only the stamp expected for this direction. */
    const AudioServerPlugInIOCycleInfo cycle = input ? (AudioServerPlugInIOCycleInfo){.mInputTime = stamp}
                                                   : (AudioServerPlugInIOCycleInfo){.mOutputTime = stamp};
    return (*driver)->DoIOOperation(driver, input ? mic : feed, input ? mic_stream : feed_stream,
                                    client, input ? READ : WRITE, count, &cycle, samples, NULL);
}

static AudioTimeStamp at_sample(UInt64 sample)
{
    return (AudioTimeStamp){.mSampleTime = (Float64)sample, .mFlags = kAudioTimeStampSampleTimeValid};
}

struct capture {
    UInt32 client;
    AudioTimeStamp stamp;
    float values[8];
};

static void *capture(void *context)
{
    struct capture *read = context;
    assert(transfer(true, read->client, read->stamp, read->values, 8) == noErr);
    return NULL;
}

static void silent_read(AudioTimeStamp stamp)
{
    float values[] = {1, 2, 3, 4};
    assert(transfer(true, 11, stamp, values, 4) == noErr);
    for (size_t i = 0; i < 4; ++i) assert(values[i] == 0);
}

static void test_audio(void)
{
    const AudioServerPlugInClientInfo reader1 = {.mClientID = 11}, reader2 = {.mClientID = 12};
    const AudioServerPlugInClientInfo writer = {.mClientID = 21};
    assert((*driver)->AddDeviceClient(driver, mic, &reader1) == noErr);
    assert((*driver)->AddDeviceClient(driver, mic, &reader2) == noErr);
    assert((*driver)->AddDeviceClient(driver, feed, &writer) == noErr);
    Boolean will, in_place;
    assert((*driver)->WillDoIOOperation(driver, mic, 11, READ, &will, &in_place) == noErr && will && in_place);
    assert((*driver)->WillDoIOOperation(driver, mic, 11, WRITE, &will, &in_place) == noErr && !will);
    assert((*driver)->WillDoIOOperation(driver, feed, 21, WRITE, &will, &in_place) == noErr && will && in_place);
    assert((*driver)->StartIO(driver, mic, 999) == kAudioHardwareIllegalOperationError);
    assert((*driver)->StartIO(driver, mic, 11) == noErr);
    assert((*driver)->StartIO(driver, mic, 12) == noErr);
    assert(notifications == 1 && get_u32(mic, kAudioDevicePropertyDeviceIsRunning, GLOBAL) == 1);

    UInt64 first = 100256;
    atomic_store(&fake_ticks, ticks_for_frame(100000));
    silent_read(at_sample(first + delay));
    assert((*driver)->StartIO(driver, feed, 21) == noErr);
    float waveform[] = {0.25f, 0.5f, -0.75f, NAN, -0.25f, 1.0f, 0, 0};
    assert(transfer(false, 21, at_sample(first), waveform, 6) == noErr);
    float replacement[] = {1, 1, 1, 1, 1, 1};
    assert(transfer(false, 21, at_sample(first), replacement, 6) == noErr); /* no rewrite */
    atomic_store(&fake_ticks, ticks_for_frame(first + delay + 256));
    struct capture r1 = {.client = 11, .stamp = at_sample(first + delay - 1)};
    struct capture r2 = {.client = 12, .stamp = {.mFlags = kAudioTimeStampHostTimeValid,
                                               .mHostTime = ticks_for_frame(first + delay - 1)}};
    pthread_t t1, t2;
    assert(pthread_create(&t1, NULL, capture, &r1) == 0);
    assert(pthread_create(&t2, NULL, capture, &r2) == 0);
    assert(pthread_join(t1, NULL) == 0 && pthread_join(t2, NULL) == 0);
    const float expected[] = {0, 0.25f, 0.5f, -0.75f, 0, -0.25f, 1.0f, 0};
    assert(memcmp(r1.values, expected, sizeof(expected)) == 0);
    assert(memcmp(r1.values, r2.values, sizeof(expected)) == 0);
    assert(transfer(false, 21, at_sample(first - 8), waveform, 8) == noErr);
    silent_read(at_sample(first + delay - 8)); /* a late packet cannot repopulate observed silence */
    assert((*driver)->StopIO(driver, mic, 11) == noErr);
    assert(notifications == 2 && get_u32(mic, kAudioDevicePropertyDeviceIsRunning, GLOBAL) == 1);
    memset(r2.values, 0, sizeof(r2.values));
    capture(&r2);
    assert(memcmp(r2.values, expected, sizeof(expected)) == 0);
    assert((*driver)->StartIO(driver, mic, 11) == noErr);
    silent_read((AudioTimeStamp){.mSampleTime = INFINITY, .mFlags = kAudioTimeStampSampleTimeValid});
    silent_read((AudioTimeStamp){.mSampleTime = -1, .mFlags = kAudioTimeStampSampleTimeValid});
    silent_read((AudioTimeStamp){0});

    AudioServerPlugInIOCycleInfo cycle = {.mInputTime = r1.stamp};
    float canary = 81;
    assert((*driver)->DoIOOperation(driver, mic, feed_stream, 11, READ, 1, &cycle, &canary, NULL) == kAudioHardwareBadStreamError);
    assert((*driver)->DoIOOperation(driver, mic, mic_stream, 11, WRITE, 1, &cycle, &canary, NULL) == kAudioHardwareUnsupportedOperationError);
    assert((*driver)->DoIOOperation(driver, mic, mic_stream, 11, READ, UINT32_MAX, &cycle, &canary, NULL) == kAudioHardwareBadPropertySizeError);
    assert(canary == 81);

    /* HAL may adjust a nominal operation above 8192 frames; process it without rejecting it. */
    float *large = calloc(8193, sizeof(*large));
    assert(large != NULL);
    assert(transfer(true, 11, at_sample(first + delay), large, 8193) == noErr);
    atomic_store(&fake_ticks, ticks_for_frame(first + delay + 256));
    assert(transfer(false, 21, at_sample(first + delay + 256), large, 8193) == noErr);
    free(large);

    assert((*driver)->StopIO(driver, feed, 21) == noErr);
    silent_read(r1.stamp);
    assert((*driver)->StartIO(driver, feed, 21) == noErr);
    silent_read(r1.stamp); /* identical timestamp, different producer generation */
    const UInt64 before_restart = first + delay + 256 - 8;
    assert(transfer(false, 21, at_sample(before_restart), waveform, 6) == noErr);
    atomic_store(&fake_ticks, ticks_for_frame(before_restart + delay));
    silent_read(at_sample(before_restart + delay)); /* timely write, but predates the session */
    first += 12288;
    atomic_store(&fake_ticks, ticks_for_frame(first - 256));
    AudioTimeStamp host_only = {.mHostTime = ticks_for_frame(first), .mFlags = kAudioTimeStampHostTimeValid};
    assert(transfer(false, 21, host_only, replacement, 6) == noErr);
    atomic_store(&fake_ticks, ticks_for_frame(first + delay + 256));
    assert(transfer(true, 11, at_sample(first + delay), r1.values, 6) == noErr);
    assert(memcmp(r1.values, replacement, sizeof(replacement)) == 0);
    atomic_store(&fake_ticks, ticks_for_frame(first + 32768));
    silent_read(at_sample(first + delay)); /* stale even when the feed device stays running */
    assert(transfer(false, 21, at_sample(first), waveform, 6) == noErr); /* old write is dropped */
    first += 32768;
    assert(transfer(false, 21, at_sample(first), waveform, 6) == noErr); /* reuse the ring slots */
    atomic_store(&fake_ticks, ticks_for_frame(first + delay + 256));
    assert(transfer(true, 12, at_sample(first + delay), r2.values, 3) == noErr);
    assert(memcmp(r2.values, waveform, 3 * sizeof(Float32)) == 0);
    silent_read(at_sample(first + 64 + delay)); /* missing frames do not replay */
    assert((*driver)->RemoveDeviceClient(driver, feed, &writer) == noErr); /* disconnect while running */
    silent_read(at_sample(first + delay));
    assert((*driver)->StopIO(driver, mic, 12) == noErr);
    assert((*driver)->RemoveDeviceClient(driver, mic, &reader2) == noErr);
    assert((*driver)->StopIO(driver, mic, 11) == noErr);
    assert((*driver)->RemoveDeviceClient(driver, mic, &reader1) == noErr);
    assert(get_u32(mic, kAudioDevicePropertyDeviceIsRunning, GLOBAL) == 0);
    assert(get_u32(feed, kAudioDevicePropertyDeviceIsRunning, GLOBAL) == 0 && notifications == 6);
}

int main(void)
{
    assert(IScreenAudioPlugInFactory(NULL, IUnknownUUID) == NULL);
    driver = IScreenAudioPlugInFactory(NULL, kAudioServerPlugInTypeUUID);
    assert(driver != NULL && *driver != NULL);
    LPVOID queried = driver;
    assert((*driver)->QueryInterface(driver, CFUUIDGetUUIDBytes(kAudioServerPlugInTypeUUID), &queried) == E_NOINTERFACE);
    assert(queried == NULL);
    assert((*driver)->QueryInterface(driver, CFUUIDGetUUIDBytes(IUnknownUUID), &queried) == S_OK && queried == driver);
    assert((*driver)->Release(queried) == 1);
    assert((*driver)->QueryInterface(driver, CFUUIDGetUUIDBytes(kAudioServerPlugInDriverInterfaceUUID), &queried) == S_OK && queried == driver);
    assert((*driver)->Release(queried) == 1);
    assert(mach_timebase_info(&base) == KERN_SUCCESS);
    epoch = mach_absolute_time();
    assert((*driver)->Initialize(driver, &host) == noErr);
    test_properties();
    test_clock();
    test_audio();
    assert((*driver)->Release(driver) == 0);
    puts("iScreen AudioServerPlugIn fixture passed");
    return 0;
}
