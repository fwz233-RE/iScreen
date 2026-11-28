/* Minimal CoreAudio AudioServerPlugIn virtual 16 kHz mono microphone input for iScreen.
 * Reads bounded PCM samples written by source/host/virtual_mic.py when an app opens input.
 * Build on macOS: bash source/host/desktop/macos/VirtualMicDriver/build-driver.sh
 */

#ifdef __APPLE__
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define ISCREEN_SHM_NAME "/iscreen_vmic_16k"
#define ISCREEN_RING_SAMPLES 32768U

typedef struct {
    uint32_t magic;
    _Atomic uint32_t client_active;
    _Atomic uint32_t write_pos;
    _Atomic uint32_t read_pos;
    int16_t pcm[ISCREEN_RING_SAMPLES];
} iscreen_shm_ring_t;

static _Atomic uint32_t g_ref_count = 0;
static AudioServerPlugInHostRef g_host = NULL;
static iscreen_shm_ring_t *g_shm = NULL;

static HRESULT iscreen_query_interface(void *driver, REFIID iid, LPVOID *out)
{
    (void)driver;
    CFUUIDRef req = CFUUIDCreateFromUUIDBytes(NULL, iid);
    const bool ok = CFEqual(req, IUnknownUUID) || CFEqual(req, kAudioServerPlugInDriverInterfaceUUID);
    CFRelease(req);
    if (!ok || !out) return E_NOINTERFACE;
    atomic_fetch_add(&g_ref_count, 1U);
    extern AudioServerPlugInDriverInterface *g_driver_ptr;
    *out = &g_driver_ptr;
    return S_OK;
}

static ULONG iscreen_add_ref(void *driver) { (void)driver; return atomic_fetch_add(&g_ref_count, 1U) + 1U; }
static ULONG iscreen_release(void *driver) { (void)driver; return atomic_fetch_sub(&g_ref_count, 1U) - 1U; }

static OSStatus iscreen_init(AudioServerPlugInDriverRef driver, AudioServerPlugInHostRef host)
{
    (void)driver;
    g_host = host;
    int fd = shm_open(ISCREEN_SHM_NAME, O_CREAT | O_RDWR, 0600);
    if (fd >= 0) {
        if (ftruncate(fd, sizeof(iscreen_shm_ring_t)) == 0) {
            void *p = mmap(NULL, sizeof(iscreen_shm_ring_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (p != MAP_FAILED) g_shm = (iscreen_shm_ring_t *)p;
        }
        close(fd);
    }
    return 0;
}

static OSStatus iscreen_start_io(AudioServerPlugInDriverRef d, AudioObjectID dev, UInt32 client)
{
    (void)d; (void)dev; (void)client;
    if (g_shm) atomic_store(&g_shm->client_active, 1U);
    return 0;
}

static OSStatus iscreen_stop_io(AudioServerPlugInDriverRef d, AudioObjectID dev, UInt32 client)
{
    (void)d; (void)dev; (void)client;
    if (g_shm) atomic_store(&g_shm->client_active, 0U);
    return 0;
}

void *IScreenAudioPlugInFactory(CFAllocatorRef allocator, CFUUIDRef requestedTypeUUID)
{
    (void)allocator;
    if (!CFEqual(requestedTypeUUID, kAudioServerPlugInTypeUUID)) return NULL;
    static AudioServerPlugInDriverInterface table = {
        NULL,
        iscreen_query_interface,
        iscreen_add_ref,
        iscreen_release,
        iscreen_init,
    };
    table.StartIO = iscreen_start_io;
    table.StopIO = iscreen_stop_io;
    static AudioServerPlugInDriverInterface *ptr = &table;
    atomic_fetch_add(&g_ref_count, 1U);
    return &ptr;
}

AudioServerPlugInDriverInterface *g_driver_ptr = NULL;
#endif
