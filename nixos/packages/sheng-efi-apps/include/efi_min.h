/*
 * Minimal freestanding UEFI 2.10 AArch64 ABI definitions.
 * Zero external header dependencies; safe under -target aarch64-unknown-windows (LLP64)
 * and -target aarch64-linux (LP64) by avoiding `long` completely.
 */
#ifndef SHENG_EFI_MIN_H
#define SHENG_EFI_MIN_H

/* [Primitive Types] */
typedef __UINT8_TYPE__   UINT8;
typedef __INT8_TYPE__    INT8;
typedef __UINT16_TYPE__  UINT16;
typedef __INT16_TYPE__   INT16;
typedef __UINT32_TYPE__  UINT32;
typedef __INT32_TYPE__   INT32;
typedef __UINT64_TYPE__  UINT64;
typedef __INT64_TYPE__   INT64;
typedef __UINTPTR_TYPE__ UINTN;
typedef __INTPTR_TYPE__  INTN;
typedef UINT8            BOOLEAN;
typedef UINT16           CHAR16;
typedef void             VOID;

#ifndef NULL
#define NULL ((VOID *)0)
#endif

#define TRUE  ((BOOLEAN)1)
#define FALSE ((BOOLEAN)0)

/* AAPCS64 is the sole UEFI calling convention on AArch64. */
#define EFIAPI

typedef UINTN  EFI_STATUS;
typedef VOID  *EFI_HANDLE;
typedef VOID  *EFI_EVENT;
typedef UINT64 EFI_PHYSICAL_ADDRESS;
typedef UINT64 EFI_VIRTUAL_ADDRESS;
typedef UINTN  EFI_TPL;

/* [Status Codes] */
#define EFI_ERROR_BIT          ((UINTN)1 << 63)
#define EFI_ERROR(s)           (((INTN)(s)) < 0)

#define EFI_SUCCESS            ((EFI_STATUS)0)
#define EFI_LOAD_ERROR         (EFI_ERROR_BIT | 1)
#define EFI_INVALID_PARAMETER  (EFI_ERROR_BIT | 2)
#define EFI_UNSUPPORTED        (EFI_ERROR_BIT | 3)
#define EFI_BAD_BUFFER_SIZE    (EFI_ERROR_BIT | 4)
#define EFI_BUFFER_TOO_SMALL   (EFI_ERROR_BIT | 5)
#define EFI_NOT_READY          (EFI_ERROR_BIT | 6)
#define EFI_DEVICE_ERROR       (EFI_ERROR_BIT | 7)
#define EFI_WRITE_PROTECTED    (EFI_ERROR_BIT | 8)
#define EFI_OUT_OF_RESOURCES   (EFI_ERROR_BIT | 9)
#define EFI_VOLUME_FULL        (EFI_ERROR_BIT | 11)
#define EFI_NO_MEDIA           (EFI_ERROR_BIT | 12)
#define EFI_NOT_FOUND          (EFI_ERROR_BIT | 14)
#define EFI_ACCESS_DENIED      (EFI_ERROR_BIT | 15)
#define EFI_TIMEOUT            (EFI_ERROR_BIT | 18)
#define EFI_ABORTED            (EFI_ERROR_BIT | 21)
#define EFI_SECURITY_VIOLATION (EFI_ERROR_BIT | 26)

/* [GUID] */
typedef struct {
    UINT32 Data1;
    UINT16 Data2;
    UINT16 Data3;
    UINT8  Data4[8];
} EFI_GUID;

#define EFI_SYSTEM_TABLE_SIGNATURE   0x5453595320494249ULL
#define EFI_BOOT_SERVICES_SIGNATURE  0x56524553544F4F42ULL
#define EFI_RUNTIME_SERVICES_SIGNATURE 0x56524553544E5552ULL

/* [Table Header] */
typedef struct {
    UINT64 Signature;
    UINT32 Revision;
    UINT32 HeaderSize;
    UINT32 CRC32;
    UINT32 Reserved;
} EFI_TABLE_HEADER;

/* [Events & Timers] */
#define EVT_TIMER                         0x80000000U
#define EVT_RUNTIME                       0x40000000U
#define EVT_NOTIFY_WAIT                   0x00000100U
#define EVT_NOTIFY_SIGNAL                 0x00000200U

