#include <fltKernel.h>
#include <dontuse.h>
#include <suppress.h>
#include <ntstrsafe.h>

NTSYSAPI PCHAR PsGetProcessImageFileName(PEPROCESS Process);

#pragma prefast(disable:__WARNING_ENCODE_MEMBER_FUNCTION_POINTER, "Not valid for kernel mode drivers")

PFLT_FILTER gFilterHandle = NULL;
ULONG_PTR OperationStatusCtx = 1;

#define PTDBG_TRACE_ROUTINES           0x00000001
#define PTDBG_TRACE_OPERATION_STATUS   0x00000002

ULONG gTraceFlags = 0;

#define PT_DBG_PRINT( _dbgLevel, _string ) \
    (FlagOn(gTraceFlags,(_dbgLevel)) ? DbgPrint _string : ((int)0))

static KSPIN_LOCK g_TableLock = { 0 };
static volatile LONG g_DriverUnloading = 0;

/*************************************************************************
Prototypes
*************************************************************************/

DRIVER_INITIALIZE DriverEntry;

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
);

NTSTATUS
PtInstanceSetup(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_SETUP_FLAGS Flags,
    _In_ DEVICE_TYPE VolumeDeviceType,
    _In_ FLT_FILESYSTEM_TYPE VolumeFilesystemType
);

VOID
PtInstanceTeardownStart(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_TEARDOWN_FLAGS Flags
);

VOID
PtInstanceTeardownComplete(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_TEARDOWN_FLAGS Flags
);

NTSTATUS
PtUnload(
    _In_ FLT_FILTER_UNLOAD_FLAGS Flags
);

NTSTATUS
PtInstanceQueryTeardown(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_QUERY_TEARDOWN_FLAGS Flags
);

FLT_PREOP_CALLBACK_STATUS
PtPreOperationPassThrough(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Flt_CompletionContext_Outptr_ PVOID* CompletionContext
);

VOID
PtOperationStatusCallback(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ PFLT_IO_PARAMETER_BLOCK ParameterSnapshot,
    _In_ NTSTATUS OperationStatus,
    _In_ PVOID RequesterContext
);

FLT_POSTOP_CALLBACK_STATUS
PtPostOperationPassThrough(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_opt_ PVOID CompletionContext,
    _In_ FLT_POST_OPERATION_FLAGS Flags
);

FLT_PREOP_CALLBACK_STATUS
PtPreOperationNoPostOperationPassThrough(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Flt_CompletionContext_Outptr_ PVOID* CompletionContext
);

BOOLEAN
PtDoRequestOperationStatus(
    _In_ PFLT_CALLBACK_DATA Data
);

/*************************************************************************
Operation registration
*************************************************************************/

CONST FLT_OPERATION_REGISTRATION Callbacks[] = {
    { IRP_MJ_CREATE,                      0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_CREATE_NAMED_PIPE,           0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_CLOSE,                       0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_READ,                        0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_WRITE,                       0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_QUERY_INFORMATION,           0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_SET_INFORMATION,             0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_QUERY_EA,                    0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_SET_EA,                      0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_FLUSH_BUFFERS,               0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_QUERY_VOLUME_INFORMATION,    0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_SET_VOLUME_INFORMATION,      0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_DIRECTORY_CONTROL,           0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_FILE_SYSTEM_CONTROL,         0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_DEVICE_CONTROL,              0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_INTERNAL_DEVICE_CONTROL,     0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_SHUTDOWN,                    0, PtPreOperationNoPostOperationPassThrough, NULL },
    { IRP_MJ_LOCK_CONTROL,                0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_CLEANUP,                     0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_CREATE_MAILSLOT,             0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_QUERY_SECURITY,              0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_SET_SECURITY,                0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_QUERY_QUOTA,                 0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_SET_QUOTA,                   0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_PNP,                         0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_ACQUIRE_FOR_SECTION_SYNCHRONIZATION, 0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_RELEASE_FOR_SECTION_SYNCHRONIZATION, 0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_ACQUIRE_FOR_MOD_WRITE,       0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_RELEASE_FOR_MOD_WRITE,       0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_ACQUIRE_FOR_CC_FLUSH,        0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_RELEASE_FOR_CC_FLUSH,        0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_FAST_IO_CHECK_IF_POSSIBLE,   0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_NETWORK_QUERY_OPEN,          0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_MDL_READ,                    0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_MDL_READ_COMPLETE,           0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_PREPARE_MDL_WRITE,           0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_MDL_WRITE_COMPLETE,          0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_VOLUME_MOUNT,                0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_VOLUME_DISMOUNT,             0, PtPreOperationPassThrough, PtPostOperationPassThrough },
    { IRP_MJ_OPERATION_END }
};

