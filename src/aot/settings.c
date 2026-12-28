// The OS field layout is shared by single-value queries and XC_MAX_OS.
// Preserve SDK defaults until the guest actually writes to this profile.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include "kernel.h"

static const uint8_t offsets[] = {
    4, 8, 12, 24, 28, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80, 84, 88, 92
};
enum { OS_SIZE = 96 };
static SRWLOCK settings_lock = SRWLOCK_INIT;

static NTSTATUS read_settings(uint8_t *block) {
    FILE *fp = _wfopen(L"state\\user.bin", L"rb");
    if (!fp) {
        if (errno != ENOENT) return (NTSTATUS)0xC0000185;
        return xbox_ExQueryNonVolatileSetting(XC_MAX_OS, NULL, block, OS_SIZE, NULL);
    }
    int ok = fread(block, 1, OS_SIZE, fp) == OS_SIZE && fgetc(fp) == EOF && !ferror(fp);
    fclose(fp);
    return ok ? STATUS_SUCCESS : (NTSTATUS)0xC000003E;
}

NTSTATUS native_query(ULONG index, PULONG type, PVOID value, ULONG length, PULONG result) {
    if (index != XC_MAX_OS && index >= sizeof(offsets))
        return xbox_ExQueryNonVolatileSetting(index, type, value, length, result);
    ULONG size = index == XC_MAX_OS ? OS_SIZE : 4;
    if (result) *result = size;
    if (type) *type = index == XC_MAX_OS || index == XC_TZ_STD_NAME || index == XC_TZ_DLT_NAME ? 3 : 4;
    if (length < size) return (NTSTATUS)0xC0000023;
    if (!value) return STATUS_INVALID_PARAMETER;
    uint8_t block[OS_SIZE];
    AcquireSRWLockShared(&settings_lock);
    NTSTATUS status = read_settings(block);
    ReleaseSRWLockShared(&settings_lock);
    if (status == STATUS_SUCCESS)
        memcpy(value, block + (index == XC_MAX_OS ? 0 : offsets[index]), size);
    return status;
}

NTSTATUS native_save(ULONG index, ULONG type, PVOID value, ULONG length) {
    if (index != XC_MAX_OS && index >= sizeof(offsets)) return (NTSTATUS)0xC00000BB;
    if (!value || length != (index == XC_MAX_OS ? OS_SIZE : 4) ||
        (type != 3 && type != 4)) return STATUS_INVALID_PARAMETER;
    uint8_t block[OS_SIZE];
    AcquireSRWLockExclusive(&settings_lock);
    NTSTATUS status = read_settings(block);
    if (status == STATUS_SUCCESS) {
        memcpy(block + (index == XC_MAX_OS ? 0 : offsets[index]), value, length);
        FILE *fp = _wfopen(L"state\\user.tmp", L"wb");
        int ok = fp && fwrite(block, 1, OS_SIZE, fp) == OS_SIZE;
        if (fp && fclose(fp)) ok = 0;
        if (!ok || !MoveFileExW(L"state\\user.tmp", L"state\\user.bin",
                                 MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            status = (NTSTATUS)0xC0000185;
    }
    ReleaseSRWLockExclusive(&settings_lock);
    return status;
}