#define TPL_APPLICATION                   4
#define TPL_CALLBACK                      8
#define TPL_NOTIFY                        16
#define TPL_HIGH_LEVEL                    31

typedef enum {
    TimerCancel   = 0,
    TimerPeriodic = 1,
    TimerRelative = 2
} EFI_TIMER_DELAY;

typedef enum {
    AllHandles       = 0,
    ByRegisterNotify = 1,
    ByProtocol       = 2
} EFI_LOCATE_SEARCH_TYPE;

/* [Reset System] */
typedef enum {
    EfiResetCold             = 0,
    EfiResetWarm             = 1,
    EfiResetShutdown         = 2,
    EfiResetPlatformSpecific = 3
} EFI_RESET_TYPE;

/* [Memory & Variable Attributes] */
#define EfiLoaderData                   2U
#define EfiBootServicesData             4U

#define EFI_VARIABLE_NON_VOLATILE       0x00000001U
#define EFI_VARIABLE_BOOTSERVICE_ACCESS 0x00000002U
#define EFI_VARIABLE_RUNTIME_ACCESS     0x00000004U

/* [EFI Time & File Info] */
typedef struct {
    UINT16 Year;
    UINT8  Month;
    UINT8  Day;
    UINT8  Hour;
    UINT8  Minute;
    UINT8  Second;
    UINT8  Pad1;
    UINT32 Nanosecond;
    INT16  TimeZone;
    UINT8  Daylight;
    UINT8  Pad2;
} EFI_TIME;

typedef struct {
    UINT64   Size;
    UINT64   FileSize;
    UINT64   PhysicalSize;
    EFI_TIME CreateTime;
    EFI_TIME LastAccessTime;
    EFI_TIME ModificationTime;
    UINT64   Attribute;
    CHAR16   FileName[1];
} EFI_FILE_INFO;

/* [Device Path Protocol] */
#define EFI_DP_TYPE_MEDIA               0x04U
#define EFI_DP_SUBTYPE_MEDIA_FILEPATH   0x04U
#define EFI_DP_TYPE_END                 0x7FU
#define EFI_DP_SUBTYPE_END_ENTIRE       0xFFU

typedef struct {
    UINT8 Type;
    UINT8 SubType;
    UINT8 Length[2];
} EFI_DEVICE_PATH_PROTOCOL;

/* [GOP Blt Operations] */
#define EfiBltVideoFill        0U
#define EfiBltVideoToBltBuffer 1U
#define EfiBltBufferToVideo    2U
#define EfiBltVideoToVideo     3U

/* [RT Properties Table] */
#define EFI_RT_SUPPORTED_GET_TIME                       0x0001U
#define EFI_RT_SUPPORTED_SET_TIME                       0x0002U
#define EFI_RT_SUPPORTED_GET_WAKEUP_TIME                0x0004U
#define EFI_RT_SUPPORTED_SET_WAKEUP_TIME                0x0008U
#define EFI_RT_SUPPORTED_GET_VARIABLE                   0x0010U
#define EFI_RT_SUPPORTED_GET_NEXT_VARIABLE_NAME         0x0020U
#define EFI_RT_SUPPORTED_SET_VARIABLE                   0x0040U
#define EFI_RT_SUPPORTED_SET_VIRTUAL_ADDRESS_MAP        0x0080U
#define EFI_RT_SUPPORTED_CONVERT_POINTER                0x0100U
#define EFI_RT_SUPPORTED_GET_NEXT_HIGH_MONOTONIC_COUNT  0x0200U
#define EFI_RT_SUPPORTED_RESET_SYSTEM                   0x0400U
#define EFI_RT_SUPPORTED_UPDATE_CAPSULE                 0x0800U
#define EFI_RT_SUPPORTED_QUERY_CAPSULE_CAPABILITIES     0x1000U
#define EFI_RT_SUPPORTED_QUERY_VARIABLE_INFO            0x2000U

typedef struct {
    UINT16 Version;
    UINT16 Length;
    UINT32 RuntimeServicesSupported;
} EFI_RT_PROPERTIES_TABLE;