/*************************************************************************
Filter registration
*************************************************************************/

CONST FLT_REGISTRATION FilterRegistration = {
    sizeof(FLT_REGISTRATION),
    FLT_REGISTRATION_VERSION,
    0,
    NULL,
    Callbacks,
    PtUnload,
    PtInstanceSetup,
    PtInstanceQueryTeardown,
    PtInstanceTeardownStart,
    PtInstanceTeardownComplete,
    NULL,
    NULL,
    NULL
};

/*************************************************************************
Discretionary per-process permissions with dynamic reload via IoWorkItem
*************************************************************************/

typedef enum {
    PERM_DENY = 0,
    PERM_READ = 1,
    PERM_WRITE = 2,
    PERM_FULL = 3
} PermissionLevel;

typedef struct {
    CHAR  ProcessName[256];
    WCHAR Path[512];
    PermissionLevel PermLevel;
} PROC_RULE;

typedef struct _RULE_TABLE {
    LONG Count;
    PROC_RULE Rules[64];
} RULE_TABLE;

static RULE_TABLE* g_ActiveTable = NULL;

static KTIMER g_ConfigTimer;
static KDPC   g_ConfigDpc;
static LARGE_INTEGER g_TimerPeriod;

static PIO_WORKITEM   g_ConfigWorkItem = NULL;
static PDEVICE_OBJECT g_WorkDeviceObject = NULL;
static volatile LONG  g_ReloadPending = 0;

static CHAR  g_LastConfigBuf[4096] = { 0 };
static ULONG g_LastConfigLen = 0;

static const WCHAR g_ConfigPathW[] = L"\\??\\C:\\LAB4\\Lab4\\Lab4\\config.txt";

/********** Helpers **********/

static
VOID
SafeCopyA(_Out_writes_bytes_(cbDst) PCHAR dst, SIZE_T cbDst, _In_opt_ PCCHAR src)
{
    if (!dst || cbDst == 0) return;
    dst[0] = '\0';
    if (!src) return;

    SIZE_T srcLen = strlen(src);
    SIZE_T copyLen = (srcLen < cbDst) ? srcLen : (cbDst - 1);
    if (copyLen > 0) {
        RtlCopyMemory(dst, src, copyLen);
    }
    dst[copyLen] = '\0';
}

static
PermissionLevel
ParseRightsToPerm(_In_z_ PCCHAR rights)
{
    if (!rights) return PERM_DENY;

    CHAR rightsBuf[64] = { 0 };
    SafeCopyA(rightsBuf, sizeof(rightsBuf), rights);

    for (size_t i = 0; rightsBuf[i] && i < sizeof(rightsBuf) - 1; ++i) {
        if (rightsBuf[i] >= 'A' && rightsBuf[i] <= 'Z') {
            rightsBuf[i] = (CHAR)(rightsBuf[i] - 'A' + 'a');
        }
    }

    if (strstr(rightsBuf, "full") != NULL) return PERM_FULL;
    if (strstr(rightsBuf, "deny") != NULL || strstr(rightsBuf, "none") != NULL) return PERM_DENY;

    BOOLEAN hasRead = (strstr(rightsBuf, "read") != NULL);
    BOOLEAN hasWrite = (strstr(rightsBuf, "write") != NULL);

    if (hasRead && hasWrite) return PERM_FULL;
    if (hasRead) return PERM_READ;
    if (hasWrite) return PERM_WRITE;
    return PERM_DENY;
}

