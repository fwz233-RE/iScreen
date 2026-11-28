using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace IScreenDesktop
{
    internal sealed class VirtualMicStatusSnapshot
    {
        public bool DriverInstalled { get; set; }
        public bool ServiceInstalled { get; set; }
        public bool ServiceRunning { get; set; }
        public bool ServiceUpToDate { get; set; }
        public bool Attached { get; set; }
        public bool HostCapturing { get; set; }
        public string EndpointName { get; set; } = "";
    }

    internal static class VirtualMicConstants
    {
        public const string ServiceName = "IScreenAudio";
        public const string ServiceDisplayName = "iScreen Virtual Microphone Service";
        public const string ServiceDescription = "Exports the built-in iScreen UAC 2.0 virtual USB microphone when the T5AI round display is connected.";
        public const string ShmGlobalName = @"Global\IScreenVirtualMicV1";
        public const string ShmLocalName = @"Local\IScreenVirtualMicV1";
        public const uint ShmMagic = 0x49534D57; // "ISMW"
        public const uint ShmVersion = 4;
        public const int HeaderBytes = 64;
        public const int RingSamples = 32768; // 48 kHz mono int16 = 65536 bytes (~682 ms)
        public const int RingBytes = RingSamples * 2;
        public const int TotalShmBytes = HeaderBytes + RingBytes;

        public const ushort VendorId = 0xFFFF;
        public const ushort LegacyProductId = 0xCB51;
        public const ushort ProductId = 0xCB52;
        public const string BusId = "1-1";
        public const string DeviceSerial = "ISCREENMIC01";
        public const string ProductName = "iScreen Microphone";
        public const string ManufacturerName = "iScreen";
        public const string RootVhciHardwareId = @"ROOT\USBIP_WIN2\UDE";
        public const int DefaultListenPort = 3249;
    }

    internal static class VirtualMicNative
    {
        public static Guid GUID_DEVINTERFACE_USBIP_VHCI = new Guid("B4030C06-DC5F-4FCC-87EB-E5515A0935C0");

        public const uint GENERIC_READ = 0x80000000;
        public const uint GENERIC_WRITE = 0x40000000;
        public const uint FILE_SHARE_READ = 0x00000001;
        public const uint FILE_SHARE_WRITE = 0x00000002;
        public const uint OPEN_EXISTING = 3;
        public const uint FILE_ATTRIBUTE_NORMAL = 0x00000080;

        public const uint PAGE_READWRITE = 0x04;
        public const uint FILE_MAP_ALL_ACCESS = 0x000F001F;
        public const uint FILE_MAP_READ = 0x0004;

        public const uint SDDL_REVISION_1 = 1;
        public const uint DACL_SECURITY_INFORMATION = 0x00000004;

        public const uint IOCTL_PLUGIN_HARDWARE = 0x0022E000;
        public const uint IOCTL_PLUGOUT_HARDWARE = 0x0022E004;
        public const uint IOCTL_GET_IMPORTED_DEVICES = 0x0022E008;
        public const uint IOCTL_STOP_ATTACH_ATTEMPTS = 0x0022E014;
        public const uint IOCTL_PLUGIN_HARDWARE_ONCE = 0x0022E018;

        public const int CR_SUCCESS = 0;
        public const int CR_BUFFER_SMALL = 0x1A;
        public const uint CM_GET_DEVICE_INTERFACE_LIST_PRESENT = 0;

        public const uint DIGCF_PRESENT = 0x00000002;
        public const uint DIGCF_ALLCLASSES = 0x00000004;
        public const uint DICD_GENERATE_ID = 0x00000001;
        public const uint SPDRP_HARDWAREID = 0x00000001;
        public const uint DIF_REGISTERDEVICE = 0x00000019;
        public const uint DIF_REMOVE = 0x00000005;
        public const uint INSTALLFLAG_FORCE = 0x00000001;

        public const uint SC_MANAGER_CONNECT = 0x0001;
        public const uint SC_MANAGER_CREATE_SERVICE = 0x0002;
        public const uint SERVICE_QUERY_STATUS = 0x0004;
        public const uint SERVICE_START = 0x0010;
        public const uint SERVICE_STOP = 0x0020;
        public const uint DELETE = 0x00010000;
        public const uint SERVICE_ALL_ACCESS = 0x000F01FF;
        public const uint SERVICE_WIN32_OWN_PROCESS = 0x00000010;
        public const uint SERVICE_AUTO_START = 0x00000002;
        public const uint SERVICE_ERROR_NORMAL = 0x00000001;
        public const uint SERVICE_CONFIG_DESCRIPTION = 1;
        public const uint SERVICE_CONFIG_FAILURE_ACTIONS = 2;

        public const uint SERVICE_STOPPED = 0x00000001;
        public const uint SERVICE_START_PENDING = 0x00000002;
        public const uint SERVICE_STOP_PENDING = 0x00000003;
        public const uint SERVICE_RUNNING = 0x00000004;
        public const uint SERVICE_ACCEPT_STOP = 0x00000001;
        public const uint SERVICE_ACCEPT_SHUTDOWN = 0x00000004;
        public const uint SERVICE_CONTROL_STOP = 0x00000001;
        public const uint SERVICE_CONTROL_INTERROGATE = 0x00000004;
        public const uint SERVICE_CONTROL_SHUTDOWN = 0x00000005;
        public const uint NO_ERROR = 0;
        public const uint ERROR_CALL_NOT_IMPLEMENTED = 120;

        public const uint SEE_MASK_NOCLOSEPROCESS = 0x00000040;
        public const uint SEE_MASK_NOASYNC = 0x00000100;
        public const int SW_HIDE = 0;
        public const uint INFINITE = 0xFFFFFFFF;

        [StructLayout(LayoutKind.Sequential)]
        public struct SECURITY_ATTRIBUTES
        {
            public int nLength;
            public IntPtr lpSecurityDescriptor;
            public int bInheritHandle;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct SP_DEVINFO_DATA
        {
            public uint cbSize;
            public Guid ClassGuid;
            public uint DevInst;
            public IntPtr Reserved;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct SERVICE_STATUS
        {
            public uint dwServiceType;
            public uint dwCurrentState;
            public uint dwControlsAccepted;
            public uint dwWin32ExitCode;
            public uint dwServiceSpecificExitCode;
            public uint dwCheckPoint;
            public uint dwWaitHint;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct SERVICE_TABLE_ENTRYW
        {
            public IntPtr lpServiceName;
            public IntPtr lpServiceProc;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct SERVICE_DESCRIPTIONW
        {
            public string lpDescription;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct SC_ACTION
        {
            public int Type;
            public uint Delay;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct SERVICE_FAILURE_ACTIONSW
        {
            public uint dwResetPeriod;
            public string lpRebootMsg;
            public string lpCommand;
            public uint cActions;
            public IntPtr lpsaActions;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct SHELLEXECUTEINFOW
        {
            public int cbSize;
            public uint fMask;
            public IntPtr hwnd;
            public string lpVerb;
            public string lpFile;
            public string lpParameters;
            public string lpDirectory;
            public int nShow;
            public IntPtr hInstApp;
            public IntPtr lpIDList;
            public string lpClass;
            public IntPtr hkeyClass;
            public uint dwHotKey;
            public IntPtr hIconOrMonitor;
            public IntPtr hProcess;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct WAVEINCAPSW
        {
            public ushort wMid;
            public ushort wPid;
            public uint vDriverVersion;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
            public string szPname;
            public uint dwFormats;
            public ushort wChannels;
            public ushort wReserved1;
        }

        [UnmanagedFunctionPointer(CallingConvention.StdCall)]
        public delegate void ServiceMainProc(uint argc, IntPtr argv);

        [UnmanagedFunctionPointer(CallingConvention.StdCall)]
        public delegate uint HandlerExProc(uint dwControl, uint dwEventType, IntPtr lpEventData, IntPtr lpContext);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr CreateFileW(
            string lpFileName, uint dwDesiredAccess, uint dwShareMode,
            IntPtr lpSecurityAttributes, uint dwCreationDisposition,
            uint dwFlagsAndAttributes, IntPtr hTemplateFile);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool DeviceIoControl(
            IntPtr hDevice, uint dwIoControlCode,
            byte[] lpInBuffer, int nInBufferSize,
            byte[] lpOutBuffer, int nOutBufferSize,
            out int lpBytesReturned, IntPtr lpOverlapped);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr CreateFileMappingW(
            IntPtr hFile, ref SECURITY_ATTRIBUTES lpFileMappingAttributes,
            uint flProtect, uint dwMaximumSizeHigh, uint dwMaximumSizeLow, string lpName);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr OpenFileMappingW(uint dwDesiredAccess, bool bInheritHandle, string lpName);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern IntPtr MapViewOfFile(IntPtr hFileMappingObject, uint dwDesiredAccess, uint dwFileOffsetHigh, uint dwFileOffsetLow, UIntPtr dwNumberOfBytesToMap);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool UnmapViewOfFile(IntPtr lpBaseAddress);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool CloseHandle(IntPtr hObject);

        [DllImport("kernel32.dll")]
        public static extern ulong GetTickCount64();

        [DllImport("KernelBase.dll")]
        public static extern void QueryInterruptTime(out ulong lpInterruptTime);

        [DllImport("KernelBase.dll")]
        public static extern void QueryInterruptTimePrecise(out ulong lpInterruptTimePrecise);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern uint WaitForSingleObject(IntPtr hHandle, uint dwMilliseconds);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool GetExitCodeProcess(IntPtr hProcess, out uint lpExitCode);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern IntPtr LocalFree(IntPtr hMem);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool ConvertStringSecurityDescriptorToSecurityDescriptorW(
            string StringSecurityDescriptor, uint StringSDRevision,
            out IntPtr SecurityDescriptor, out uint SecurityDescriptorSize);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr OpenSCManagerW(string machineName, string databaseName, uint dwAccess);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr OpenServiceW(IntPtr hSCManager, string lpServiceName, uint dwDesiredAccess);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr CreateServiceW(
            IntPtr hSCManager, string lpServiceName, string lpDisplayName,
            uint dwDesiredAccess, uint dwServiceType, uint dwStartType, uint dwErrorControl,
            string lpBinaryPathName, string lpLoadOrderGroup, IntPtr lpdwTagId,
            string lpDependencies, string lpServiceStartName, string lpPassword);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool ChangeServiceConfigW(
            IntPtr hService, uint dwServiceType, uint dwStartType, uint dwErrorControl,
            string lpBinaryPathName, string lpLoadOrderGroup, IntPtr lpdwTagId,
            string lpDependencies, string lpServiceStartName, string lpPassword, string lpDisplayName);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool ChangeServiceConfig2W(IntPtr hService, uint dwInfoLevel, IntPtr lpInfo);

        [DllImport("advapi32.dll", SetLastError = true)]
        public static extern bool SetServiceObjectSecurity(IntPtr hService, uint dwSecurityInformation, IntPtr lpSecurityDescriptor);

        [DllImport("advapi32.dll", SetLastError = true)]
        public static extern bool StartServiceW(IntPtr hService, uint dwNumServiceArgs, IntPtr lpServiceArgVectors);

        [DllImport("advapi32.dll", SetLastError = true)]
        public static extern bool ControlService(IntPtr hService, uint dwControl, out SERVICE_STATUS lpServiceStatus);

        [DllImport("advapi32.dll", SetLastError = true)]
        public static extern bool QueryServiceStatus(IntPtr hService, out SERVICE_STATUS lpServiceStatus);

        [DllImport("advapi32.dll", SetLastError = true)]
        public static extern bool DeleteService(IntPtr hService);

        [DllImport("advapi32.dll", SetLastError = true)]
        public static extern bool CloseServiceHandle(IntPtr hSCObject);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool StartServiceCtrlDispatcherW([In] SERVICE_TABLE_ENTRYW[] lpServiceStartTable);

        [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr RegisterServiceCtrlHandlerExW(string lpServiceName, HandlerExProc lpHandlerProc, IntPtr lpContext);

        [DllImport("advapi32.dll", SetLastError = true)]
        public static extern bool SetServiceStatus(IntPtr hServiceStatus, ref SERVICE_STATUS lpServiceStatus);

        [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
        public static extern int CM_Get_Device_Interface_List_SizeW(
            out uint pulLen, ref Guid InterfaceClassGuid, string pDeviceID, uint ulFlags);

        [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
        public static extern int CM_Get_Device_Interface_ListW(
            ref Guid InterfaceClassGuid, string pDeviceID, char[] Buffer, uint BufferLen, uint ulFlags);

        [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
        public static extern int CM_Get_Device_IDW(uint dnDevInst, StringBuilder Buffer, int BufferLen, uint ulFlags);

        [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool SetupDiGetINFClassW(
            string InfName, out Guid ClassGuid, StringBuilder ClassName, uint ClassNameSize, IntPtr RequiredSize);

        [DllImport("setupapi.dll", SetLastError = true)]
        public static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid ClassGuid, IntPtr hwndParent);

        [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern IntPtr SetupDiGetClassDevsW(IntPtr ClassGuid, string Enumerator, IntPtr hwndParent, uint Flags);

        [DllImport("setupapi.dll", SetLastError = true)]
        public static extern bool SetupDiEnumDeviceInfo(IntPtr DeviceInfoSet, uint MemberIndex, ref SP_DEVINFO_DATA DeviceInfoData);

        [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool SetupDiCreateDeviceInfoW(
            IntPtr DeviceInfoSet, string DeviceName, ref Guid ClassGuid,
            string DeviceDescription, IntPtr hwndParent, uint CreationFlags, ref SP_DEVINFO_DATA DeviceInfoData);

        [DllImport("setupapi.dll", SetLastError = true)]
        public static extern bool SetupDiSetDeviceRegistryPropertyW(
            IntPtr DeviceInfoSet, ref SP_DEVINFO_DATA DeviceInfoData,
            uint Property, byte[] PropertyBuffer, uint PropertyBufferSize);

        [DllImport("setupapi.dll", SetLastError = true)]
        public static extern bool SetupDiCallClassInstaller(
            uint InstallFunction, IntPtr DeviceInfoSet, ref SP_DEVINFO_DATA DeviceInfoData);

        [DllImport("setupapi.dll", SetLastError = true)]
        public static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);

        [DllImport("newdev.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool UpdateDriverForPlugAndPlayDevicesW(
            IntPtr hwndParent, string HardwareId, string FullInfPath, uint InstallFlags, out bool bRebootRequired);

        [DllImport("shell32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool ShellExecuteExW(ref SHELLEXECUTEINFOW lpExecInfo);

        [DllImport("winmm.dll")]
        public static extern uint timeBeginPeriod(uint uPeriod);

        [DllImport("winmm.dll")]
        public static extern uint timeEndPeriod(uint uPeriod);

        [DllImport("winmm.dll")]
        public static extern uint waveInGetNumDevs();

        [DllImport("winmm.dll", CharSet = CharSet.Unicode)]
        public static extern uint waveInGetDevCapsW(UIntPtr uDeviceID, out WAVEINCAPSW pwic, uint cbwic);
    }

    /// <summary>
    /// Lock-free shared-memory PCM consumer and status block shared between IScreenAudio service,
    /// desktop_worker.py (virtual_mic.py), and the Tray UI.
    /// </summary>
    internal sealed class VirtualMicShmServer : IDisposable
    {
        private IntPtr _mapping = IntPtr.Zero;
        private IntPtr _view = IntPtr.Zero;
        private readonly object _dspLock = new object();
        private double _readPos;
        private bool _primed;
        private float _lastSample;
        private float _dcPrevIn;
        private float _dcPrevOut;
        private const float BaseMicPreamp = 10.0f; // +20 dB preamp for raw T5AI codec desk mic levels

        public bool IsOpen => _view != IntPtr.Zero;

        public bool CreateOrOpen(Action<string> log)
        {
            if (_view != IntPtr.Zero) return true;
            IntPtr sd = IntPtr.Zero;
            try
            {
                const string sddl = "D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;IU)(A;;GA;;;AU)";
                if (!VirtualMicNative.ConvertStringSecurityDescriptorToSecurityDescriptorW(
                        sddl, VirtualMicNative.SDDL_REVISION_1, out sd, out _))
                {
                    log?.Invoke("ConvertStringSecurityDescriptor failed: " + Marshal.GetLastWin32Error());
                    return false;
                }

                var sa = new VirtualMicNative.SECURITY_ATTRIBUTES
                {
                    nLength = Marshal.SizeOf<VirtualMicNative.SECURITY_ATTRIBUTES>(),
                    lpSecurityDescriptor = sd,
                    bInheritHandle = 0
                };

                _mapping = VirtualMicNative.CreateFileMappingW(
                    new IntPtr(-1), ref sa, VirtualMicNative.PAGE_READWRITE,
                    0, (uint)VirtualMicConstants.TotalShmBytes, VirtualMicConstants.ShmGlobalName);
                if (_mapping == IntPtr.Zero)
                {
                    _mapping = VirtualMicNative.CreateFileMappingW(
                        new IntPtr(-1), ref sa, VirtualMicNative.PAGE_READWRITE,
                        0, (uint)VirtualMicConstants.TotalShmBytes, VirtualMicConstants.ShmLocalName);
                }
                if (_mapping == IntPtr.Zero)
                {
                    log?.Invoke("CreateFileMappingW failed: " + Marshal.GetLastWin32Error());
                    return false;
                }

                _view = VirtualMicNative.MapViewOfFile(
                    _mapping, VirtualMicNative.FILE_MAP_ALL_ACCESS,
                    0, 0, (UIntPtr)VirtualMicConstants.TotalShmBytes);
                if (_view == IntPtr.Zero)
                {
                    log?.Invoke("MapViewOfFile failed: " + Marshal.GetLastWin32Error());
                    VirtualMicNative.CloseHandle(_mapping);
                    _mapping = IntPtr.Zero;
                    return false;
                }

                Marshal.WriteInt32(_view, 0, unchecked((int)VirtualMicConstants.ShmMagic));
                Marshal.WriteInt32(_view, 4, (int)VirtualMicConstants.ShmVersion);
                UpdateHeartbeat(false, false, 0);
                return true;
            }
            finally
            {
                if (sd != IntPtr.Zero) VirtualMicNative.LocalFree(sd);
            }
        }

        public void UpdateHeartbeat(bool attached, bool hostCapturing, int listenPort)
        {
            if (_view == IntPtr.Zero) return;
            Marshal.WriteInt32(_view, 4, (int)VirtualMicConstants.ShmVersion);
            Marshal.WriteInt32(_view, 8, Environment.TickCount);
            Marshal.WriteInt32(_view, 12, attached ? 1 : 0);
            Marshal.WriteInt32(_view, 16, hostCapturing ? 1 : 0);
            if (listenPort > 0)
                Marshal.WriteInt32(_view, 48, listenPort);
        }

        public void UpdateFeatureControls(bool mute, short volumeQ8)
        {
            if (_view == IntPtr.Zero) return;
            Marshal.WriteInt32(_view, 40, mute ? 1 : 0);
            Marshal.WriteInt32(_view, 44, volumeQ8);
        }

        public void ReadCaptureStereo16le(byte[] dst, int totalBytes, bool captureActive, float gain)
        {
            if (totalBytes <= 0) return;
            Array.Clear(dst, 0, totalBytes);
            if (!captureActive || _view == IntPtr.Zero || gain <= 0.00001f)
            {
                lock (_dspLock)
                {
                    _primed = false;
                    _lastSample = 0f;
                }
                return;
            }

            int feeding = Volatile.Read(ref UnsafeRefInt32(20));
            long writePos = Volatile.Read(ref UnsafeRefInt64(24));
            long lastTick = Volatile.Read(ref UnsafeRefInt64(32));
            ulong nowTick = VirtualMicNative.GetTickCount64();
            bool fresh = feeding != 0 && writePos > 0 && (nowTick >= (ulong)lastTick ? (nowTick - (ulong)lastTick) <= 450UL : true);

            int stereoFrames = totalBytes / 4;
            lock (_dspLock)
            {
                if (!fresh)
                {
                    _primed = false;
                    FadeOutTail(dst, stereoFrames);
                    return;
                }

                if (!_primed)
                {
                    if (writePos >= 1920)
                    {
                        _readPos = writePos - 1920;
                        _primed = true;
                    }
                    else
                    {
                        FadeOutTail(dst, stereoFrames);
                        return;
                    }
                }

                double avail = writePos - _readPos;
                if (avail < 2.0)
                {
                    _primed = false;
                    FadeOutTail(dst, stereoFrames);
                    return;
                }
                if (avail > 9600.0)
                {
                    _readPos = writePos - 2160.0;
                    avail = 2160.0;
                }

                double rate = Math.Clamp(1.0 + (avail - 2160.0) * 0.0000015, 0.997, 1.003);
                IntPtr ringBase = IntPtr.Add(_view, VirtualMicConstants.HeaderBytes);

                for (int i = 0; i < stereoFrames; i++)
                {
                    if (_readPos + 1.0 >= writePos)
                    {
                        _primed = false;
                        break;
                    }
                    long idx0 = (long)_readPos;
                    double frac = _readPos - idx0;
                    int slot0 = (int)(idx0 & (VirtualMicConstants.RingSamples - 1));
                    int slot1 = (int)((idx0 + 1) & (VirtualMicConstants.RingSamples - 1));
                    short s0 = Marshal.ReadInt16(ringBase, slot0 * 2);
                    short s1 = Marshal.ReadInt16(ringBase, slot1 * 2);
                    float raw = (float)(s0 + (s1 - s0) * frac);
                    // First-order DC blocker (~15 Hz cutoff @ 48 kHz) so 10x preamp never amplifies DC offset
                    float hp = raw - _dcPrevIn + 0.998f * _dcPrevOut;
                    _dcPrevIn = raw;
                    _dcPrevOut = hp;

                    float boosted = hp * (BaseMicPreamp * gain);
                    float absVal = MathF.Abs(boosted);
                    if (absVal > 22000f)
                    {
                        float compressed = 22000f + 10500f * MathF.Tanh((absVal - 22000f) / 10500f);
                        boosted = boosted >= 0f ? compressed : -compressed;
                    }
                    _lastSample = boosted;
                    int clamped = (int)Math.Round(boosted);
                    if (clamped > 32767) clamped = 32767;
                    else if (clamped < -32768) clamped = -32768;
                    short pcm = (short)clamped;

                    int off = i * 4;
                    BinaryPrimitives.WriteInt16LittleEndian(dst.AsSpan(off, 2), pcm);
                    BinaryPrimitives.WriteInt16LittleEndian(dst.AsSpan(off + 2, 2), pcm);
                    _readPos += rate;
                }
            }
        }

        private void FadeOutTail(byte[] dst, int stereoFrames)
        {
            if (Math.Abs(_lastSample) < 1f)
            {
                _lastSample = 0f;
                return;
            }
            int limit = Math.Min(stereoFrames, 32);
            for (int i = 0; i < limit; i++)
            {
                _lastSample *= 0.84f;
                short pcm = (short)Math.Clamp((int)Math.Round(_lastSample), -32768, 32767);
                int off = i * 4;
                BinaryPrimitives.WriteInt16LittleEndian(dst.AsSpan(off, 2), pcm);
                BinaryPrimitives.WriteInt16LittleEndian(dst.AsSpan(off + 2, 2), pcm);
            }
            if (Math.Abs(_lastSample) < 2f) _lastSample = 0f;
        }

        private unsafe ref int UnsafeRefInt32(int byteOffset)
        {
            return ref *(int*)((byte*)_view + byteOffset);
        }

        private unsafe ref long UnsafeRefInt64(int byteOffset)
        {
            return ref *(long*)((byte*)_view + byteOffset);
        }

        public void Dispose()
        {
            if (_view != IntPtr.Zero)
            {
                Marshal.WriteInt32(_view, 12, 0);
                Marshal.WriteInt32(_view, 16, 0);
                VirtualMicNative.UnmapViewOfFile(_view);
                _view = IntPtr.Zero;
            }
            if (_mapping != IntPtr.Zero)
            {
                VirtualMicNative.CloseHandle(_mapping);
                _mapping = IntPtr.Zero;
            }
        }
    }

    /// <summary>
    /// Capture-only UAC 2.0 USB Microphone descriptor & control state machine for Windows usbaudio2.sys.
    /// Exposes ONLY a Microphone Recording terminal (48 kHz 16-bit stereo synchronous isochronous IN),
    /// with ZERO speaker/playback endpoints so system default audio output is never altered.
    /// </summary>
    internal sealed class Uac2CaptureDevice
    {
        public const byte DESC_DEVICE = 0x01;
        public const byte DESC_CONFIGURATION = 0x02;
        public const byte DESC_STRING = 0x03;
        public const byte DESC_INTERFACE = 0x04;
        public const byte DESC_ENDPOINT = 0x05;
        public const byte DESC_IAD = 0x0B;
        public const byte DESC_CS_INTERFACE = 0x24;
        public const byte DESC_CS_ENDPOINT = 0x25;

        public const byte REQ_GET_STATUS = 0x00;
        public const byte REQ_CLEAR_FEATURE = 0x01;
        public const byte REQ_SET_FEATURE = 0x03;
        public const byte REQ_SET_ADDRESS = 0x05;
        public const byte REQ_GET_DESCRIPTOR = 0x06;
        public const byte REQ_GET_CONFIGURATION = 0x08;
        public const byte REQ_SET_CONFIGURATION = 0x09;
        public const byte REQ_GET_INTERFACE = 0x0A;
        public const byte REQ_SET_INTERFACE = 0x0B;
        public const byte REQ_SYNCH_FRAME = 0x0C;

        private const byte IP_VERSION_02_00 = 0x20;
        private const byte CLOCK_SOURCE_ID = 9;
        private const byte REC_INPUT_TERMINAL_ID = 4;
        private const byte REC_FEATURE_UNIT_ID = 5;
        private const byte REC_OUTPUT_TERMINAL_ID = 6;

        private const byte AUDIO_CUR = 0x01;
        private const byte AUDIO_RANGE = 0x02;
        private const byte CS_SAM_FREQ_CONTROL = 0x01;
        private const byte CS_CLOCK_VALID_CONTROL = 0x02;
        private const byte FU_MUTE_CONTROL = 0x01;
        private const byte FU_VOLUME_CONTROL = 0x02;

        private const uint SAMPLE_RATE = 48000;
        public const int PACKET_BYTES = 48 * 2 * 2; // 48 frames/ms * 2 channels * 16-bit = 192 bytes/ms
        public const int STALL = -32;

        private const short VOL_MIN = -18 * 256;
        private const short VOL_MAX = 18 * 256;
        private const short VOL_RES = 128;
        private const short VOL_SILENT = short.MinValue;

        public readonly byte[] DeviceDescriptor;
        public readonly byte[] ConfigDescriptor;
        private readonly Dictionary<byte, byte[]> _strings = new Dictionary<byte, byte[]>();

        private readonly object _stateLock = new object();
        private readonly VirtualMicShmServer _shm;
        private byte _configuration;
        private byte _altInterface1;
        private bool _mute;
        private short _volume = 6 * 256;

        public Uac2CaptureDevice(VirtualMicShmServer shm)
        {
            _shm = shm;
            DeviceDescriptor = BuildDeviceDescriptor();
            ConfigDescriptor = BuildConfigDescriptor();
            _strings[0] = new byte[] { 4, DESC_STRING, 0x09, 0x04 }; // en-US
            _strings[1] = BuildStringDescriptor(VirtualMicConstants.ManufacturerName);
            _strings[2] = BuildStringDescriptor(VirtualMicConstants.ProductName);
            _strings[3] = BuildStringDescriptor(VirtualMicConstants.DeviceSerial);
            _shm?.UpdateFeatureControls(_mute, _volume);
        }

        public bool CaptureActive
        {
            get
            {
                lock (_stateLock)
                {
                    return _configuration == 1 && _altInterface1 == 1;
                }
            }
        }

        public float CurrentGain
        {
            get
            {
                lock (_stateLock)
                {
                    if (_mute || _volume == VOL_SILENT) return 0f;
                    if (_volume == 0) return 1f;
                    return MathF.Pow(10f, (_volume / 256f) / 20f);
                }
            }
        }

        public void ResetSession()
        {
            lock (_stateLock)
            {
                _configuration = 0;
                _altInterface1 = 0;
            }
        }

        public (byte[] Data, int Status) HandleControl(byte reqType, byte req, ushort value, ushort index, ushort length, byte[] outData)
        {
            bool isStandard = (reqType & 0x60) == 0x00;
            if (isStandard)
            {
                switch (req)
                {
                    case REQ_GET_DESCRIPTOR:
                    {
                        byte descType = (byte)(value >> 8);
                        byte descIdx = (byte)(value & 0xFF);
                        byte[] raw = null;
                        if (descType == DESC_DEVICE && descIdx == 0) raw = DeviceDescriptor;
                        else if (descType == DESC_CONFIGURATION && descIdx == 0) raw = ConfigDescriptor;
                        else if (descType == DESC_STRING) _strings.TryGetValue(descIdx, out raw);
                        if (raw == null) return (Array.Empty<byte>(), STALL);
                        return (Truncate(raw, length), 0);
                    }
                    case REQ_SET_ADDRESS:
                        return (Array.Empty<byte>(), 0);
                    case REQ_SET_CONFIGURATION:
                    {
                        byte cfg = (byte)(value & 0xFF);
                        if (cfg > 1) return (Array.Empty<byte>(), STALL);
                        lock (_stateLock)
                        {
                            _configuration = cfg;
                            _altInterface1 = 0;
                        }
                        return (Array.Empty<byte>(), 0);
                    }
                    case REQ_GET_CONFIGURATION:
                    {
                        byte cfg;
                        lock (_stateLock) cfg = _configuration;
                        return (Truncate(new[] { cfg }, length), 0);
                    }
                    case REQ_SET_INTERFACE:
                    {
                        byte iface = (byte)(index & 0xFF);
                        byte alt = (byte)(value & 0xFF);
                        lock (_stateLock)
                        {
                            if (_configuration != 1 || iface > 1 || (iface == 0 && alt != 0) || (iface == 1 && alt > 1))
                                return (Array.Empty<byte>(), STALL);
                            if (iface == 1) _altInterface1 = alt;
                        }
                        return (Array.Empty<byte>(), 0);
                    }
                    case REQ_GET_INTERFACE:
                    {
                        byte iface = (byte)(index & 0xFF);
                        lock (_stateLock)
                        {
                            if (iface == 0) return (Truncate(new byte[] { 0 }, length), 0);
                            if (iface == 1) return (Truncate(new[] { _altInterface1 }, length), 0);
                        }
                        return (Array.Empty<byte>(), STALL);
                    }
                    case REQ_GET_STATUS:
                    case REQ_SYNCH_FRAME:
                        return (Truncate(new byte[] { 0, 0 }, length), 0);
                    case REQ_CLEAR_FEATURE:
                    case REQ_SET_FEATURE:
                        return (Array.Empty<byte>(), 0);
                    default:
                        return (Array.Empty<byte>(), STALL);
                }
            }

            // UAC 2.0 Class-specific AudioControl requests
            if ((reqType & 0x60) != 0x20)
                return (Array.Empty<byte>(), STALL);

            int recipient = reqType & 0x1F;
            bool isGet = (reqType & 0x80) != 0;
            byte entityId = (byte)(index >> 8);
            byte ifaceNum = (byte)(index & 0xFF);
            byte control = (byte)(value >> 8);
            byte channel = (byte)(value & 0xFF);

            if (recipient != 0x01 || ifaceNum != 0 || channel != 0)
                return (Array.Empty<byte>(), STALL);

            if (entityId == CLOCK_SOURCE_ID)
            {
                if (control == CS_SAM_FREQ_CONTROL && req == AUDIO_CUR && isGet)
                {
                    byte[] b = new byte[4];
                    BinaryPrimitives.WriteUInt32LittleEndian(b, SAMPLE_RATE);
                    return (Truncate(b, length), 0);
                }
                if (control == CS_SAM_FREQ_CONTROL && req == AUDIO_RANGE && isGet)
                {
                    byte[] range = new byte[14];
                    BinaryPrimitives.WriteUInt16LittleEndian(range.AsSpan(0, 2), 1);
                    BinaryPrimitives.WriteUInt32LittleEndian(range.AsSpan(2, 4), SAMPLE_RATE);
                    BinaryPrimitives.WriteUInt32LittleEndian(range.AsSpan(6, 4), SAMPLE_RATE);
                    BinaryPrimitives.WriteUInt32LittleEndian(range.AsSpan(10, 4), 0);
                    return (Truncate(range, length), 0);
                }
                if (control == CS_SAM_FREQ_CONTROL && req == AUDIO_CUR && !isGet)
                {
                    if (outData != null && outData.Length >= 4 && BinaryPrimitives.ReadUInt32LittleEndian(outData) == SAMPLE_RATE)
                        return (Array.Empty<byte>(), 0);
                    return (Array.Empty<byte>(), STALL);
                }
                if (control == CS_CLOCK_VALID_CONTROL && req == AUDIO_CUR && isGet)
                    return (Truncate(new byte[] { 1 }, length), 0);
                return (Array.Empty<byte>(), STALL);
            }

            if (entityId == REC_FEATURE_UNIT_ID)
            {
                if (control == FU_MUTE_CONTROL && req == AUDIO_CUR && isGet)
                {
                    byte m;
                    lock (_stateLock) m = _mute ? (byte)1 : (byte)0;
                    return (Truncate(new[] { m }, length), 0);
                }
                if (control == FU_MUTE_CONTROL && req == AUDIO_CUR && !isGet)
                {
                    if (outData != null && outData.Length >= 1)
                    {
                        bool m = outData[0] != 0;
                        short v;
                        lock (_stateLock) { _mute = m; v = _volume; }
                        _shm?.UpdateFeatureControls(m, v);
                    }
                    return (Array.Empty<byte>(), 0);
                }
                if (control == FU_VOLUME_CONTROL && req == AUDIO_CUR && isGet)
                {
                    short v;
                    lock (_stateLock) v = _volume;
                    byte[] b = new byte[2];
                    BinaryPrimitives.WriteInt16LittleEndian(b, v);
                    return (Truncate(b, length), 0);
                }
                if (control == FU_VOLUME_CONTROL && req == AUDIO_CUR && !isGet)
                {
                    if (outData != null && outData.Length >= 2)
                    {
                        short raw = BinaryPrimitives.ReadInt16LittleEndian(outData);
                        short clamped = raw == VOL_SILENT ? VOL_SILENT : Math.Clamp(raw, VOL_MIN, VOL_MAX);
                        bool m;
                        lock (_stateLock) { _volume = clamped; m = _mute; }
                        _shm?.UpdateFeatureControls(m, clamped);
                    }
                    return (Array.Empty<byte>(), 0);
                }
                if (control == FU_VOLUME_CONTROL && req == AUDIO_RANGE && isGet)
                {
                    byte[] range = new byte[8];
                    BinaryPrimitives.WriteUInt16LittleEndian(range.AsSpan(0, 2), 1);
                    BinaryPrimitives.WriteInt16LittleEndian(range.AsSpan(2, 2), VOL_MIN);
                    BinaryPrimitives.WriteInt16LittleEndian(range.AsSpan(4, 2), VOL_MAX);
                    BinaryPrimitives.WriteInt16LittleEndian(range.AsSpan(6, 2), VOL_RES);
                    return (Truncate(range, length), 0);
                }
            }

            return (Array.Empty<byte>(), STALL);
        }

        public void ReadCaptureUrb(byte[] dst, int totalBytes)
        {
            _shm.ReadCaptureStereo16le(dst, totalBytes, CaptureActive, CurrentGain);
        }

        private static byte[] BuildDeviceDescriptor()
        {
            byte[] b = new byte[18];
            b[0] = 18;
            b[1] = DESC_DEVICE;
            BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(2, 2), 0x0200); // USB 2.0 full speed
            b[4] = 0xEF; // Miscellaneous (IAD)
            b[5] = 0x02;
            b[6] = 0x01;
            b[7] = 64; // EP0 max packet
            BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(8, 2), VirtualMicConstants.VendorId);
            BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(10, 2), VirtualMicConstants.ProductId);
            BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(12, 2), 0x0100);
            b[14] = 1; // Manufacturer
            b[15] = 2; // Product
            b[16] = 3; // Serial
            b[17] = 1; // NumConfigurations
            return b;
        }

        private static byte[] BuildConfigDescriptor()
        {
            var b = new List<byte>(140);
            // Configuration header (2 interfaces: 0=AudioControl, 1=AudioStreaming Capture)
            b.AddRange(new byte[] { 9, DESC_CONFIGURATION, 0, 0, 2, 1, 0, 0x80, 50 });

            // Interface Association Descriptor (interfaces 0..1)
            b.AddRange(new byte[] { 8, DESC_IAD, 0, 2, 0x01, 0x00, IP_VERSION_02_00, 0 });

            // Interface 0: AudioControl
            b.AddRange(new byte[] { 9, DESC_INTERFACE, 0, 0, 0, 0x01, 0x01, IP_VERSION_02_00, 0 });
            int acStart = b.Count;
            // AC Header (ADC 2.0, Category 0x04 = MICROPHONE)
            b.AddRange(new byte[] { 9, DESC_CS_INTERFACE, 0x01, 0x00, 0x02, 0x04, 0, 0, 0x00 });
            // Clock Source (ID=9, internal fixed clock synced to SOF)
            b.AddRange(new byte[] { 8, DESC_CS_INTERFACE, 0x0A, CLOCK_SOURCE_ID, 0x05, 0x05, 0, 0 });
            // Recording Input Terminal (ID=4, Type=0x0201 Microphone, 2ch FL|FR)
            b.AddRange(new byte[] {
                17, DESC_CS_INTERFACE, 0x02, REC_INPUT_TERMINAL_ID,
                0x01, 0x02, // 0x0201 Microphone
                0, CLOCK_SOURCE_ID, 2,
                0x03, 0x00, 0x00, 0x00, // FL | FR
                0, 0, 0, 0
            });
            // Recording Feature Unit (ID=5, Source=4, Master Mute+Volume)
            b.AddRange(new byte[] {
                18, DESC_CS_INTERFACE, 0x06, REC_FEATURE_UNIT_ID, REC_INPUT_TERMINAL_ID,
                0x0F, 0x00, 0x00, 0x00, // Master: Mute R/W + Volume R/W
                0, 0, 0, 0,             // Ch1: none
                0, 0, 0, 0,             // Ch2: none
                0
            });
            // Recording Output Terminal (ID=6, Type=0x0101 USB Streaming, Source=5)
            b.AddRange(new byte[] {
                12, DESC_CS_INTERFACE, 0x03, REC_OUTPUT_TERMINAL_ID,
                0x01, 0x01, // 0x0101 USB Streaming
                0, REC_FEATURE_UNIT_ID, CLOCK_SOURCE_ID, 0, 0, 0
            });
            ushort acLen = (ushort)(b.Count - acStart);
            b[acStart + 6] = (byte)(acLen & 0xFF);
            b[acStart + 7] = (byte)(acLen >> 8);

            // Interface 1, Alt 0: AudioStreaming Idle
            b.AddRange(new byte[] { 9, DESC_INTERFACE, 1, 0, 0, 0x01, 0x02, IP_VERSION_02_00, 0 });
            // Interface 1, Alt 1: AudioStreaming Active (1 Endpoint)
            b.AddRange(new byte[] { 9, DESC_INTERFACE, 1, 1, 1, 0x01, 0x02, IP_VERSION_02_00, 0 });
            // AS General (TerminalLink=6, Type I PCM, 2ch FL|FR)
            b.AddRange(new byte[] {
                16, DESC_CS_INTERFACE, 0x01, REC_OUTPUT_TERMINAL_ID, 0x00, 0x01,
                0x01, 0x00, 0x00, 0x00, // PCM
                2,
                0x03, 0x00, 0x00, 0x00,
                0
            });
            // Format Type I (Subslot=2 bytes, BitResolution=16 bits)
            b.AddRange(new byte[] { 6, DESC_CS_INTERFACE, 0x02, 0x01, 2, 16 });
            // Endpoint 0x81 IN (Isochronous, Synchronous, wMaxPacketSize=192, bInterval=1)
            b.AddRange(new byte[] {
                7, DESC_ENDPOINT, 0x81, 0x0D,
                (byte)(PACKET_BYTES & 0xFF), (byte)(PACKET_BYTES >> 8),
                1
            });
            // CS Endpoint
            b.AddRange(new byte[] { 8, DESC_CS_ENDPOINT, 0x01, 0x00, 0x00, 0x00, 0, 0 });

            byte[] arr = b.ToArray();
            BinaryPrimitives.WriteUInt16LittleEndian(arr.AsSpan(2, 2), (ushort)arr.Length);
            return arr;
        }

        private static byte[] BuildStringDescriptor(string text)
        {
            byte[] utf16 = Encoding.Unicode.GetBytes(text);
            int len = Math.Min(254, 2 + utf16.Length);
            byte[] b = new byte[len];
            b[0] = (byte)len;
            b[1] = DESC_STRING;
            Buffer.BlockCopy(utf16, 0, b, 2, len - 2);
            return b;
        }

        private static byte[] Truncate(byte[] src, ushort maxLen)
        {
            if (src.Length <= maxLen) return src;
            byte[] dst = new byte[maxLen];
            Buffer.BlockCopy(src, 0, dst, 0, maxLen);
            return dst;
        }
    }

    /// <summary>
    /// USB/IP 1.1.1 local loopback server timed against Windows QueryInterruptTime bus frames.
    /// </summary>
    internal sealed class UsbIpMicServer : IDisposable
    {
        private const ushort USBIP_VERSION = 0x0111;
        private const ushort OP_REQ_IMPORT = 0x8003;
        private const ushort OP_REP_IMPORT = 0x0003;
        private const ushort OP_REQ_DEVLIST = 0x8005;
        private const ushort OP_REP_DEVLIST = 0x0005;

        private const uint CMD_SUBMIT = 1;
        private const uint CMD_UNLINK = 2;
        private const uint RET_SUBMIT = 3;
        private const uint RET_UNLINK = 4;
        private const uint DIR_OUT = 0;
        private const uint DIR_IN = 1;
        private const uint SPEED_FULL = 2;
        private const uint NO_ISO_PACKETS = 0xFFFFFFFF;
        private const int STATUS_CONN_RESET = -104;
        private const int STATUS_PIPE = -32;
        private const ulong TICKS_PER_FRAME = 10_000UL;

        private readonly Uac2CaptureDevice _device;
        private readonly Action<string> _log;
        private TcpListener _listener;
        private volatile bool _stopping;
        private readonly object _clientsLock = new object();
        private readonly List<TcpClient> _clients = new List<TcpClient>();
        private TcpClient _activeImportClient;

        public int Port { get; private set; }
        public Uac2CaptureDevice Device => _device;
        public bool HasActiveImportSession
        {
            get
            {
                lock (_clientsLock)
                {
                    return _activeImportClient != null;
                }
            }
        }

        private struct IsoPacketDesc
        {
            public uint Offset;
            public uint Length;
            public uint ActualLength;
            public int Status;
        }

        private sealed class PendingIsoJob
        {
            public uint Sequence;
            public uint TransferBufferLength;
            public uint StartFrame;
            public ulong EndFrame;
            public IsoPacketDesc[] Packets;
            public volatile bool Cancelled;
        }

        public UsbIpMicServer(Uac2CaptureDevice device, Action<string> log)
        {
            _device = device;
            _log = log;
        }

        public bool Start()
        {
            for (int p = VirtualMicConstants.DefaultListenPort; p <= VirtualMicConstants.DefaultListenPort + 16; p++)
            {
                try
                {
                    var listener = new TcpListener(IPAddress.Loopback, p);
                    listener.Start();
                    _listener = listener;
                    Port = p;
                    var acceptThread = new Thread(AcceptLoop) { IsBackground = true, Name = "IScreenUsbIpAccept" };
                    acceptThread.Start();
                    _log?.Invoke($"USB/IP server listening on 127.0.0.1:{Port}");
                    return true;
                }
                catch (SocketException) { }
            }
            return false;
        }

        private void AcceptLoop()
        {
            while (!_stopping)
            {
                TcpClient client;
                try
                {
                    client = _listener.AcceptTcpClient();
                }
                catch
                {
                    if (_stopping) return;
                    continue;
                }
                client.NoDelay = true;
                lock (_clientsLock) _clients.Add(client);
                var t = new Thread(() => ServeConnection(client)) { IsBackground = true, Name = "IScreenUsbIpSession" };
                t.Start();
            }
        }

        private void ServeConnection(TcpClient client)
        {
            try
            {
                client.NoDelay = true;
                try { client.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.KeepAlive, true); }
                catch { }
                NetworkStream stream = client.GetStream();
                stream.ReadTimeout = 15000;
                stream.WriteTimeout = 15000;

                byte[] opHdr = new byte[8];
                if (!ReadExact(stream, opHdr, 8)) return;
                ushort ver = BinaryPrimitives.ReadUInt16BigEndian(opHdr.AsSpan(0, 2));
                ushort code = BinaryPrimitives.ReadUInt16BigEndian(opHdr.AsSpan(2, 2));
                if (ver != USBIP_VERSION) return;

                if (code == OP_REQ_DEVLIST)
                {
                    byte[] reply = BuildDevListReply();
                    stream.Write(reply, 0, reply.Length);
                    stream.Flush();
                    return;
                }

                if (code == OP_REQ_IMPORT)
                {
                    byte[] busRaw = new byte[32];
                    if (!ReadExact(stream, busRaw, 32)) return;
                    int nul = Array.IndexOf(busRaw, (byte)0);
                    string busId = Encoding.ASCII.GetString(busRaw, 0, nul >= 0 ? nul : 32).Trim();
                    if (busId != VirtualMicConstants.BusId)
                    {
                        byte[] err = new byte[8];
                        WriteOpHeader(err, OP_REP_IMPORT, 1);
                        stream.Write(err, 0, 8);
                        return;
                    }

                    // Enforce strict single-import exclusivity (ST_DEV_BUSY = 2) so duplicate endpoints can never mount
                    lock (_clientsLock)
                    {
                        if (_activeImportClient != null)
                        {
                            byte[] busy = new byte[8];
                            WriteOpHeader(busy, OP_REP_IMPORT, 2);
                            stream.Write(busy, 0, 8);
                            stream.Flush();
                            _log?.Invoke("Rejected duplicate OP_REQ_IMPORT while 1-1 is already active.");
                            return;
                        }
                        _activeImportClient = client;
                    }

                    try
                    {
                        _device.ResetSession();
                        byte[] okReply = new byte[8 + 312];
                        WriteOpHeader(okReply, OP_REP_IMPORT, 0);
                        WriteUsbDeviceRecord(okReply.AsSpan(8, 312));
                        stream.Write(okReply, 0, okReply.Length);
                        stream.Flush();

                        stream.ReadTimeout = Timeout.Infinite;
                        stream.WriteTimeout = Timeout.Infinite;
                        client.ReceiveTimeout = 0;
                        client.SendTimeout = 0;
                        _log?.Invoke("USB/IP import session established for " + busId);
                        HandleUrbs(stream);
                        _log?.Invoke("USB/IP import session ended for " + busId);
                    }
                    finally
                    {
                        lock (_clientsLock)
                        {
                            if (_activeImportClient == client)
                                _activeImportClient = null;
                        }
                    }
                }
            }
            catch (Exception ex)
            {
                _log?.Invoke("ServeConnection exception: " + ex.Message);
            }
            finally
            {
                lock (_clientsLock) _clients.Remove(client);
                try { client.Close(); } catch { }
            }
        }

        private void HandleUrbs(NetworkStream stream)
        {
            object writeLock = new object();
            object schedLock = new object();
            var pending = new Dictionary<uint, PendingIsoJob>();
            var isoQueue = new Queue<PendingIsoJob>();
            var isoSignal = new AutoResetEvent(false);
            ulong isoNextFrame = 0;
            bool sessionStopping = false;

            VirtualMicNative.timeBeginPeriod(1);
            Thread isoWorker = new Thread(() =>
            {
                byte[] audioBuf = new byte[64 * 1024];
                byte[] frameBuf = new byte[48 + 64 * 1024 + 4096];
                try
                {
                    while (true)
                    {
                        PendingIsoJob job = null;
                        lock (schedLock)
                        {
                            if (isoQueue.Count > 0)
                                job = isoQueue.Dequeue();
                            else if (sessionStopping)
                                return;
                        }
                        if (job == null)
                        {
                            isoSignal.WaitOne(20);
                            continue;
                        }

                        if (!job.Cancelled && !WaitBusFrame(job.EndFrame, () => job.Cancelled || sessionStopping, isoSignal))
                        {
                            job.Cancelled = true;
                        }

                        int payloadLen = ComputeIsoPayloadLength(job.TransferBufferLength, job.Packets);
                        if (audioBuf.Length < payloadLen) audioBuf = new byte[payloadLen];
                        if (!job.Cancelled)
                        {
                            _device.ReadCaptureUrb(audioBuf, payloadLen);
                            int rem = payloadLen;
                            for (int i = 0; i < job.Packets.Length; i++)
                            {
                                int want = Math.Min((int)job.Packets[i].Length, rem);
                                job.Packets[i].ActualLength = (uint)want;
                                job.Packets[i].Status = 0;
                                rem -= want;
                            }
                        }

                        lock (writeLock)
                        {
                            bool claimed;
                            lock (schedLock)
                            {
                                claimed = pending.Remove(job.Sequence);
                                if (pending.Count == 0 && job.Cancelled)
                                    isoNextFrame = 0;
                            }
                            if (!claimed) continue;

                            int status = job.Cancelled ? STATUS_CONN_RESET : 0;
                            int actual = status == 0 ? payloadLen : 0;
                            uint errCount = status == 0 ? 0U : (uint)job.Packets.Length;
                            if (status != 0)
                            {
                                for (int i = 0; i < job.Packets.Length; i++)
                                {
                                    job.Packets[i].ActualLength = 0;
                                    job.Packets[i].Status = status;
                                }
                            }
                            int wireBytes = EncodeRetSubmit(
                                ref frameBuf, job.Sequence, status, (uint)actual,
                                job.StartFrame, (uint)job.Packets.Length, errCount,
                                audioBuf, actual, job.Packets);
                            try
                            {
                                stream.Write(frameBuf, 0, wireBytes);
                            }
                            catch { return; }
                        }
                    }
                }
                finally
                {
                    VirtualMicNative.timeEndPeriod(1);
                }
            })
            {
                IsBackground = true,
                Priority = ThreadPriority.Highest,
                Name = "IScreenUsbIpIsoIn"
            };
            isoWorker.Start();

            byte[] basicBuf = new byte[20];
            byte[] subBuf = new byte[28];
            byte[] unlinkBuf = new byte[28];
            byte[] syncReplyBuf = new byte[4096];

            try
            {
                while (!_stopping)
                {
                    if (!ReadExact(stream, basicBuf, 20)) break;
                    uint cmd = BinaryPrimitives.ReadUInt32BigEndian(basicBuf.AsSpan(0, 4));
                    uint seq = BinaryPrimitives.ReadUInt32BigEndian(basicBuf.AsSpan(4, 4));
                    uint dir = BinaryPrimitives.ReadUInt32BigEndian(basicBuf.AsSpan(12, 4));
                    uint ep = BinaryPrimitives.ReadUInt32BigEndian(basicBuf.AsSpan(16, 4));

                    if (cmd == CMD_SUBMIT)
                    {
                        if (!ReadExact(stream, subBuf, 28)) break;
                        uint transferLen = BinaryPrimitives.ReadUInt32BigEndian(subBuf.AsSpan(4, 4));
                        uint startFrame = BinaryPrimitives.ReadUInt32BigEndian(subBuf.AsSpan(8, 4));
                        uint numPkts = BinaryPrimitives.ReadUInt32BigEndian(subBuf.AsSpan(12, 4));
                        if (transferLen > 16 * 1024 * 1024) break;

                        byte[] outData = Array.Empty<byte>();
                        if (dir == DIR_OUT && transferLen > 0)
                        {
                            outData = new byte[transferLen];
                            if (!ReadExact(stream, outData, (int)transferLen)) break;
                        }

                        bool isIso = numPkts != NO_ISO_PACKETS && numPkts != 0;
                        IsoPacketDesc[] isoPkts = Array.Empty<IsoPacketDesc>();
                        if (isIso)
                        {
                            if (numPkts > 4096) break;
                            byte[] pktRaw = new byte[numPkts * 16];
                            if (!ReadExact(stream, pktRaw, pktRaw.Length)) break;
                            isoPkts = new IsoPacketDesc[numPkts];
                            for (int i = 0; i < numPkts; i++)
                            {
                                int o = i * 16;
                                isoPkts[i].Offset = BinaryPrimitives.ReadUInt32BigEndian(pktRaw.AsSpan(o, 4));
                                isoPkts[i].Length = BinaryPrimitives.ReadUInt32BigEndian(pktRaw.AsSpan(o + 4, 4));
                                isoPkts[i].ActualLength = BinaryPrimitives.ReadUInt32BigEndian(pktRaw.AsSpan(o + 8, 4));
                                isoPkts[i].Status = BinaryPrimitives.ReadInt32BigEndian(pktRaw.AsSpan(o + 12, 4));
                            }
                        }

                        if (ep == 0)
                        {
                            byte reqType = subBuf[20];
                            byte req = subBuf[21];
                            ushort wValue = BinaryPrimitives.ReadUInt16LittleEndian(subBuf.AsSpan(22, 2));
                            ushort wIndex = BinaryPrimitives.ReadUInt16LittleEndian(subBuf.AsSpan(24, 2));
                            ushort wLength = BinaryPrimitives.ReadUInt16LittleEndian(subBuf.AsSpan(26, 2));

                            var (inData, status) = _device.HandleControl(reqType, req, wValue, wIndex, wLength, outData);
                            if (status == 0)
                            {
                                bool isHaltClear = reqType == 0x02 && req == Uac2CaptureDevice.REQ_CLEAR_FEATURE && wValue == 0;
                                bool isCfgOrIface = (reqType == 0x01 && req == Uac2CaptureDevice.REQ_SET_INTERFACE) ||
                                                    (reqType == 0x00 && req == Uac2CaptureDevice.REQ_SET_CONFIGURATION);
                                if (isHaltClear || isCfgOrIface)
                                {
                                    lock (schedLock)
                                    {
                                        if (pending.Count == 0) isoNextFrame = 0;
                                    }
                                }
                            }

                            int actual;
                            byte[] payload;
                            int wirePayloadBytes;
                            if (status != 0)
                            {
                                actual = 0;
                                payload = Array.Empty<byte>();
                                wirePayloadBytes = 0;
                            }
                            else if (dir == DIR_OUT)
                            {
                                actual = outData.Length;
                                payload = Array.Empty<byte>();
                                wirePayloadBytes = 0;
                            }
                            else
                            {
                                actual = Math.Min(inData.Length, (int)transferLen);
                                payload = inData;
                                wirePayloadBytes = actual;
                            }

                            lock (writeLock)
                            {
                                int n = EncodeRetSubmit(
                                    ref syncReplyBuf, seq, status, (uint)actual,
                                    0, NO_ISO_PACKETS, 0, payload, wirePayloadBytes, Array.Empty<IsoPacketDesc>());
                                stream.Write(syncReplyBuf, 0, n);
                            }
                            continue;
                        }

                        if (ep == 1 && dir == DIR_IN && isIso)
                        {
                            GetHostBusTicks(out ulong coarse, out _);
                            ulong curFrame = coarse / TICKS_PER_FRAME;
                            uint clampedPkts = Math.Min(numPkts, 255U);

                            lock (schedLock)
                            {
                                ulong sFrame = (isoNextFrame > curFrame) ? isoNextFrame : (curFrame + 1UL);
                                ulong eFrame = sFrame + clampedPkts;
                                isoNextFrame = eFrame;

                                var job = new PendingIsoJob
                                {
                                    Sequence = seq,
                                    TransferBufferLength = transferLen,
                                    StartFrame = (uint)sFrame,
                                    EndFrame = eFrame,
                                    Packets = isoPkts
                                };
                                if (pending.TryGetValue(seq, out var prev))
                                    prev.Cancelled = true;
                                pending[seq] = job;
                                isoQueue.Enqueue(job);
                            }
                            isoSignal.Set();
                            continue;
                        }

                        // Unsupported endpoint -> pipe stall
                        for (int i = 0; i < isoPkts.Length; i++)
                        {
                            isoPkts[i].ActualLength = 0;
                            isoPkts[i].Status = STATUS_PIPE;
                        }
                        lock (writeLock)
                        {
                            int n = EncodeRetSubmit(
                                ref syncReplyBuf, seq, STATUS_PIPE, 0,
                                isIso ? startFrame : 0, isIso ? (uint)isoPkts.Length : NO_ISO_PACKETS,
                                (uint)isoPkts.Length, Array.Empty<byte>(), 0, isoPkts);
                            stream.Write(syncReplyBuf, 0, n);
                        }
                    }
                    else if (cmd == CMD_UNLINK)
                    {
                        if (!ReadExact(stream, unlinkBuf, 28)) break;
                        uint targetSeq = BinaryPrimitives.ReadUInt32BigEndian(unlinkBuf.AsSpan(0, 4));
                        lock (writeLock)
                        {
                            bool found = false;
                            lock (schedLock)
                            {
                                if (pending.TryGetValue(targetSeq, out var job))
                                {
                                    pending.Remove(targetSeq);
                                    job.Cancelled = true;
                                    found = true;
                                    if (pending.Count == 0) isoNextFrame = 0;
                                }
                            }
                            if (found) isoSignal.Set();

                            byte[] ulReply = new byte[48];
                            BinaryPrimitives.WriteUInt32BigEndian(ulReply.AsSpan(0, 4), RET_UNLINK);
                            BinaryPrimitives.WriteUInt32BigEndian(ulReply.AsSpan(4, 4), seq);
                            BinaryPrimitives.WriteInt32BigEndian(ulReply.AsSpan(20, 4), found ? STATUS_CONN_RESET : 0);
                            stream.Write(ulReply, 0, 48);
                        }
                    }
                    else
                    {
                        break;
                    }
                }
            }
            finally
            {
                lock (schedLock)
                {
                    sessionStopping = true;
                    foreach (var kv in pending.Values) kv.Cancelled = true;
                }
                isoSignal.Set();
                try { isoWorker.Join(2000); } catch { }
                isoSignal.Dispose();
                _device.ResetSession();
            }
        }

        private static bool WaitBusFrame(ulong endFrame, Func<bool> isCancelled, AutoResetEvent wakeEvent)
        {
            ulong targetTicks = endFrame * TICKS_PER_FRAME;
            while (true)
            {
                if (isCancelled()) return false;
                GetHostBusTicks(out ulong coarse, out ulong precise);
                if (coarse / TICKS_PER_FRAME >= endFrame) return true;

                if (precise + 25_000UL < targetTicks)
                {
                    int sleepMs = (int)Math.Min(15UL, (targetTicks - precise) / 10_000UL - 1UL);
                    if (sleepMs > 0) wakeEvent.WaitOne(sleepMs);
                }
                else
                {
                    Thread.Sleep(1);
                }
            }
        }

        private static void GetHostBusTicks(out ulong coarse, out ulong precise)
        {
            try
            {
                VirtualMicNative.QueryInterruptTimePrecise(out precise);
                VirtualMicNative.QueryInterruptTime(out coarse);
                if (coarse > precise) coarse = precise;
            }
            catch
            {
                ulong fallback = (ulong)(Stopwatch.GetTimestamp() * 10_000_000.0 / Stopwatch.Frequency);
                coarse = fallback;
                precise = fallback;
            }
        }

        private static int ComputeIsoPayloadLength(uint transferLen, IsoPacketDesc[] packets)
        {
            if (packets == null || packets.Length == 0) return (int)transferLen;
            long sum = 0;
            for (int i = 0; i < packets.Length; i++) sum += packets[i].Length;
            if (transferLen > 0 && sum > transferLen) sum = transferLen;
            return (int)Math.Min(sum, 16 * 1024 * 1024);
        }

        private static int EncodeRetSubmit(
            ref byte[] dst, uint seq, int status, uint actualLen,
            uint startFrame, uint numPkts, uint errCount,
            byte[] data, int dataBytes, IsoPacketDesc[] packets)
        {
            int copyBytes = (data != null && dataBytes > 0) ? Math.Min(dataBytes, data.Length) : 0;
            int isoCount = (numPkts != NO_ISO_PACKETS && packets != null) ? packets.Length : 0;
            int total = 48 + copyBytes + isoCount * 16;
            if (dst.Length < total) dst = new byte[total];
            Array.Clear(dst, 0, 48);
            BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(0, 4), RET_SUBMIT);
            BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(4, 4), seq);
            // [8..20] devid, direction, endpoint MUST be 0 in server replies
            BinaryPrimitives.WriteInt32BigEndian(dst.AsSpan(20, 4), status);
            BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(24, 4), actualLen);
            BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(28, 4), startFrame);
            BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(32, 4), numPkts);
            BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(36, 4), errCount);
            if (copyBytes > 0)
                Buffer.BlockCopy(data, 0, dst, 48, copyBytes);
            int pOff = 48 + copyBytes;
            for (int i = 0; i < isoCount; i++)
            {
                BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(pOff, 4), packets[i].Offset);
                BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(pOff + 4, 4), packets[i].Length);
                BinaryPrimitives.WriteUInt32BigEndian(dst.AsSpan(pOff + 8, 4), packets[i].ActualLength);
                BinaryPrimitives.WriteInt32BigEndian(dst.AsSpan(pOff + 12, 4), packets[i].Status);
                pOff += 16;
            }
            return total;
        }

        private static byte[] BuildDevListReply()
        {
            byte[] b = new byte[8 + 4 + 312 + 8];
            WriteOpHeader(b, OP_REP_DEVLIST, 0);
            BinaryPrimitives.WriteUInt32BigEndian(b.AsSpan(8, 4), 1); // 1 exported device
            WriteUsbDeviceRecord(b.AsSpan(12, 312));
            // 2 interfaces in active configuration: AudioControl (0x01,0x01,0x20) + AudioStreaming (0x01,0x02,0x20)
            b[324] = 0x01; b[325] = 0x01; b[326] = 0x20; b[327] = 0x00;
            b[328] = 0x01; b[329] = 0x02; b[320 + 10] = 0x20; b[320 + 11] = 0x00;
            return b;
        }

        private static void WriteOpHeader(Span<byte> dst, ushort code, uint status)
        {
            BinaryPrimitives.WriteUInt16BigEndian(dst.Slice(0, 2), USBIP_VERSION);
            BinaryPrimitives.WriteUInt16BigEndian(dst.Slice(2, 2), code);
            BinaryPrimitives.WriteUInt32BigEndian(dst.Slice(4, 4), status);
        }

        private static void WriteUsbDeviceRecord(Span<byte> dst)
        {
            dst.Clear();
            WriteFixedAscii(dst.Slice(0, 256), "/sys/devices/platform/iscreen-mic/" + VirtualMicConstants.BusId);
            WriteFixedAscii(dst.Slice(256, 32), VirtualMicConstants.BusId);
            BinaryPrimitives.WriteUInt32BigEndian(dst.Slice(288, 4), 1); // busnum
            BinaryPrimitives.WriteUInt32BigEndian(dst.Slice(292, 4), 1); // devnum
            BinaryPrimitives.WriteUInt32BigEndian(dst.Slice(296, 4), SPEED_FULL);
            BinaryPrimitives.WriteUInt16BigEndian(dst.Slice(300, 2), VirtualMicConstants.VendorId);
            BinaryPrimitives.WriteUInt16BigEndian(dst.Slice(302, 2), VirtualMicConstants.ProductId);
            BinaryPrimitives.WriteUInt16BigEndian(dst.Slice(304, 2), 0x0100);
            dst[306] = 0xEF; // bDeviceClass
            dst[307] = 0x02; // bDeviceSubClass
            dst[308] = 0x01; // bDeviceProtocol
            dst[309] = 1;    // bConfigurationValue
            dst[310] = 1;    // bNumConfigurations
            dst[311] = 2;    // bNumInterfaces
        }

        private static void WriteFixedAscii(Span<byte> dst, string value)
        {
            dst.Clear();
            byte[] bytes = Encoding.ASCII.GetBytes(value);
            bytes.AsSpan(0, Math.Min(bytes.Length, dst.Length)).CopyTo(dst);
        }

        private static bool ReadExact(Stream s, byte[] buf, int count)
        {
            int off = 0;
            while (off < count)
            {
                int n = s.Read(buf, off, count - off);
                if (n <= 0) return false;
                off += n;
            }
            return true;
        }

        public void Dispose()
        {
            _stopping = true;
            try { _listener?.Stop(); } catch { }
            lock (_clientsLock)
            {
                foreach (var c in _clients)
                {
                    try { c.Close(); } catch { }
                }
                _clients.Clear();
            }
        }
    }

    /// <summary>
    /// Direct Win32 SetupAPI + NewDev + VHCI IOCTL interop (zero external CLI or VC++ Redist dependency).
    /// Binary ABI verified against usbip2_ude.sys v0.9.8.1.
    /// </summary>
    internal static class UsbIpVhciInterop
    {
        public static bool TryGetVhciDevicePath(out string devicePath)
        {
            devicePath = null;
            Guid guid = VirtualMicNative.GUID_DEVINTERFACE_USBIP_VHCI;
            for (int attempt = 0; attempt < 3; attempt++)
            {
                int cr = VirtualMicNative.CM_Get_Device_Interface_List_SizeW(
                    out uint cch, ref guid, null, VirtualMicNative.CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
                if (cr != VirtualMicNative.CR_SUCCESS || cch <= 1) return false;

                char[] buf = new char[cch];
                cr = VirtualMicNative.CM_Get_Device_Interface_ListW(
                    ref guid, null, buf, cch, VirtualMicNative.CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
                if (cr == VirtualMicNative.CR_BUFFER_SMALL) continue;
                if (cr != VirtualMicNative.CR_SUCCESS) return false;

                int nul = Array.IndexOf(buf, '\0');
                string first = nul > 0 ? new string(buf, 0, nul) : new string(buf).TrimEnd('\0');
                if (!string.IsNullOrWhiteSpace(first))
                {
                    devicePath = first;
                    return true;
                }
                return false;
            }
            return false;
        }

        public static bool IsRoundBoardUsbPresent()
        {
            IntPtr hDevInfo = VirtualMicNative.SetupDiGetClassDevsW(
                IntPtr.Zero, "USB", IntPtr.Zero, VirtualMicNative.DIGCF_ALLCLASSES | VirtualMicNative.DIGCF_PRESENT);
            if (hDevInfo == IntPtr.Zero || hDevInfo == new IntPtr(-1)) return false;
            try
            {
                var dd = new VirtualMicNative.SP_DEVINFO_DATA
                {
                    cbSize = (uint)Marshal.SizeOf<VirtualMicNative.SP_DEVINFO_DATA>()
                };
                var sb = new StringBuilder(512);
                for (uint i = 0; VirtualMicNative.SetupDiEnumDeviceInfo(hDevInfo, i, ref dd); i++)
                {
                    sb.Clear();
                    if (VirtualMicNative.CM_Get_Device_IDW(dd.DevInst, sb, sb.Capacity, 0) == VirtualMicNative.CR_SUCCESS)
                    {
                        string id = sb.ToString();
                        if (id.StartsWith(@"USB\VID_1A86&PID_55D2\", StringComparison.OrdinalIgnoreCase))
                            return true;
                    }
                }
                return false;
            }
            finally
            {
                VirtualMicNative.SetupDiDestroyDeviceInfoList(hDevInfo);
            }
        }

        public static int AttachLocalMic(int tcpPort, Action<string> log)
        {
            if (!TryGetVhciDevicePath(out string path))
            {
                log?.Invoke("VHCI device interface not present.");
                return 0;
            }

            IntPtr hDev = VirtualMicNative.CreateFileW(
                path,
                VirtualMicNative.GENERIC_READ | VirtualMicNative.GENERIC_WRITE,
                VirtualMicNative.FILE_SHARE_READ | VirtualMicNative.FILE_SHARE_WRITE,
                IntPtr.Zero, VirtualMicNative.OPEN_EXISTING, VirtualMicNative.FILE_ATTRIBUTE_NORMAL, IntPtr.Zero);
            if (hDev == IntPtr.Zero || hDev == new IntPtr(-1))
            {
                log?.Invoke("Open VHCI failed: " + Marshal.GetLastWin32Error());
                return 0;
            }

            try
            {
                // Cancel any pending kernel reattach attempts and detach stale ports before attaching
                StopAttachAttemptsHandle(hDev, tcpPort.ToString());
                foreach (int oldPort in FindOwnImportedPorts(hDev, tcpPort))
                {
                    DetachPortHandle(hDev, oldPort);
                }

                // Use dedicated zero-copy receive thread mode first (designed for isochronous streaming), fallback to low-latency
                foreach (bool lowLatency in new[] { false, true })
                {
                    byte[] buf = BuildPluginHardwareBuffer("127.0.0.1", tcpPort.ToString(), VirtualMicConstants.BusId, lowLatency);
                    if (VirtualMicNative.DeviceIoControl(
                            hDev, VirtualMicNative.IOCTL_PLUGIN_HARDWARE_ONCE,
                            buf, buf.Length, buf, 8, out int returned, IntPtr.Zero) && returned == 8)
                    {
                        int port = BinaryPrimitives.ReadInt32LittleEndian(buf.AsSpan(4, 4));
                        if (port > 0)
                        {
                            log?.Invoke($"Attached iScreen Microphone on VHCI port {port} (lowLatency={lowLatency})");
                            return port;
                        }
                    }
                    else
                    {
                        log?.Invoke($"PLUGIN_HARDWARE_ONCE (lowLatency={lowLatency}) err={Marshal.GetLastWin32Error()}");
                    }
                }
                return 0;
            }
            finally
            {
                VirtualMicNative.CloseHandle(hDev);
            }
        }

        public static bool IsOwnMicStillImported(int expectedPort, int tcpPort)
        {
            if (!TryGetVhciDevicePath(out string path)) return false;
            IntPtr hDev = VirtualMicNative.CreateFileW(
                path,
                VirtualMicNative.GENERIC_READ | VirtualMicNative.GENERIC_WRITE,
                VirtualMicNative.FILE_SHARE_READ | VirtualMicNative.FILE_SHARE_WRITE,
                IntPtr.Zero, VirtualMicNative.OPEN_EXISTING, VirtualMicNative.FILE_ATTRIBUTE_NORMAL, IntPtr.Zero);
            if (hDev == IntPtr.Zero || hDev == new IntPtr(-1)) return false;
            try
            {
                var ports = FindOwnImportedPorts(hDev, tcpPort);
                return expectedPort > 0 ? ports.Contains(expectedPort) : ports.Count > 0;
            }
            finally
            {
                VirtualMicNative.CloseHandle(hDev);
            }
        }

        public static void DetachOwnMic(int knownPort, int tcpPort, Action<string> log)
        {
            if (!TryGetVhciDevicePath(out string path)) return;
            IntPtr hDev = VirtualMicNative.CreateFileW(
                path,
                VirtualMicNative.GENERIC_READ | VirtualMicNative.GENERIC_WRITE,
                VirtualMicNative.FILE_SHARE_READ | VirtualMicNative.FILE_SHARE_WRITE,
                IntPtr.Zero, VirtualMicNative.OPEN_EXISTING, VirtualMicNative.FILE_ATTRIBUTE_NORMAL, IntPtr.Zero);
            if (hDev == IntPtr.Zero || hDev == new IntPtr(-1)) return;
            try
            {
                if (tcpPort > 0)
                    StopAttachAttemptsHandle(hDev, tcpPort.ToString());
                var ports = FindOwnImportedPorts(hDev, tcpPort);
                if (knownPort > 0 && !ports.Contains(knownPort)) ports.Add(knownPort);
                foreach (int p in ports)
                {
                    if (DetachPortHandle(hDev, p))
                        log?.Invoke($"Detached iScreen Microphone from VHCI port {p}");
                }
            }
            finally
            {
                VirtualMicNative.CloseHandle(hDev);
            }
        }

        /// <summary>
        /// Exact 1108-byte (0x0454) stop_attach_attempts buffer matching usbip2_ude.sys v0.9.8.1.
        /// Stops kernel background ReattachFirstDelay timers so duplicate ports never reconnect behind our back.
        /// </summary>
        private static void StopAttachAttemptsHandle(IntPtr hDev, string servicePort)
        {
            byte[] buf = new byte[1108];
            BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(0, 4), 1108U);
            WriteAsciiZ(buf.AsSpan(12, 32), VirtualMicConstants.BusId);
            WriteAsciiZ(buf.AsSpan(44, 32), servicePort);
            WriteAsciiZ(buf.AsSpan(76, 1025), "127.0.0.1");
            VirtualMicNative.DeviceIoControl(
                hDev, VirtualMicNative.IOCTL_STOP_ATTACH_ATTEMPTS,
                buf, 1108, buf, 1108, out _, IntPtr.Zero);
        }

        private static bool DetachPortHandle(IntPtr hDev, int port)
        {
            byte[] req = new byte[8];
            BinaryPrimitives.WriteUInt32LittleEndian(req.AsSpan(0, 4), 8U);
            BinaryPrimitives.WriteInt32LittleEndian(req.AsSpan(4, 4), port);
            return VirtualMicNative.DeviceIoControl(
                hDev, VirtualMicNative.IOCTL_PLUGOUT_HARDWARE,
                req, 8, null, 0, out _, IntPtr.Zero);
        }

        private static string ReadAsciiZ(ReadOnlySpan<byte> span)
        {
            int nul = span.IndexOf((byte)0);
            return Encoding.ASCII.GetString(nul >= 0 ? span.Slice(0, nul) : span).Trim();
        }

        private static List<int> FindOwnImportedPorts(IntPtr hDev, int tcpPort)
        {
            var result = new List<int>();
            string portStr = tcpPort > 0 ? tcpPort.ToString() : "";
            const int itemSize = 1132;
            const int sizeofSingleStruct = 4 + itemSize; // 0x0470 = 1136 in v0.9.8.1
            for (int count = 8; count <= 128; count *= 2)
            {
                byte[] buf = new byte[4 + count * itemSize];
                BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(0, 4), (uint)sizeofSingleStruct);
                if (VirtualMicNative.DeviceIoControl(
                        hDev, VirtualMicNative.IOCTL_GET_IMPORTED_DEVICES,
                        buf, 4, buf, buf.Length, out int returned, IntPtr.Zero))
                {
                    if (returned >= 4 && ((returned - 4) % itemSize) == 0)
                    {
                        int n = (returned - 4) / itemSize;
                        for (int i = 0; i < n; i++)
                        {
                            int baseOff = 4 + i * itemSize;
                            int port = BinaryPrimitives.ReadInt32LittleEndian(buf.AsSpan(baseOff, 4));
                            if (port <= 0) continue;

                            ushort vid = BinaryPrimitives.ReadUInt16LittleEndian(buf.AsSpan(baseOff + 1108, 2));
                            ushort pid = BinaryPrimitives.ReadUInt16LittleEndian(buf.AsSpan(baseOff + 1110, 2));
                            bool matchVidPid = vid == VirtualMicConstants.VendorId &&
                                (pid == VirtualMicConstants.ProductId || pid == VirtualMicConstants.LegacyProductId);

                            string busId = ReadAsciiZ(buf.AsSpan(baseOff + 8, 32));
                            string svc = ReadAsciiZ(buf.AsSpan(baseOff + 40, 32));
                            string host = ReadAsciiZ(buf.AsSpan(baseOff + 72, 64));
                            bool matchLoc = busId == VirtualMicConstants.BusId &&
                                            host == "127.0.0.1" &&
                                            (string.IsNullOrEmpty(portStr) || svc == portStr || svc == "3249");

                            if (matchVidPid || matchLoc)
                            {
                                result.Add(port);
                            }
                        }
                    }
                    break;
                }
                if (Marshal.GetLastWin32Error() != 122) // ERROR_INSUFFICIENT_BUFFER
                    break;
            }
            return result;
        }

        /// <summary>
        /// Exact 1124-byte (0x0464) plugin_hardware buffer matching usbip2_ude.sys v0.9.8.1.
        /// </summary>
        private static byte[] BuildPluginHardwareBuffer(string host, string servicePort, string busId, bool lowLatency)
        {
            byte[] buf = new byte[1124];
            BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(0, 4), 1124U);
            WriteAsciiZ(buf.AsSpan(12, 32), busId);
            WriteAsciiZ(buf.AsSpan(44, 32), servicePort);
            WriteAsciiZ(buf.AsSpan(76, 1025), host);
            // Explicitly set serial ("ISCREENMIC01") so usbip2_ude gives a stable PnP InstanceId without needing a reboot
            WriteAsciiZ(buf.AsSpan(1104, 16), VirtualMicConstants.DeviceSerial);
            buf[1120] = lowLatency ? (byte)1 : (byte)0;
            return buf;
        }

        public static void RemoveDuplicateOrLegacyMicDevices(Action<string> log)
        {
            IntPtr hDevInfo = VirtualMicNative.SetupDiGetClassDevsW(
                IntPtr.Zero, "USB", IntPtr.Zero, VirtualMicNative.DIGCF_ALLCLASSES);
            if (hDevInfo == IntPtr.Zero || hDevInfo == new IntPtr(-1)) return;
            var toRemove = new List<string>();
            try
            {
                var dd = new VirtualMicNative.SP_DEVINFO_DATA
                {
                    cbSize = (uint)Marshal.SizeOf<VirtualMicNative.SP_DEVINFO_DATA>()
                };
                var sb = new StringBuilder(512);
                string keepPrefix = $@"USB\VID_{VirtualMicConstants.VendorId:X4}&PID_{VirtualMicConstants.ProductId:X4}\{VirtualMicConstants.DeviceSerial}";
                string legacyRoot = $@"USB\VID_{VirtualMicConstants.VendorId:X4}&PID_{VirtualMicConstants.LegacyProductId:X4}\";
                string curRoot = $@"USB\VID_{VirtualMicConstants.VendorId:X4}&PID_{VirtualMicConstants.ProductId:X4}\";

                for (uint i = 0; VirtualMicNative.SetupDiEnumDeviceInfo(hDevInfo, i, ref dd); i++)
                {
                    sb.Clear();
                    if (VirtualMicNative.CM_Get_Device_IDW(dd.DevInst, sb, sb.Capacity, 0) != VirtualMicNative.CR_SUCCESS)
                        continue;
                    string id = sb.ToString();
                    if (id.StartsWith(legacyRoot, StringComparison.OrdinalIgnoreCase) ||
                        id.StartsWith(curRoot, StringComparison.OrdinalIgnoreCase))
                    {
                        toRemove.Add(id);
                    }
                }
            }
            finally
            {
                VirtualMicNative.SetupDiDestroyDeviceInfoList(hDevInfo);
            }

            if (toRemove.Count == 0) return;
            string pnputil = Path.Combine(Environment.SystemDirectory, "pnputil.exe");
            foreach (string inst in toRemove)
            {
                try
                {
                    var psi = new ProcessStartInfo
                    {
                        FileName = pnputil,
                        Arguments = $"/remove-device \"{inst}\" /subtree",
                        UseShellExecute = false,
                        CreateNoWindow = true
                    };
                    using (Process p = Process.Start(psi))
                    {
                        p?.WaitForExit(10000);
                    }
                    log?.Invoke("Removed stale USB audio instance: " + inst);
                }
                catch { }
            }
        }

        private static void WriteAsciiZ(Span<byte> dst, string s)
        {
            dst.Clear();
            byte[] b = Encoding.ASCII.GetBytes(s);
            b.AsSpan(0, Math.Min(b.Length, dst.Length - 1)).CopyTo(dst);
        }

        public static bool InstallRootDevnodeAndDriver(string infPath, string hardwareId, Action<string> log)
        {
            string fullInf = Path.GetFullPath(infPath);
            var className = new StringBuilder(64);
            if (!VirtualMicNative.SetupDiGetINFClassW(fullInf, out Guid classGuid, className, (uint)className.Capacity, IntPtr.Zero))
            {
                log?.Invoke("SetupDiGetINFClassW failed: " + Marshal.GetLastWin32Error());
                return false;
            }

            // If ROOT\USBIP_WIN2\UDE node already exists, simply update its driver
            if (TryGetVhciDevicePath(out _))
            {
                VirtualMicNative.UpdateDriverForPlugAndPlayDevicesW(
                    IntPtr.Zero, hardwareId, fullInf, VirtualMicNative.INSTALLFLAG_FORCE, out _);
                return true;
            }

            IntPtr devList = VirtualMicNative.SetupDiCreateDeviceInfoList(ref classGuid, IntPtr.Zero);
            if (devList == IntPtr.Zero || devList == new IntPtr(-1))
            {
                log?.Invoke("SetupDiCreateDeviceInfoList failed: " + Marshal.GetLastWin32Error());
                return false;
            }

            try
            {
                var devData = new VirtualMicNative.SP_DEVINFO_DATA
                {
                    cbSize = (uint)Marshal.SizeOf<VirtualMicNative.SP_DEVINFO_DATA>()
                };
                if (!VirtualMicNative.SetupDiCreateDeviceInfoW(
                        devList, className.ToString(), ref classGuid, null, IntPtr.Zero,
                        VirtualMicNative.DICD_GENERATE_ID, ref devData))
                {
                    log?.Invoke("SetupDiCreateDeviceInfoW failed: " + Marshal.GetLastWin32Error());
                    return false;
                }

                byte[] multiSz = Encoding.Unicode.GetBytes(hardwareId + "\0\0");
                if (!VirtualMicNative.SetupDiSetDeviceRegistryPropertyW(
                        devList, ref devData, VirtualMicNative.SPDRP_HARDWAREID, multiSz, (uint)multiSz.Length))
                {
                    log?.Invoke("SetupDiSetDeviceRegistryPropertyW failed: " + Marshal.GetLastWin32Error());
                    return false;
                }

                if (!VirtualMicNative.SetupDiCallClassInstaller(VirtualMicNative.DIF_REGISTERDEVICE, devList, ref devData))
                {
                    log?.Invoke("SetupDiCallClassInstaller(REGISTER) failed: " + Marshal.GetLastWin32Error());
                    return false;
                }

                if (!VirtualMicNative.UpdateDriverForPlugAndPlayDevicesW(
                        IntPtr.Zero, hardwareId, fullInf, VirtualMicNative.INSTALLFLAG_FORCE, out bool rebootReq))
                {
                    int err = Marshal.GetLastWin32Error();
                    log?.Invoke("UpdateDriverForPlugAndPlayDevicesW failed: " + err);
                    VirtualMicNative.SetupDiCallClassInstaller(VirtualMicNative.DIF_REMOVE, devList, ref devData);
                    return false;
                }

                log?.Invoke($"Installed UDE devnode {hardwareId} (rebootReq={rebootReq})");
                return true;
            }
            finally
            {
                VirtualMicNative.SetupDiDestroyDeviceInfoList(devList);
            }
        }
    }

    /// <summary>
    /// Windows Service ("IScreenAudio") running as LocalSystem.
    /// Automatically attaches "iScreen Microphone" whenever the T5AI round screen USB is plugged in,
    /// and detaches it when unplugged or on shutdown — zero UAC prompts after initial provisioning.
    /// </summary>
    internal static class VirtualMicServiceHost
    {
        private static IntPtr _statusHandle = IntPtr.Zero;
        private static uint _checkPoint = 1;
        private static readonly ManualResetEventSlim _stopEvent = new ManualResetEventSlim(false);
        private static VirtualMicNative.ServiceMainProc _serviceMainPin;
        private static VirtualMicNative.HandlerExProc _handlerPin;

        public static int RunService()
        {
            _serviceMainPin = ServiceMain;
            IntPtr namePtr = Marshal.StringToHGlobalUni(VirtualMicConstants.ServiceName);
            try
            {
                var table = new VirtualMicNative.SERVICE_TABLE_ENTRYW[2];
                table[0].lpServiceName = namePtr;
                table[0].lpServiceProc = Marshal.GetFunctionPointerForDelegate(_serviceMainPin);
                table[1].lpServiceName = IntPtr.Zero;
                table[1].lpServiceProc = IntPtr.Zero;

                if (!VirtualMicNative.StartServiceCtrlDispatcherW(table))
                    return Marshal.GetLastWin32Error();
                return 0;
            }
            finally
            {
                Marshal.FreeHGlobal(namePtr);
            }
        }

        private static void LogService(string line)
        {
            try
            {
                string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "iScreen");
                Directory.CreateDirectory(dir);
                File.AppendAllText(
                    Path.Combine(dir, "audio-service.log"),
                    $"[{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff}] {line}{Environment.NewLine}",
                    Encoding.UTF8);
            }
            catch { }
        }

        private static void ServiceMain(uint argc, IntPtr argv)
        {
            _handlerPin = ControlHandler;
            _statusHandle = VirtualMicNative.RegisterServiceCtrlHandlerExW(
                VirtualMicConstants.ServiceName, _handlerPin, IntPtr.Zero);
            if (_statusHandle == IntPtr.Zero) return;

            ReportStatus(VirtualMicNative.SERVICE_START_PENDING, 10000);
            LogService("IScreenAudio service starting.");

            using (var shm = new VirtualMicShmServer())
            {
                if (!shm.CreateOrOpen(LogService))
                {
                    LogService("Failed to create shared memory.");
                    ReportStatus(VirtualMicNative.SERVICE_STOPPED, 0);
                    return;
                }

                var uacDevice = new Uac2CaptureDevice(shm);
                using (var server = new UsbIpMicServer(uacDevice, LogService))
                {
                    if (!server.Start())
                    {
                        LogService("Failed to bind USB/IP server.");
                        ReportStatus(VirtualMicNative.SERVICE_STOPPED, 0);
                        return;
                    }

                    ReportStatus(VirtualMicNative.SERVICE_RUNNING, 0);
                    int attachedPort = 0;
                    long lastVerifyMs = 0;
                    long lastAttachMs = 0;

                    try
                    {
                        while (!_stopEvent.IsSet)
                        {
                            bool boardPlugged = UsbIpVhciInterop.IsRoundBoardUsbPresent();
                            long nowMs = Environment.TickCount64;

                            if (boardPlugged)
                            {
                                if (attachedPort > 0 && nowMs - lastAttachMs >= 3500 && nowMs - lastVerifyMs >= 3000)
                                {
                                    lastVerifyMs = nowMs;
                                    if (!server.HasActiveImportSession)
                                    {
                                        LogService("USB/IP session inactive; stopping stale timers and resetting VHCI port.");
                                        UsbIpVhciInterop.DetachOwnMic(attachedPort, server.Port, LogService);
                                        Thread.Sleep(300);
                                        attachedPort = 0;
                                    }
                                }
                                if (attachedPort <= 0)
                                {
                                    attachedPort = UsbIpVhciInterop.AttachLocalMic(server.Port, LogService);
                                    lastAttachMs = Environment.TickCount64;
                                    lastVerifyMs = lastAttachMs;
                                }
                            }
                            else if (attachedPort > 0)
                            {
                                UsbIpVhciInterop.DetachOwnMic(attachedPort, server.Port, LogService);
                                attachedPort = 0;
                            }

                            shm.UpdateHeartbeat(attachedPort > 0 && server.HasActiveImportSession, uacDevice.CaptureActive, server.Port);
                            _stopEvent.Wait(400);
                        }
                    }
                    finally
                    {
                        ReportStatus(VirtualMicNative.SERVICE_STOP_PENDING, 10000);
                        UsbIpVhciInterop.DetachOwnMic(attachedPort, server.Port, LogService);
                        shm.UpdateHeartbeat(false, false, server.Port);
                        LogService("IScreenAudio service stopped.");
                    }
                }
            }

            ReportStatus(VirtualMicNative.SERVICE_STOPPED, 0);
        }

        private static uint ControlHandler(uint control, uint eventType, IntPtr eventData, IntPtr context)
        {
            if (control == VirtualMicNative.SERVICE_CONTROL_STOP ||
                control == VirtualMicNative.SERVICE_CONTROL_SHUTDOWN)
            {
                _stopEvent.Set();
                return VirtualMicNative.NO_ERROR;
            }
            if (control == VirtualMicNative.SERVICE_CONTROL_INTERROGATE)
                return VirtualMicNative.NO_ERROR;
            return VirtualMicNative.ERROR_CALL_NOT_IMPLEMENTED;
        }

        private static void ReportStatus(uint currentState, uint waitHintMs)
        {
            if (_statusHandle == IntPtr.Zero) return;
            var st = new VirtualMicNative.SERVICE_STATUS
            {
                dwServiceType = VirtualMicNative.SERVICE_WIN32_OWN_PROCESS,
                dwCurrentState = currentState,
                dwControlsAccepted = currentState == VirtualMicNative.SERVICE_RUNNING
                    ? (VirtualMicNative.SERVICE_ACCEPT_STOP | VirtualMicNative.SERVICE_ACCEPT_SHUTDOWN)
                    : 0U,
                dwWin32ExitCode = VirtualMicNative.NO_ERROR,
                dwCheckPoint = (currentState == VirtualMicNative.SERVICE_RUNNING || currentState == VirtualMicNative.SERVICE_STOPPED)
                    ? 0U
                    : _checkPoint++,
                dwWaitHint = waitHintMs
            };
            VirtualMicNative.SetServiceStatus(_statusHandle, ref st);
        }
    }

    /// <summary>
    /// One-time elevated provisioner ("iScreen.exe --provision-audio").
    /// Stages embedded WHQL usbip2 drivers, creates ROOT\USBIP_WIN2\UDE, and registers/starts IScreenAudio service.
    /// </summary>
    internal static class VirtualMicProvisioner
    {
        private static readonly string[] EmbeddedDriverFiles =
        {
            "usbip2_filter.cat",
            "usbip2_filter.inf",
            "usbip2_filter.sys",
            "usbip2_ude.cat",
            "usbip2_ude.inf",
            "usbip2_ude.sys",
            "LICENSE-usbip-win2.txt"
        };

        private static void LogProvision(string msg)
        {
            string formatted = $"[{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff}] {msg}{Environment.NewLine}";
            try
            {
                string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "iScreen");
                Directory.CreateDirectory(dir);
                File.AppendAllText(Path.Combine(dir, "provision.log"), formatted, Encoding.UTF8);
            }
            catch { }
            try
            {
                File.AppendAllText(Path.Combine(Path.GetTempPath(), "iscreen-provision.log"), formatted, Encoding.UTF8);
            }
            catch { }
        }

        public static int RunElevatedProvision()
        {
            try
            {
                LogProvision("=== Starting one-time iScreen Microphone provisioning ===");
                string progRoot = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "iScreen");
                string drvDir = Path.Combine(progRoot, "drivers", "usbip");
                Directory.CreateDirectory(drvDir);

                Assembly asm = Assembly.GetExecutingAssembly();
                foreach (string file in EmbeddedDriverFiles)
                {
                    using (Stream s = asm.GetManifestResourceStream("drv." + file))
                    {
                        if (s == null)
                        {
                            LogProvision("Missing embedded resource drv." + file);
                            return 2;
                        }
                        string target = Path.Combine(drvDir, file);
                        using (FileStream fs = File.Create(target))
                        {
                            s.CopyTo(fs);
                        }
                    }
                }

                // 1. Install WHQL upper filter driver via pnputil
                string filterInf = Path.Combine(drvDir, "usbip2_filter.inf");
                string pnputil = Path.Combine(Environment.SystemDirectory, "pnputil.exe");
                int pnpCode = RunHiddenProcess(pnputil, $"/add-driver \"{filterInf}\" /install", out string pnpOut);
                LogProvision($"pnputil filter exit={pnpCode} out={pnpOut}");

                // 2. Install WHQL UDE virtual host controller devnode
                string udeInf = Path.Combine(drvDir, "usbip2_ude.inf");
                if (!UsbIpVhciInterop.InstallRootDevnodeAndDriver(udeInf, VirtualMicConstants.RootVhciHardwareId, LogProvision))
                {
                    LogProvision("InstallRootDevnodeAndDriver failed.");
                    return 3;
                }

                bool vhciReady = false;
                for (int i = 0; i < 60; i++)
                {
                    if (UsbIpVhciInterop.TryGetVhciDevicePath(out string vpath))
                    {
                        LogProvision("VHCI ready: " + vpath);
                        vhciReady = true;
                        break;
                    }
                    Thread.Sleep(100);
                }
                if (!vhciReady)
                {
                    LogProvision("Timed out waiting for VHCI device interface.");
                    return 4;
                }

                // 3. Stop existing service (detaches old USB device), clean up legacy/duplicate PnP nodes, and copy host exe
                StopExistingServiceIfRunning();
                UsbIpVhciInterop.DetachOwnMic(0, VirtualMicConstants.DefaultListenPort, LogProvision);
                UsbIpVhciInterop.RemoveDuplicateOrLegacyMicDevices(LogProvision);
                string currentExe = Environment.ProcessPath;
                string serviceExe = Path.Combine(progRoot, "iScreenAudioHost.exe");
                if (!string.Equals(Path.GetFullPath(currentExe), Path.GetFullPath(serviceExe), StringComparison.OrdinalIgnoreCase))
                {
                    File.Copy(currentExe, serviceExe, true);
                }

                // 4. Register & start IScreenAudio Windows Service with IU start permissions
                if (!InstallAndStartService(serviceExe))
                {
                    LogProvision("InstallAndStartService failed.");
                    return 5;
                }

                LogProvision("=== Provisioning succeeded ===");
                return 0;
            }
            catch (Exception ex)
            {
                LogProvision("Provision exception: " + ex);
                return 1;
            }
        }

        public static int RunElevatedUninstall()
        {
            try
            {
                StopExistingServiceIfRunning();
                IntPtr scm = VirtualMicNative.OpenSCManagerW(null, null, VirtualMicNative.SC_MANAGER_CONNECT);
                if (scm != IntPtr.Zero)
                {
                    IntPtr svc = VirtualMicNative.OpenServiceW(scm, VirtualMicConstants.ServiceName, VirtualMicNative.DELETE);
                    if (svc != IntPtr.Zero)
                    {
                        VirtualMicNative.DeleteService(svc);
                        VirtualMicNative.CloseServiceHandle(svc);
                    }
                    VirtualMicNative.CloseServiceHandle(scm);
                }
                return 0;
            }
            catch { return 1; }
        }

        private static void StopExistingServiceIfRunning()
        {
            IntPtr scm = VirtualMicNative.OpenSCManagerW(null, null, VirtualMicNative.SC_MANAGER_CONNECT);
            if (scm == IntPtr.Zero) return;
            try
            {
                IntPtr svc = VirtualMicNative.OpenServiceW(
                    scm, VirtualMicConstants.ServiceName,
                    VirtualMicNative.SERVICE_STOP | VirtualMicNative.SERVICE_QUERY_STATUS);
                if (svc == IntPtr.Zero) return;
                try
                {
                    VirtualMicNative.ControlService(svc, VirtualMicNative.SERVICE_CONTROL_STOP, out _);
                    for (int i = 0; i < 60; i++)
                    {
                        if (VirtualMicNative.QueryServiceStatus(svc, out var st) &&
                            st.dwCurrentState == VirtualMicNative.SERVICE_STOPPED)
                            break;
                        Thread.Sleep(150);
                    }
                }
                finally
                {
                    VirtualMicNative.CloseServiceHandle(svc);
                }
            }
            finally
            {
                VirtualMicNative.CloseServiceHandle(scm);
            }
        }

        private static bool InstallAndStartService(string serviceExe)
        {
            IntPtr scm = VirtualMicNative.OpenSCManagerW(
                null, null, VirtualMicNative.SC_MANAGER_CONNECT | VirtualMicNative.SC_MANAGER_CREATE_SERVICE);
            if (scm == IntPtr.Zero) return false;
            try
            {
                string binPath = $"\"{serviceExe}\" --audio-service";
                IntPtr svc = VirtualMicNative.OpenServiceW(scm, VirtualMicConstants.ServiceName, VirtualMicNative.SERVICE_ALL_ACCESS);
                if (svc != IntPtr.Zero)
                {
                    VirtualMicNative.ChangeServiceConfigW(
                        svc, VirtualMicNative.SERVICE_WIN32_OWN_PROCESS,
                        VirtualMicNative.SERVICE_AUTO_START, VirtualMicNative.SERVICE_ERROR_NORMAL,
                        binPath, null, IntPtr.Zero, null, null, null, VirtualMicConstants.ServiceDisplayName);
                }
                else
                {
                    svc = VirtualMicNative.CreateServiceW(
                        scm, VirtualMicConstants.ServiceName, VirtualMicConstants.ServiceDisplayName,
                        VirtualMicNative.SERVICE_ALL_ACCESS, VirtualMicNative.SERVICE_WIN32_OWN_PROCESS,
                        VirtualMicNative.SERVICE_AUTO_START, VirtualMicNative.SERVICE_ERROR_NORMAL,
                        binPath, null, IntPtr.Zero, null, null, null);
                }
                if (svc == IntPtr.Zero) return false;

                try
                {
                    var desc = new VirtualMicNative.SERVICE_DESCRIPTIONW { lpDescription = VirtualMicConstants.ServiceDescription };
                    IntPtr pDesc = Marshal.AllocHGlobal(Marshal.SizeOf(desc));
                    try
                    {
                        Marshal.StructureToPtr(desc, pDesc, false);
                        VirtualMicNative.ChangeServiceConfig2W(svc, VirtualMicNative.SERVICE_CONFIG_DESCRIPTION, pDesc);
                    }
                    finally { Marshal.FreeHGlobal(pDesc); }

                    var actions = new VirtualMicNative.SC_ACTION[]
                    {
                        new VirtualMicNative.SC_ACTION { Type = 1, Delay = 3000 },
                        new VirtualMicNative.SC_ACTION { Type = 1, Delay = 5000 }
                    };
                    IntPtr pActs = Marshal.AllocHGlobal(Marshal.SizeOf<VirtualMicNative.SC_ACTION>() * actions.Length);
                    try
                    {
                        for (int i = 0; i < actions.Length; i++)
                            Marshal.StructureToPtr(actions[i], IntPtr.Add(pActs, i * Marshal.SizeOf<VirtualMicNative.SC_ACTION>()), false);
                        var fa = new VirtualMicNative.SERVICE_FAILURE_ACTIONSW
                        {
                            dwResetPeriod = 86400,
                            cActions = (uint)actions.Length,
                            lpsaActions = pActs
                        };
                        IntPtr pFa = Marshal.AllocHGlobal(Marshal.SizeOf(fa));
                        try
                        {
                            Marshal.StructureToPtr(fa, pFa, false);
                            VirtualMicNative.ChangeServiceConfig2W(svc, VirtualMicNative.SERVICE_CONFIG_FAILURE_ACTIONS, pFa);
                        }
                        finally { Marshal.FreeHGlobal(pFa); }
                    }
                    finally { Marshal.FreeHGlobal(pActs); }

                    // Grant Interactive Users (IU) permission to start/query the service without UAC
                    const string svcSddl = "D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWRPWPLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)";
                    if (VirtualMicNative.ConvertStringSecurityDescriptorToSecurityDescriptorW(
                            svcSddl, VirtualMicNative.SDDL_REVISION_1, out IntPtr sd, out _))
                    {
                        try { VirtualMicNative.SetServiceObjectSecurity(svc, VirtualMicNative.DACL_SECURITY_INFORMATION, sd); }
                        finally { VirtualMicNative.LocalFree(sd); }
                    }

                    VirtualMicNative.StartServiceW(svc, 0, IntPtr.Zero);
                    for (int i = 0; i < 80; i++)
                    {
                        if (VirtualMicNative.QueryServiceStatus(svc, out var st) &&
                            st.dwCurrentState == VirtualMicNative.SERVICE_RUNNING)
                            return true;
                        Thread.Sleep(150);
                    }
                    return false;
                }
                finally
                {
                    VirtualMicNative.CloseServiceHandle(svc);
                }
            }
            finally
            {
                VirtualMicNative.CloseServiceHandle(scm);
            }
        }

        private static int RunHiddenProcess(string file, string args, out string output)
        {
            output = "";
            try
            {
                var psi = new ProcessStartInfo
                {
                    FileName = file,
                    Arguments = args,
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true
                };
                using (Process p = Process.Start(psi))
                {
                    string stdout = p.StandardOutput.ReadToEnd();
                    string stderr = p.StandardError.ReadToEnd();
                    p.WaitForExit(30000);
                    output = (stdout + " " + stderr).Replace("\r", " ").Replace("\n", " ").Trim();
                    return p.ExitCode;
                }
            }
            catch (Exception ex)
            {
                output = ex.Message;
                return -1;
            }
        }
    }

    /// <summary>
    /// Non-elevated client helper used by TrayWindow to inspect status, start the service without UAC,
    /// or trigger one-time UAC provisioning when needed.
    /// </summary>
    internal static class VirtualMicClient
    {
        public static VirtualMicStatusSnapshot QueryStatus()
        {
            var snap = new VirtualMicStatusSnapshot
            {
                DriverInstalled = UsbIpVhciInterop.TryGetVhciDevicePath(out _)
            };

            IntPtr scm = VirtualMicNative.OpenSCManagerW(null, null, VirtualMicNative.SC_MANAGER_CONNECT);
            if (scm != IntPtr.Zero)
            {
                try
                {
                    IntPtr svc = VirtualMicNative.OpenServiceW(scm, VirtualMicConstants.ServiceName, VirtualMicNative.SERVICE_QUERY_STATUS);
                    if (svc != IntPtr.Zero)
                    {
                        snap.ServiceInstalled = true;
                        if (VirtualMicNative.QueryServiceStatus(svc, out var st))
                            snap.ServiceRunning = st.dwCurrentState == VirtualMicNative.SERVICE_RUNNING;
                        VirtualMicNative.CloseServiceHandle(svc);
                    }
                }
                finally
                {
                    VirtualMicNative.CloseServiceHandle(scm);
                }
            }

            // Read live attachment & capture flags from Global\IScreenVirtualMicV1
            IntPtr hMap = VirtualMicNative.OpenFileMappingW(VirtualMicNative.FILE_MAP_READ, false, VirtualMicConstants.ShmGlobalName);
            if (hMap == IntPtr.Zero)
                hMap = VirtualMicNative.OpenFileMappingW(VirtualMicNative.FILE_MAP_READ, false, VirtualMicConstants.ShmLocalName);

            if (hMap != IntPtr.Zero)
            {
                try
                {
                    IntPtr view = VirtualMicNative.MapViewOfFile(hMap, VirtualMicNative.FILE_MAP_READ, 0, 0, (UIntPtr)VirtualMicConstants.HeaderBytes);
                    if (view != IntPtr.Zero)
                    {
                        try
                        {
                            uint magic = unchecked((uint)Marshal.ReadInt32(view, 0));
                            uint ver = unchecked((uint)Marshal.ReadInt32(view, 4));
                            if (magic == VirtualMicConstants.ShmMagic)
                            {
                                snap.ServiceUpToDate = ver >= VirtualMicConstants.ShmVersion;
                                snap.Attached = Marshal.ReadInt32(view, 12) != 0;
                                snap.HostCapturing = Marshal.ReadInt32(view, 16) != 0;
                            }
                        }
                        finally
                        {
                            VirtualMicNative.UnmapViewOfFile(view);
                        }
                    }
                }
                finally
                {
                    VirtualMicNative.CloseHandle(hMap);
                }
            }

            string waveInName = FindWaveInEndpointName();
            if (!string.IsNullOrEmpty(waveInName))
            {
                snap.EndpointName = waveInName;
                snap.Attached = true;
            }
            else if (snap.Attached)
            {
                snap.EndpointName = VirtualMicConstants.ProductName;
            }

            return snap;
        }

        public static string FindWaveInEndpointName()
        {
            try
            {
                uint count = VirtualMicNative.waveInGetNumDevs();
                uint cb = (uint)Marshal.SizeOf<VirtualMicNative.WAVEINCAPSW>();
                for (uint i = 0; i < count; i++)
                {
                    if (VirtualMicNative.waveInGetDevCapsW((UIntPtr)i, out var caps, cb) == 0)
                    {
                        string name = (caps.szPname ?? "").Trim();
                        if (name.IndexOf("iScreen", StringComparison.OrdinalIgnoreCase) >= 0)
                            return name;
                    }
                }
            }
            catch { }
            return "";
        }

        public static bool TryStartInstalledService()
        {
            IntPtr scm = VirtualMicNative.OpenSCManagerW(null, null, VirtualMicNative.SC_MANAGER_CONNECT);
            if (scm == IntPtr.Zero) return false;
            try
            {
                IntPtr svc = VirtualMicNative.OpenServiceW(
                    scm, VirtualMicConstants.ServiceName,
                    VirtualMicNative.SERVICE_START | VirtualMicNative.SERVICE_QUERY_STATUS);
                if (svc == IntPtr.Zero) return false;
                try
                {
                    if (VirtualMicNative.QueryServiceStatus(svc, out var st) &&
                        st.dwCurrentState == VirtualMicNative.SERVICE_RUNNING)
                        return true;

                    VirtualMicNative.StartServiceW(svc, 0, IntPtr.Zero);
                    for (int i = 0; i < 40; i++)
                    {
                        if (VirtualMicNative.QueryServiceStatus(svc, out st) &&
                            st.dwCurrentState == VirtualMicNative.SERVICE_RUNNING)
                            return true;
                        Thread.Sleep(100);
                    }
                    return false;
                }
                finally
                {
                    VirtualMicNative.CloseServiceHandle(svc);
                }
            }
            finally
            {
                VirtualMicNative.CloseServiceHandle(scm);
            }
        }

        public static Task<int> RunProvisionElevatedAsync(IntPtr ownerHwnd)
        {
            var tcs = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
            var staThread = new Thread(() =>
            {
                try
                {
                    string exe = Environment.ProcessPath;
                    if (string.IsNullOrEmpty(exe) || !File.Exists(exe))
                    {
                        tcs.TrySetResult(-1);
                        return;
                    }

                    var psi = new ProcessStartInfo
                    {
                        FileName = exe,
                        Arguments = "--provision-audio",
                        WorkingDirectory = Path.GetDirectoryName(exe) ?? AppContext.BaseDirectory,
                        UseShellExecute = true,
                        Verb = "runas"
                    };

                    using (Process proc = Process.Start(psi))
                    {
                        if (proc == null)
                        {
                            tcs.TrySetResult(-3);
                            return;
                        }
                        proc.WaitForExit();
                        tcs.TrySetResult(proc.ExitCode);
                    }
                }
                catch (System.ComponentModel.Win32Exception wex) when (wex.NativeErrorCode == 1223)
                {
                    // ERROR_CANCELLED: user declined UAC
                    tcs.TrySetResult(-2);
                }
                catch
                {
                    tcs.TrySetResult(-4);
                }
            })
            {
                IsBackground = true,
                Name = "IScreenProvisionElevatedSTA"
            };
            staThread.SetApartmentState(ApartmentState.STA);
            staThread.Start();
            return tcs.Task;
        }
    }
}