/* [Simple Text Input Protocol] */
#define EFI_SCAN_NULL  0x0000U
#define EFI_SCAN_UP    0x0001U
#define EFI_SCAN_DOWN  0x0002U
#define EFI_SCAN_RIGHT 0x0003U
#define EFI_SCAN_LEFT  0x0004U
#define EFI_SCAN_HOME  0x0005U
#define EFI_SCAN_END   0x0006U
#define EFI_SCAN_ESC   0x0017U

typedef struct {
    UINT16 ScanCode;
    CHAR16 UnicodeChar;
} EFI_INPUT_KEY;

typedef struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL EFI_SIMPLE_TEXT_INPUT_PROTOCOL;
struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset)(
        EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This,
        BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *ReadKeyStroke)(
        EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This,
        EFI_INPUT_KEY *Key);
    EFI_EVENT WaitForKey;
};

/* [Simple Text Output Protocol] */
typedef struct {
    INT32   MaxMode;
    INT32   Mode;
    INT32   Attribute;
    INT32   CursorColumn;
    INT32   CursorRow;
    BOOLEAN CursorVisible;
} SIMPLE_TEXT_OUTPUT_MODE;

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;
struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *OutputString)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        const CHAR16 *String);
    EFI_STATUS (EFIAPI *TestString)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        const CHAR16 *String);
    EFI_STATUS (EFIAPI *QueryMode)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        UINTN ModeNumber,
        UINTN *Columns,
        UINTN *Rows);
    EFI_STATUS (EFIAPI *SetMode)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        UINTN ModeNumber);
    EFI_STATUS (EFIAPI *SetAttribute)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        UINTN Attribute);
    EFI_STATUS (EFIAPI *ClearScreen)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This);
    EFI_STATUS (EFIAPI *SetCursorPosition)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        UINTN Column,
        UINTN Row);
    EFI_STATUS (EFIAPI *EnableCursor)(
        EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
        BOOLEAN Visible);
    SIMPLE_TEXT_OUTPUT_MODE *Mode;
};

/* [Graphics Output Protocol (GOP)] */
typedef enum {
    PixelRedGreenBlueReserved8BitPerColor = 0,
    PixelBlueGreenRedReserved8BitPerColor = 1,
    PixelBitMask                          = 2,
    PixelBltOnly                          = 3,
    PixelFormatMax                        = 4
} EFI_GRAPHICS_PIXEL_FORMAT;

typedef struct {
    UINT32 RedMask;
    UINT32 GreenMask;
    UINT32 BlueMask;
    UINT32 ReservedMask;
} EFI_PIXEL_BITMASK;

typedef struct {
    UINT32            Version;
    UINT32            HorizontalResolution;
    UINT32            VerticalResolution;
    UINT32            PixelFormat;
    EFI_PIXEL_BITMASK PixelInformation;
    UINT32            PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct {
    UINT32                                MaxMode;
    UINT32                                Mode;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
    UINTN                                 SizeOfInfo;
    EFI_PHYSICAL_ADDRESS                  FrameBufferBase;
    UINTN                                 FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct {
    UINT8 Blue;
    UINT8 Green;
    UINT8 Red;
    UINT8 Reserved;
} EFI_GRAPHICS_OUTPUT_BLT_PIXEL;

typedef struct _EFI_GRAPHICS_OUTPUT_PROTOCOL EFI_GRAPHICS_OUTPUT_PROTOCOL;
struct _EFI_GRAPHICS_OUTPUT_PROTOCOL {
    EFI_STATUS (EFIAPI *QueryMode)(
        EFI_GRAPHICS_OUTPUT_PROTOCOL *This,
        UINT32 ModeNumber,
        UINTN *SizeOfInfo,
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **Info);
    EFI_STATUS (EFIAPI *SetMode)(
        EFI_GRAPHICS_OUTPUT_PROTOCOL *This,
        UINT32 ModeNumber);
    EFI_STATUS (EFIAPI *Blt)(
        EFI_GRAPHICS_OUTPUT_PROTOCOL *This,
        EFI_GRAPHICS_OUTPUT_BLT_PIXEL *BltBuffer,
        UINT32 BltOperation,
        UINTN SourceX,
        UINTN SourceY,
        UINTN DestinationX,
        UINTN DestinationY,
        UINTN Width,
        UINTN Height,
        UINTN Delta);
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
};

/* [Absolute Pointer Protocol (UEFI 2.10 Section 12.7)] */
#define EFI_ABSP_SupportsAltActive    0x00000001U
#define EFI_ABSP_SupportsPressureAsZ  0x00000002U

#define EFI_ABSP_TouchActive          0x00000001U
#define EFI_ABS_AltActive             0x00000002U

typedef struct {
    UINT64 AbsoluteMinX;
    UINT64 AbsoluteMinY;
    UINT64 AbsoluteMinZ;
    UINT64 AbsoluteMaxX;
    UINT64 AbsoluteMaxY;
    UINT64 AbsoluteMaxZ;
    UINT32 Attributes;
} EFI_ABSOLUTE_POINTER_MODE;

typedef struct {
    UINT64 CurrentX;
    UINT64 CurrentY;
    UINT64 CurrentZ;
    UINT32 ActiveButtons;
} EFI_ABSOLUTE_POINTER_STATE;

typedef struct _EFI_ABSOLUTE_POINTER_PROTOCOL EFI_ABSOLUTE_POINTER_PROTOCOL;
struct _EFI_ABSOLUTE_POINTER_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset)(
        EFI_ABSOLUTE_POINTER_PROTOCOL *This,
        BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *GetState)(
        EFI_ABSOLUTE_POINTER_PROTOCOL *This,
        EFI_ABSOLUTE_POINTER_STATE *State);
    EFI_EVENT                  WaitForInput;
    EFI_ABSOLUTE_POINTER_MODE *Mode;
};