static
BOOLEAN
PrefixMatchWithBoundary(_In_ PCUNICODE_STRING full, _In_ PCWSTR prefix)
{
    if (!full || !full->Buffer || !prefix) return FALSE;

    SIZE_T plen = wcslen(prefix);
    if (plen == 0) return FALSE;
    if (full->Length < (USHORT)(plen * sizeof(WCHAR))) return FALSE;

    if (wcsncmp(full->Buffer, prefix, plen) != 0) return FALSE;

    if (prefix[plen - 1] == L'\\') {
        return TRUE;
    }
    if (full->Length == (USHORT)(plen * sizeof(WCHAR))) {
        return TRUE;
    }
    return (full->Buffer[plen] == L'\\');
}

/********** Config I/O and parsing (PASSIVE_LEVEL only) **********/

static
NTSTATUS
ReadConfigFileIntoBuffer(_Out_writes_bytes_(cb) PCHAR buf, SIZE_T cb)
{
    if (!buf || cb == 0) return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(buf, cb);

    UNICODE_STRING path;
    RtlInitUnicodeString(&path, g_ConfigPathW);

    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);

    HANDLE h = NULL;
    IO_STATUS_BLOCK iosb = { 0 };
    NTSTATUS st = ZwCreateFile(&h,
        GENERIC_READ,
        &oa,
        &iosb,
        NULL,
        FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT,
        NULL, 0);
    if (!NT_SUCCESS(st)) {
        return st;
    }

    st = ZwReadFile(h, NULL, NULL, NULL, &iosb, buf, (ULONG)(cb - 1), NULL, NULL);
    ZwClose(h);

    if (NT_SUCCESS(st)) {
        buf[iosb.Information] = '\0'; 
    }
    else {
        buf[0] = '\0';
    }

    return st;
}