/* [File & Simple File System Protocols] */
#define EFI_FILE_MODE_READ      0x0000000000000001ULL
#define EFI_FILE_MODE_WRITE     0x0000000000000002ULL
#define EFI_FILE_MODE_CREATE    0x8000000000000000ULL

#define EFI_FILE_READ_ONLY      0x0000000000000001ULL
#define EFI_FILE_HIDDEN         0x0000000000000002ULL
#define EFI_FILE_SYSTEM         0x0000000000000004ULL
#define EFI_FILE_DIRECTORY      0x0000000000000010ULL
#define EFI_FILE_ARCHIVE        0x0000000000000020ULL

typedef struct _EFI_FILE_PROTOCOL EFI_FILE_PROTOCOL;
struct _EFI_FILE_PROTOCOL {
    UINT64 Revision;
    EFI_STATUS (EFIAPI *Open)(
        EFI_FILE_PROTOCOL *This,
        EFI_FILE_PROTOCOL **NewHandle,
        CHAR16 *FileName,
        UINT64 OpenMode,
        UINT64 Attributes);
    EFI_STATUS (EFIAPI *Close)(
        EFI_FILE_PROTOCOL *This);
    EFI_STATUS (EFIAPI *Delete)(
        EFI_FILE_PROTOCOL *This);
    EFI_STATUS (EFIAPI *Read)(
        EFI_FILE_PROTOCOL *This,
        UINTN *BufferSize,
        VOID *Buffer);
    EFI_STATUS (EFIAPI *Write)(
        EFI_FILE_PROTOCOL *This,
        UINTN *BufferSize,
        VOID *Buffer);
    EFI_STATUS (EFIAPI *GetPosition)(
        EFI_FILE_PROTOCOL *This,
        UINT64 *Position);
    EFI_STATUS (EFIAPI *SetPosition)(
        EFI_FILE_PROTOCOL *This,
        UINT64 Position);
    EFI_STATUS (EFIAPI *GetInfo)(
        EFI_FILE_PROTOCOL *This,
        const EFI_GUID *InformationType,
        UINTN *BufferSize,
        VOID *Buffer);
    EFI_STATUS (EFIAPI *SetInfo)(
        EFI_FILE_PROTOCOL *This,
        const EFI_GUID *InformationType,
        UINTN BufferSize,
        VOID *Buffer);
    EFI_STATUS (EFIAPI *Flush)(
        EFI_FILE_PROTOCOL *This);
};

typedef struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;
struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL {
    UINT64 Revision;
    EFI_STATUS (EFIAPI *OpenVolume)(
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This,
        EFI_FILE_PROTOCOL **Root);
};

/* [Boot Services Table] */
typedef struct {
    EFI_TABLE_HEADER Hdr;

    /* Task Priority Services */
    EFI_TPL    (EFIAPI *RaiseTPL)(EFI_TPL NewTpl);
    VOID       (EFIAPI *RestoreTPL)(EFI_TPL OldTpl);

    /* Memory Services */
    EFI_STATUS (EFIAPI *AllocatePages)(UINT32 Type, UINT32 MemoryType, UINTN Pages, EFI_PHYSICAL_ADDRESS *Memory);
    EFI_STATUS (EFIAPI *FreePages)(EFI_PHYSICAL_ADDRESS Memory, UINTN Pages);
    EFI_STATUS (EFIAPI *GetMemoryMap)(UINTN *MemoryMapSize, VOID *MemoryMap, UINTN *MapKey, UINTN *DescriptorSize, UINT32 *DescriptorVersion);
    EFI_STATUS (EFIAPI *AllocatePool)(UINT32 PoolType, UINTN Size, VOID **Buffer);
    EFI_STATUS (EFIAPI *FreePool)(VOID *Buffer);

    /* Event & Timer Services */
    EFI_STATUS (EFIAPI *CreateEvent)(
        UINT32 Type,
        EFI_TPL NotifyTpl,
        VOID (EFIAPI *NotifyFunction)(EFI_EVENT Event, VOID *Context),
        VOID *NotifyContext,
        EFI_EVENT *Event);
    EFI_STATUS (EFIAPI *SetTimer)(EFI_EVENT Event, EFI_TIMER_DELAY Type, UINT64 TriggerTime);
    EFI_STATUS (EFIAPI *WaitForEvent)(UINTN NumberOfEvents, EFI_EVENT *Event, UINTN *Index);
    EFI_STATUS (EFIAPI *SignalEvent)(EFI_EVENT Event);
    EFI_STATUS (EFIAPI *CloseEvent)(EFI_EVENT Event);
    EFI_STATUS (EFIAPI *CheckEvent)(EFI_EVENT Event);

    /* Protocol Handler Services */
    EFI_STATUS (EFIAPI *InstallProtocolInterface)(EFI_HANDLE *Handle, const EFI_GUID *Protocol, UINT32 InterfaceType, VOID *Interface);
    EFI_STATUS (EFIAPI *ReinstallProtocolInterface)(EFI_HANDLE Handle, const EFI_GUID *Protocol, VOID *OldInterface, VOID *NewInterface);
    EFI_STATUS (EFIAPI *UninstallProtocolInterface)(EFI_HANDLE Handle, const EFI_GUID *Protocol, VOID *Interface);
    EFI_STATUS (EFIAPI *HandleProtocol)(EFI_HANDLE Handle, const EFI_GUID *Protocol, VOID **Interface);
    VOID       *Reserved;
    EFI_STATUS (EFIAPI *RegisterProtocolNotify)(const EFI_GUID *Protocol, EFI_EVENT Event, VOID **Registration);
    EFI_STATUS (EFIAPI *LocateHandle)(EFI_LOCATE_SEARCH_TYPE SearchType, const EFI_GUID *Protocol, VOID *SearchKey, UINTN *BufferSize, EFI_HANDLE *Buffer);
    EFI_STATUS (EFIAPI *LocateDevicePath)(const EFI_GUID *Protocol, VOID **DevicePath, EFI_HANDLE *Device);
    EFI_STATUS (EFIAPI *InstallConfigurationTable)(const EFI_GUID *Guid, VOID *Table);

    /* Image Services */
    EFI_STATUS (EFIAPI *LoadImage)(BOOLEAN BootPolicy, EFI_HANDLE ParentImageHandle, VOID *DevicePath, VOID *SourceBuffer, UINTN SourceSize, EFI_HANDLE *ImageHandle);
    EFI_STATUS (EFIAPI *StartImage)(EFI_HANDLE ImageHandle, UINTN *ExitDataSize, CHAR16 **ExitData);
    EFI_STATUS (EFIAPI *Exit)(EFI_HANDLE ImageHandle, EFI_STATUS ExitStatus, UINTN ExitDataSize, CHAR16 *ExitData);
    EFI_STATUS (EFIAPI *UnloadImage)(EFI_HANDLE ImageHandle);
    EFI_STATUS (EFIAPI *ExitBootServices)(EFI_HANDLE ImageHandle, UINTN MapKey);

    /* Miscellaneous Services */
    EFI_STATUS (EFIAPI *GetNextMonotonicCount)(UINT64 *Count);
    EFI_STATUS (EFIAPI *Stall)(UINTN Microseconds);
    EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN Timeout, UINT64 WatchdogCode, UINTN DataSize, CHAR16 *WatchdogData);

    /* DriverSupport Services */
    EFI_STATUS (EFIAPI *ConnectController)(EFI_HANDLE ControllerHandle, EFI_HANDLE *DriverImageHandle, VOID *RemainingDevicePath, BOOLEAN Recursive);
    EFI_STATUS (EFIAPI *DisconnectController)(EFI_HANDLE ControllerHandle, EFI_HANDLE DriverImageHandle, EFI_HANDLE ChildHandle);

    /* Open and Close Protocol Services */
    EFI_STATUS (EFIAPI *OpenProtocol)(EFI_HANDLE Handle, const EFI_GUID *Protocol, VOID **Interface, EFI_HANDLE AgentHandle, EFI_HANDLE ControllerHandle, UINT32 Attributes);
    EFI_STATUS (EFIAPI *CloseProtocol)(EFI_HANDLE Handle, const EFI_GUID *Protocol, EFI_HANDLE AgentHandle, EFI_HANDLE ControllerHandle);
    EFI_STATUS (EFIAPI *OpenProtocolInformation)(EFI_HANDLE Handle, const EFI_GUID *Protocol, VOID **EntryBuffer, UINTN *EntryCount);

    /* Library Services */
    EFI_STATUS (EFIAPI *ProtocolsPerHandle)(EFI_HANDLE Handle, EFI_GUID ***ProtocolBuffer, UINTN *ProtocolBufferCount);
    EFI_STATUS (EFIAPI *LocateHandleBuffer)(EFI_LOCATE_SEARCH_TYPE SearchType, const EFI_GUID *Protocol, VOID *SearchKey, UINTN *NoHandles, EFI_HANDLE **Buffer);
    EFI_STATUS (EFIAPI *LocateProtocol)(const EFI_GUID *Protocol, VOID *Registration, VOID **Interface);
    EFI_STATUS (EFIAPI *InstallMultipleProtocolInterfaces)(EFI_HANDLE *Handle, ...);
    EFI_STATUS (EFIAPI *UninstallMultipleProtocolInterfaces)(EFI_HANDLE Handle, ...);

    /* CRC / Memory Utility Services */
    EFI_STATUS (EFIAPI *CalculateCrc32)(const VOID *Data, UINTN DataSize, UINT32 *Crc32);
    VOID       (EFIAPI *CopyMem)(VOID *Destination, const VOID *Source, UINTN Length);
    VOID       (EFIAPI *SetMem)(VOID *Buffer, UINTN Size, UINT8 Value);
    EFI_STATUS (EFIAPI *CreateEventEx)(
        UINT32 Type,
        EFI_TPL NotifyTpl,
        VOID (EFIAPI *NotifyFunction)(EFI_EVENT Event, VOID *Context),
        VOID *NotifyContext,
        const EFI_GUID *EventGroup,
        EFI_EVENT *Event);
} EFI_BOOT_SERVICES;