static
VOID
ParseBufferIntoTable(_In_reads_bytes_(bufSize) PCHAR buffer, _In_ ULONG bufSize, _Out_ RULE_TABLE* tbl)
{
    tbl->Count = 0;
    if (!buffer || bufSize == 0) return;

    CHAR* parseBuffer = (CHAR*)ExAllocatePool2(POOL_FLAG_PAGED, bufSize + 1, 'prsB');
    if (!parseBuffer) return;

    RtlCopyMemory(parseBuffer, buffer, bufSize);
    parseBuffer[bufSize] = '\0';

    CHAR* curSection = NULL;
    CHAR* p = parseBuffer;
    CHAR* end = parseBuffer + bufSize;

    while (p < end && tbl->Count < (LONG)RTL_NUMBER_OF(tbl->Rules)) {
        CHAR* nl = strchr(p, '\n');
        if (nl) { *nl = '\0'; }
        CHAR* next = nl ? (nl + 1) : end;

        SIZE_T len = strlen(p);
        while (len > 0 && (p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) {
            p[--len] = '\0';
        }

        if (*p == '\0' || *p == ';' || *p == '#') { p = next; continue; }

        if (*p == '[') {
            CHAR* rb = strchr(p, ']');
            if (rb) {
                *rb = '\0';
                curSection = p + 1;
            }
            p = next; continue;
        }

        if (curSection && _stricmp(curSection, "Permissions") == 0) {
            CHAR* eq = strchr(p, '=');
            if (!eq) { p = next; continue; }
            *eq = '\0';

            CHAR* key = p;
            CHAR* value = eq + 1;

            while (*key == ' ' || *key == '\t') key++;
            CHAR* keyEnd = key + strlen(key) - 1;
            while (keyEnd > key && (*keyEnd == ' ' || *keyEnd == '\t')) *keyEnd-- = '\0';

            while (*value == ' ' || *value == '\t') value++;
            CHAR* valueEnd = value + strlen(value) - 1;
            while (valueEnd > value && (*valueEnd == ' ' || *valueEnd == '\t')) *valueEnd-- = '\0';

            CHAR* comma = strrchr(value, ',');
            if (!comma) { p = next; continue; }
            *comma = '\0';
            CHAR* rights = comma + 1;

            while (*rights == ' ' || *rights == '\t') rights++;
            CHAR* rightsEnd = rights + strlen(rights) - 1;
            while (rightsEnd > rights && (*rightsEnd == ' ' || *rightsEnd == '\t')) *rightsEnd-- = '\0';

            PROC_RULE* r = &tbl->Rules[tbl->Count];

            RtlZeroMemory(r->ProcessName, sizeof(r->ProcessName));
            SafeCopyA(r->ProcessName, sizeof(r->ProcessName), key);

            RtlZeroMemory(r->Path, sizeof(r->Path));
            if (value && strlen(value) >= 3 && value[1] == ':' && (value[2] == '\\' || value[2] == '/')) {
                RtlStringCbPrintfW(r->Path, sizeof(r->Path), L"\\Device\\HarddiskVolume3\\%S", value + 3);
            }
            else if (value) {
                RtlStringCbPrintfW(r->Path, sizeof(r->Path), L"%S", value);
            }

            r->PermLevel = ParseRightsToPerm(rights);

            tbl->Count++;
        }

        p = next;
    }

    ExFreePoolWithTag(parseBuffer, 'prsB');
}

/********** Reload mechanics **********/

static
VOID
ConfigReloadWorker(_In_ PDEVICE_OBJECT DeviceObject, _In_opt_ PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Context);

    if (InterlockedCompareExchange(&g_DriverUnloading, 0, 0) != 0) {
        InterlockedExchange(&g_ReloadPending, 0);
        return;
    }

    CHAR buffer[4096] = { 0 };
    NTSTATUS st = ReadConfigFileIntoBuffer(buffer, sizeof(buffer));
    if (!NT_SUCCESS(st)) {
        InterlockedExchange(&g_ReloadPending, 0);
        return;
    }

    ULONG newLen = (ULONG)strlen(buffer);
    BOOLEAN changed = TRUE;

    if (newLen == g_LastConfigLen && newLen < sizeof(g_LastConfigBuf)) {
        if (RtlCompareMemory(buffer, g_LastConfigBuf, newLen) == newLen) {
            changed = FALSE;
        }
    }

    if (changed) {
        RULE_TABLE* newTbl = (RULE_TABLE*)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(RULE_TABLE), 'rulT');
        if (newTbl) {
            RtlZeroMemory(newTbl, sizeof(*newTbl));
            ParseBufferIntoTable(buffer, newLen, newTbl);

            KIRQL oldIrql;
            KeAcquireSpinLock(&g_TableLock, &oldIrql);

            RULE_TABLE* old = g_ActiveTable;
            g_ActiveTable = newTbl;

            KeReleaseSpinLock(&g_TableLock, oldIrql);

            if (old) {
                ExFreePoolWithTag(old, 'rulT');
            }

            if (newLen < sizeof(g_LastConfigBuf)) {
                RtlZeroMemory(g_LastConfigBuf, sizeof(g_LastConfigBuf));
                RtlCopyMemory(g_LastConfigBuf, buffer, newLen);
                g_LastConfigLen = newLen;
            }
            else {
                g_LastConfigLen = 0;
            }
        }
    }

    InterlockedExchange(&g_ReloadPending, 0);
}

static
VOID
ConfigReloadDpc(_In_ KDPC* Dpc, _In_opt_ PVOID DeferredContext, _In_opt_ PVOID SystemArg1, _In_opt_ PVOID SystemArg2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(DeferredContext);
    UNREFERENCED_PARAMETER(SystemArg1);
    UNREFERENCED_PARAMETER(SystemArg2);

    if (InterlockedCompareExchange(&g_DriverUnloading, 0, 0) != 0) {
        return;
    }

    if (g_ConfigWorkItem && InterlockedCompareExchange(&g_ReloadPending, 1, 0) == 0) {
        IoQueueWorkItem(g_ConfigWorkItem, (PIO_WORKITEM_ROUTINE)ConfigReloadWorker, DelayedWorkQueue, NULL);
    }
}

/*************************************************************************
Instance routines
*************************************************************************/