/* [Runtime Services Table] */
typedef struct {
    EFI_TABLE_HEADER Hdr;

    /* Time Services */
    EFI_STATUS (EFIAPI *GetTime)(VOID *Time, VOID *Capabilities);
    EFI_STATUS (EFIAPI *SetTime)(VOID *Time);
    EFI_STATUS (EFIAPI *GetWakeupTime)(BOOLEAN *Enabled, BOOLEAN *Pending, VOID *Time);
    EFI_STATUS (EFIAPI *SetWakeupTime)(BOOLEAN Enable, VOID *Time);

    /* Virtual Memory Services */
    EFI_STATUS (EFIAPI *SetVirtualAddressMap)(UINTN MemoryMapSize, UINTN DescriptorSize, UINT32 DescriptorVersion, VOID *VirtualMap);
    EFI_STATUS (EFIAPI *ConvertPointer)(UINTN DebugDisposition, VOID **Address);

    /* Variable Services */
    EFI_STATUS (EFIAPI *GetVariable)(CHAR16 *VariableName, const EFI_GUID *VendorGuid, UINT32 *Attributes, UINTN *DataSize, VOID *Data);
    EFI_STATUS (EFIAPI *GetNextVariableName)(UINTN *VariableNameSize, CHAR16 *VariableName, EFI_GUID *VendorGuid);
    EFI_STATUS (EFIAPI *SetVariable)(CHAR16 *VariableName, const EFI_GUID *VendorGuid, UINT32 Attributes, UINTN DataSize, const VOID *Data);

    /* Miscellaneous Services */
    EFI_STATUS (EFIAPI *GetNextHighMonotonicCount)(UINT32 *HighCount);
    VOID       (EFIAPI *ResetSystem)(EFI_RESET_TYPE ResetType, EFI_STATUS ResetStatus, UINTN DataSize, VOID *ResetData);

    /* UEFI 2.0 Capsule & Query Services */
    EFI_STATUS (EFIAPI *UpdateCapsule)(VOID **CapsuleHeaderArray, UINTN CapsuleCount, EFI_PHYSICAL_ADDRESS ScatterGatherList);
    EFI_STATUS (EFIAPI *QueryCapsuleCapabilities)(VOID **CapsuleHeaderArray, UINTN CapsuleCount, UINT64 *MaximumCapsuleSize, EFI_RESET_TYPE *ResetType);
    EFI_STATUS (EFIAPI *QueryVariableInfo)(UINT32 Attributes, UINT64 *MaximumVariableStorageSize, UINT64 *RemainingVariableStorageSize, UINT64 *MaximumVariableSize);
} EFI_RUNTIME_SERVICES;

/* [Configuration Table & System Table] */
typedef struct {
    EFI_GUID VendorGuid;
    VOID    *VendorTable;
} EFI_CONFIGURATION_TABLE;

typedef struct {
    EFI_TABLE_HEADER                 Hdr;
    CHAR16                          *FirmwareVendor;
    UINT32                           FirmwareRevision;
    EFI_HANDLE                       ConsoleInHandle;
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *ConIn;
    EFI_HANDLE                       ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
    EFI_HANDLE                       StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;
    EFI_RUNTIME_SERVICES            *RuntimeServices;
    EFI_BOOT_SERVICES               *BootServices;
    UINTN                            NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE         *ConfigurationTable;
} EFI_SYSTEM_TABLE;

/* [Loaded Image Protocol] */
typedef struct {
    UINT32            Revision;
    EFI_HANDLE        ParentHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    EFI_HANDLE        DeviceHandle;
    VOID             *FilePath;
    VOID             *Reserved;
    UINT32            LoadOptionsSize;
    VOID             *LoadOptions;
    VOID             *ImageBase;
    UINT64            ImageSize;
    UINT32            ImageCodeType;
    UINT32            ImageDataType;
    EFI_STATUS (EFIAPI *Unload)(EFI_HANDLE ImageHandle);
} EFI_LOADED_IMAGE_PROTOCOL;

/* [Standard Protocol & Configuration Table GUIDs] */
static const EFI_GUID EFI_LOADED_IMAGE_PROTOCOL_GUID = {
    0x5B1B31A1U, 0x9562U, 0x11D2U,
    { 0x8EU, 0x3FU, 0x00U, 0xA0U, 0xC9U, 0x69U, 0x72U, 0x3BU }
};

static const EFI_GUID EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID = {
    0x964E5B22U, 0x6459U, 0x11D2U,
    { 0x8EU, 0x39U, 0x00U, 0xA0U, 0xC9U, 0x69U, 0x72U, 0x3BU }
};

static const EFI_GUID EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID = {
    0x9042A9DEU, 0x23DCU, 0x4A38U,
    { 0x96U, 0xFBU, 0x7AU, 0xDEU, 0xD0U, 0x80U, 0x51U, 0x6AU }
};

static const EFI_GUID EFI_ABSOLUTE_POINTER_PROTOCOL_GUID = {
    0x8D59D32BU, 0xC655U, 0x4AE9U,
    { 0x9BU, 0x15U, 0xF2U, 0x59U, 0x04U, 0x99U, 0x2AU, 0x43U }
};

static const EFI_GUID EFI_RT_PROPERTIES_TABLE_GUID = {
    0xEB66918AU, 0x7EEFU, 0x402AU,
    { 0x84U, 0x2EU, 0x93U, 0x1DU, 0x21U, 0xC3U, 0x8AU, 0xE9U }
};