#ifdef ALLOC_PRAGMA
#pragma alloc_text(INIT, DriverEntry)
#pragma alloc_text(PAGE, PtUnload)
#pragma alloc_text(PAGE, PtInstanceQueryTeardown)
#pragma alloc_text(PAGE, PtInstanceSetup)
#pragma alloc_text(PAGE, PtInstanceTeardownStart)
#pragma alloc_text(PAGE, PtInstanceTeardownComplete)
#endif

NTSTATUS
PtInstanceSetup(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_SETUP_FLAGS Flags,
    _In_ DEVICE_TYPE VolumeDeviceType,
    _In_ FLT_FILESYSTEM_TYPE VolumeFilesystemType
)
{
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(VolumeDeviceType);
    UNREFERENCED_PARAMETER(VolumeFilesystemType);

    PAGED_CODE();
    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtInstanceSetup: Entered\n"));
    return STATUS_SUCCESS;
}

NTSTATUS
PtInstanceQueryTeardown(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_QUERY_TEARDOWN_FLAGS Flags
)
{
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(Flags);

    PAGED_CODE();
    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtInstanceQueryTeardown: Entered\n"));
    return STATUS_SUCCESS;
}

VOID
PtInstanceTeardownStart(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_TEARDOWN_FLAGS Flags
)
{
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(Flags);

    PAGED_CODE();
    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtInstanceTeardownStart: Entered\n"));
}

VOID
PtInstanceTeardownComplete(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_TEARDOWN_FLAGS Flags
)
{
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(Flags);

    PAGED_CODE();
    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtInstanceTeardownComplete: Entered\n"));
}

/*************************************************************************
MiniFilter initialization and unload routines.
*************************************************************************/

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
)
{
    UNREFERENCED_PARAMETER(RegistryPath);
    NTSTATUS status;

    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!DriverEntry: Entered\n"));

    KeInitializeSpinLock(&g_TableLock);

    status = FltRegisterFilter(DriverObject, &FilterRegistration, &gFilterHandle);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = FltStartFiltering(gFilterHandle);
    if (!NT_SUCCESS(status)) {
        FltUnregisterFilter(gFilterHandle);
        return status;
    }

    UNICODE_STRING devName;
    RtlInitUnicodeString(&devName, L"\\Device\\PtReloadDev");
    status = IoCreateDevice(DriverObject,
        0,
        &devName,
        FILE_DEVICE_UNKNOWN,
        0,
        FALSE,
        &g_WorkDeviceObject);
    if (NT_SUCCESS(status)) {
        g_ConfigWorkItem = IoAllocateWorkItem(g_WorkDeviceObject);
        if (!g_ConfigWorkItem) {
            IoDeleteDevice(g_WorkDeviceObject);
            g_WorkDeviceObject = NULL;
        }
    }
    else {
        g_WorkDeviceObject = NULL;
        g_ConfigWorkItem = NULL;
    }

    if (g_ConfigWorkItem) {
        CHAR buffer[4096] = { 0 };
        if (NT_SUCCESS(ReadConfigFileIntoBuffer(buffer, sizeof(buffer)))) {
            RULE_TABLE* t = (RULE_TABLE*)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(RULE_TABLE), 'rulT');
            if (t) {
                RtlZeroMemory(t, sizeof(*t));
                ParseBufferIntoTable(buffer, (ULONG)strlen(buffer), t);

                KIRQL oldIrql;
                KeAcquireSpinLock(&g_TableLock, &oldIrql);
                g_ActiveTable = t;
                KeReleaseSpinLock(&g_TableLock, oldIrql);

                ULONG len = (ULONG)strlen(buffer);
                if (len < sizeof(g_LastConfigBuf)) {
                    RtlCopyMemory(g_LastConfigBuf, buffer, len);
                    g_LastConfigLen = len;
                }
            }
        }

        KeInitializeTimerEx(&g_ConfigTimer, NotificationTimer);
        KeInitializeDpc(&g_ConfigDpc, ConfigReloadDpc, NULL);
        g_TimerPeriod.QuadPart = -(LONGLONG)500 * 1000 * 10; 
        KeSetTimerEx(&g_ConfigTimer, g_TimerPeriod, 500, &g_ConfigDpc);
    }

    return STATUS_SUCCESS;
}

NTSTATUS
PtUnload(
    _In_ FLT_FILTER_UNLOAD_FLAGS Flags
)
{
    UNREFERENCED_PARAMETER(Flags);

    PAGED_CODE();

    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtUnload: Entered\n"));

    InterlockedExchange(&g_DriverUnloading, 1);

    KeCancelTimer(&g_ConfigTimer);

    for (int i = 0; i < 200 && g_ReloadPending != 0; ++i) {
        LARGE_INTEGER interval;
        interval.QuadPart = -(LONGLONG)10 * 1000; 
        KeDelayExecutionThread(KernelMode, FALSE, &interval);
    }

    if (g_ConfigWorkItem) {
        IoFreeWorkItem(g_ConfigWorkItem);
        g_ConfigWorkItem = NULL;
    }
    if (g_WorkDeviceObject) {
        IoDeleteDevice(g_WorkDeviceObject);
        g_WorkDeviceObject = NULL;
    }

    KIRQL oldIrql;
    KeAcquireSpinLock(&g_TableLock, &oldIrql);
    RULE_TABLE* tbl = g_ActiveTable;
    g_ActiveTable = NULL;
    KeReleaseSpinLock(&g_TableLock, oldIrql);

    if (tbl) {
        ExFreePoolWithTag(tbl, 'rulT');
    }

    if (gFilterHandle) {
        FltUnregisterFilter(gFilterHandle);
        gFilterHandle = NULL;
    }

    return STATUS_SUCCESS;
}

/*************************************************************************
MiniFilter callback routines.
*************************************************************************/

static
__forceinline
BOOLEAN
IsWriteOp(_In_ PFLT_CALLBACK_DATA Data)
{
    UCHAR mj = Data->Iopb->MajorFunction;
    return (mj == IRP_MJ_WRITE ||
        mj == IRP_MJ_SET_INFORMATION ||
        mj == IRP_MJ_SET_EA ||
        mj == IRP_MJ_SET_QUOTA ||
        mj == IRP_MJ_SET_VOLUME_INFORMATION);
}

static
__forceinline
BOOLEAN
IsReadOp(_In_ PFLT_CALLBACK_DATA Data)
{
    return (Data->Iopb->MajorFunction == IRP_MJ_READ);
}