static const EFI_GUID EFI_RESET_NOTIFICATION_PROTOCOL_GUID = {
    0x9DA34AE0U, 0xEAF9U, 0x4BBFU,
    { 0x8EU, 0xC3U, 0xFDU, 0x60U, 0x22U, 0x6CU, 0x44U, 0xBEU }
};

static const EFI_GUID EFI_DEVICE_PATH_PROTOCOL_GUID = {
    0x09576E91U, 0x6D3FU, 0x11D2U,
    { 0x8EU, 0x39U, 0x00U, 0xA0U, 0xC9U, 0x69U, 0x72U, 0x3BU }
};

static const EFI_GUID EFI_FILE_INFO_GUID = {
    0x09576E92U, 0x6D3FU, 0x11D2U,
    { 0x8EU, 0x39U, 0x00U, 0xA0U, 0xC9U, 0x69U, 0x72U, 0x3BU }
};

/* systemd-boot Boot Loader Interface GUID (LoaderEntryOneShot / LoaderInfo) */
static const EFI_GUID EFI_LOADER_GUID = {
    0x4A67B082U, 0x0A4CU, 0x41CFU,
    { 0xB6U, 0xC7U, 0x44U, 0x0BU, 0x29U, 0xBBU, 0x8CU, 0x4FU }
};

/* Sheng U-Boot Phase 1 0010 one-shot target vendor GUID */
static const EFI_GUID SHENG_VENDOR_GUID = {
    0xF14997E2U, 0x2327U, 0x432FU,
    { 0x9FU, 0x1CU, 0x11U, 0x53U, 0x99U, 0xFBU, 0xE7U, 0xA7U }
};

/* [ABI Layout Assertions] */
_Static_assert(sizeof(UINTN) == 8, "AArch64 UEFI requires 64-bit UINTN");
_Static_assert(sizeof(CHAR16) == 2, "UEFI CHAR16 must be 16-bit");
_Static_assert(sizeof(EFI_GUID) == 16, "EFI_GUID must be 16 bytes");
_Static_assert(sizeof(EFI_TIME) == 16, "EFI_TIME must be 16 bytes");
_Static_assert(__builtin_offsetof(EFI_FILE_INFO, FileName) == 80, "EFI_FILE_INFO.FileName offset must be 80");
_Static_assert(sizeof(EFI_DEVICE_PATH_PROTOCOL) == 4, "EFI_DEVICE_PATH_PROTOCOL header must be 4 bytes");
_Static_assert(sizeof(EFI_TABLE_HEADER) == 24, "EFI_TABLE_HEADER must be 24 bytes");
_Static_assert(sizeof(EFI_CONFIGURATION_TABLE) == 24, "EFI_CONFIGURATION_TABLE must be 24 bytes");
_Static_assert(sizeof(EFI_SYSTEM_TABLE) == 120, "EFI_SYSTEM_TABLE must be 120 bytes");
_Static_assert(sizeof(EFI_LOADED_IMAGE_PROTOCOL) == 96, "EFI_LOADED_IMAGE_PROTOCOL must be 96 bytes");
_Static_assert(sizeof(EFI_GRAPHICS_OUTPUT_MODE_INFORMATION) == 36, "GOP mode info must be 36 bytes");
_Static_assert(sizeof(EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE) == 40, "GOP mode must be 40 bytes");
_Static_assert(sizeof(EFI_ABSOLUTE_POINTER_MODE) == 56, "EFI_ABSOLUTE_POINTER_MODE must be 56 bytes");
_Static_assert(sizeof(EFI_ABSOLUTE_POINTER_STATE) == 32, "EFI_ABSOLUTE_POINTER_STATE must be 32 bytes");
_Static_assert(__builtin_offsetof(EFI_ABSOLUTE_POINTER_STATE, ActiveButtons) == 24, "ActiveButtons offset must be 24");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, SetWatchdogTimer) == 256, "SetWatchdogTimer offset mismatch");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, LocateHandleBuffer) == 312, "LocateHandleBuffer offset mismatch");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, LocateProtocol) == 320, "LocateProtocol offset mismatch");
_Static_assert(__builtin_offsetof(EFI_RUNTIME_SERVICES, ResetSystem) == 104, "ResetSystem offset mismatch");

#endif /* SHENG_EFI_MIN_H */