FLT_PREOP_CALLBACK_STATUS
PtPreOperationPassThrough(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Flt_CompletionContext_Outptr_ PVOID* CompletionContext
)
{
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(CompletionContext);

    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtPreOperationPassThrough: Entered\n"));

    if (Data->Iopb->MajorFunction == IRP_MJ_CREATE) {
        ULONG create_options = Data->Iopb->Parameters.Create.Options;
        ULONG create_disposition = (create_options >> 24) & 0x000000FF;

        if (create_disposition == FILE_CREATE ||
            create_disposition == FILE_OVERWRITE_IF ||
            create_disposition == FILE_SUPERSEDE ||
            create_disposition == FILE_OVERWRITE) {

            KIRQL oldIrql;
            KeAcquireSpinLock(&g_TableLock, &oldIrql);
            RULE_TABLE* tbl = g_ActiveTable;
            if (tbl) {
                InterlockedIncrement(&tbl->Count);
            }
            KeReleaseSpinLock(&g_TableLock, oldIrql);

            if (!tbl || tbl->Count <= 1) {
                if (tbl) {
                    InterlockedDecrement(&tbl->Count);
                }
                return FLT_PREOP_SUCCESS_WITH_CALLBACK;
            }

            PCHAR procName = PsGetProcessImageFileName(PsGetCurrentProcess());
            if (!procName || procName[0] == '\0') {
                InterlockedDecrement(&tbl->Count);
                return FLT_PREOP_SUCCESS_WITH_CALLBACK;
            }

            PFLT_FILE_NAME_INFORMATION finfo = NULL;
            NTSTATUS status = FltGetFileNameInformation(
                Data,
                FLT_FILE_NAME_NORMALIZED | FLT_FILE_NAME_QUERY_ALWAYS_ALLOW_CACHE_LOOKUP,
                &finfo
            );

            if (!NT_SUCCESS(status) || !finfo) {
                InterlockedDecrement(&tbl->Count);
                return FLT_PREOP_SUCCESS_WITH_CALLBACK;
            }

            status = FltParseFileNameInformation(finfo);
            if (!NT_SUCCESS(status)) {
                FltReleaseFileNameInformation(finfo);
                InterlockedDecrement(&tbl->Count);
                return FLT_PREOP_SUCCESS_WITH_CALLBACK;
            }

            UNICODE_STRING fullName = finfo->Name;
            PermissionLevel effective = PERM_FULL;

            for (LONG i = 0; i < tbl->Count - 1; i++) {
                PROC_RULE* r = &tbl->Rules[i];

                if (_stricmp(procName, r->ProcessName) != 0) {
                    continue;
                }

                if (PrefixMatchWithBoundary(&fullName, r->Path)) {
                    effective = r->PermLevel;
                    break;
                }
            }

            if (effective == PERM_DENY ||
                (effective == PERM_READ && create_disposition != FILE_OPEN)) {
                DbgPrint("[PassThrough] Create access denied %wZ for %s (disposition: %lu)\n",
                    &fullName, procName, create_disposition);
                FltReleaseFileNameInformation(finfo);
                InterlockedDecrement(&tbl->Count);
                Data->IoStatus.Status = STATUS_ACCESS_DENIED;
                Data->IoStatus.Information = 0;
                return FLT_PREOP_COMPLETE;
            }

            FltReleaseFileNameInformation(finfo);
            InterlockedDecrement(&tbl->Count);
        }
    }

    if (IsWriteOp(Data)) {
        KIRQL oldIrql;
        KeAcquireSpinLock(&g_TableLock, &oldIrql);
        RULE_TABLE* tbl = g_ActiveTable;
        if (tbl) {
            InterlockedIncrement(&tbl->Count);
        }
        KeReleaseSpinLock(&g_TableLock, oldIrql);

        if (!tbl || tbl->Count <= 1) {
            if (tbl) {
                InterlockedDecrement(&tbl->Count);
            }
            return FLT_PREOP_SUCCESS_WITH_CALLBACK;
        }

        PCHAR procName = PsGetProcessImageFileName(PsGetCurrentProcess());
        if (!procName || procName[0] == '\0') {
            InterlockedDecrement(&tbl->Count);
            return FLT_PREOP_SUCCESS_WITH_CALLBACK;
        }

        if (!Data->Iopb || !Data->Iopb->TargetFileObject) {
            InterlockedDecrement(&tbl->Count);
            return FLT_PREOP_SUCCESS_WITH_CALLBACK;
        }

        PFLT_FILE_NAME_INFORMATION finfo = NULL;
        NTSTATUS status = FltGetFileNameInformation(
            Data,
            FLT_FILE_NAME_NORMALIZED | FLT_FILE_NAME_QUERY_ALWAYS_ALLOW_CACHE_LOOKUP,
            &finfo
        );
        if (!NT_SUCCESS(status) || !finfo) {
            InterlockedDecrement(&tbl->Count);
            return FLT_PREOP_SUCCESS_WITH_CALLBACK;
        }

        status = FltParseFileNameInformation(finfo);
        if (!NT_SUCCESS(status)) {
            FltReleaseFileNameInformation(finfo);
            InterlockedDecrement(&tbl->Count);
            return FLT_PREOP_SUCCESS_WITH_CALLBACK;
        }

        UNICODE_STRING fullName = finfo->Name;
        PermissionLevel effective = PERM_FULL;

        for (LONG i = 0; i < tbl->Count - 1; i++) {
            PROC_RULE* r = &tbl->Rules[i];

            if (_stricmp(procName, r->ProcessName) != 0) {
                continue;
            }

            if (PrefixMatchWithBoundary(&fullName, r->Path)) {
                effective = r->PermLevel;
                break;
            }
        }

        if (effective == PERM_DENY) {
            DbgPrint("[PassThrough] Write access denied %wZ for %s\n", &fullName, procName);
            FltReleaseFileNameInformation(finfo);
            InterlockedDecrement(&tbl->Count);
            Data->IoStatus.Status = STATUS_ACCESS_DENIED;
            Data->IoStatus.Information = 0;
            return FLT_PREOP_COMPLETE;
        }

        if (effective != PERM_FULL && effective != PERM_WRITE) {
            DbgPrint("[PassThrough] Write denied %wZ for %s\n", &fullName, procName);
            FltReleaseFileNameInformation(finfo);
            InterlockedDecrement(&tbl->Count);
            Data->IoStatus.Status = STATUS_ACCESS_DENIED;
            Data->IoStatus.Information = 0;
            return FLT_PREOP_COMPLETE;
        }

        FltReleaseFileNameInformation(finfo);
        InterlockedDecrement(&tbl->Count);
    }

    return FLT_PREOP_SUCCESS_WITH_CALLBACK;
}


VOID
PtOperationStatusCallback(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ PFLT_IO_PARAMETER_BLOCK ParameterSnapshot,
    _In_ NTSTATUS OperationStatus,
    _In_ PVOID RequesterContext
)
{
    UNREFERENCED_PARAMETER(FltObjects);

    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtOperationStatusCallback: Entered\n"));

    PT_DBG_PRINT(PTDBG_TRACE_OPERATION_STATUS,
        ("PassThrough!PtOperationStatusCallback: Status=%08x ctx=%p IrpMj=%02x.%02x \"%s\"\n",
            OperationStatus,
            RequesterContext,
            ParameterSnapshot->MajorFunction,
            ParameterSnapshot->MinorFunction,
            FltGetIrpName(ParameterSnapshot->MajorFunction)));
}

FLT_POSTOP_CALLBACK_STATUS
PtPostOperationPassThrough(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_opt_ PVOID CompletionContext,
    _In_ FLT_POST_OPERATION_FLAGS Flags
)
{
    UNREFERENCED_PARAMETER(Data);
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(CompletionContext);
    UNREFERENCED_PARAMETER(Flags);

    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtPostOperationPassThrough: Entered\n"));

    return FLT_POSTOP_FINISHED_PROCESSING;
}

FLT_PREOP_CALLBACK_STATUS
PtPreOperationNoPostOperationPassThrough(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Flt_CompletionContext_Outptr_ PVOID* CompletionContext
)
{
    UNREFERENCED_PARAMETER(Data);
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(CompletionContext);

    PT_DBG_PRINT(PTDBG_TRACE_ROUTINES, ("PassThrough!PtPreOperationNoPostOperationPassThrough: Entered\n"));

    return FLT_PREOP_SUCCESS_NO_CALLBACK;
}

BOOLEAN
PtDoRequestOperationStatus(
    _In_ PFLT_CALLBACK_DATA Data
)
{
    PFLT_IO_PARAMETER_BLOCK iopb = Data->Iopb;

    return (BOOLEAN)
        (((iopb->MajorFunction == IRP_MJ_FILE_SYSTEM_CONTROL) &&
            ((iopb->Parameters.FileSystemControl.Common.FsControlCode == FSCTL_REQUEST_FILTER_OPLOCK) ||
                (iopb->Parameters.FileSystemControl.Common.FsControlCode == FSCTL_REQUEST_BATCH_OPLOCK) ||
                (iopb->Parameters.FileSystemControl.Common.FsControlCode == FSCTL_REQUEST_OPLOCK_LEVEL_1) ||
                (iopb->Parameters.FileSystemControl.Common.FsControlCode == FSCTL_REQUEST_OPLOCK_LEVEL_2)))
            ||
            ((iopb->MajorFunction == IRP_MJ_DIRECTORY_CONTROL) &&
                (iopb->MinorFunction == IRP_MN_NOTIFY_CHANGE_DIRECTORY)));
}
