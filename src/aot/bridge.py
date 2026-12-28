def bridge_source(source):
    # XLaunchNewImage passes a 4 KiB page through a quick reboot. Only
    # the supervisor resolves its path, against a verified media catalog.
    patches = [
        ("    if (handle == BRIDGE_CDROM_HANDLE) {", r"""
    // IOCTL_CDROM_CHECK_VERIFY may also request the media change count.
    if (handle == BRIDGE_CDROM_HANDLE && ioctl == 0x24800) {
        ULONG tray, changes;
        xbox_HalReadSMCTrayState(&tray, &changes);
        NTSTATUS status = STATUS_SUCCESS;
        ULONG written = 0;
        if (tray != 0x60) status = (NTSTATUS)0xC0000013; /* no media */
        else if (out_len) {
            if (out_len < sizeof(changes)) status = (NTSTATUS)0xC0000023;
            else if (!bridge_buf_ok(out_va, sizeof(changes), "IOCTL_CDROM_CHECK_VERIFY"))
                status = (NTSTATUS)0xC0000005;
            else {
                BRIDGE_MEM32(out_va) = changes;
                written = sizeof(changes);
            }
        }
        bridge_write_iostatus(ios_va, status, written);
        g_eax = status;
        return;
    }
    // IOCTL_CDROM_READ_TOC. A single XDVDFS data track has no audio
    // sessions. Return the actual lead-out in minutes, seconds and frames.
    if (handle == BRIDGE_CDROM_HANDLE && ioctl == 0x24000) {
        const char *size = getenv("XBOX_NATIVE_SECTORS");
        uint64_t frames = size ? _strtoui64(size, NULL, 10) : 0;
        ULONG tray, changes;
        xbox_HalReadSMCTrayState(&tray, &changes);
        NTSTATUS status = STATUS_SUCCESS;
        if (tray != 0x60) status = (NTSTATUS)0xC0000013; /* no media */
        else if (!frames || frames >= 256 * 60 * 75 - 150) status = (NTSTATUS)0xC0000010;
        else if (!out_va || out_len < 804) status = (NTSTATUS)0xC0000023;
        else {
            uint8_t *toc = XBOX_TO_NATIVE(out_va);
            memset(toc, 0, 804);
            toc[1] = 18;
            toc[2] = toc[3] = toc[6] = 1;
            toc[5] = 0x14;
            toc[10] = 2;
            toc[13] = 0x16;
            toc[14] = 0xAA;
            frames += 150;
            toc[17] = (uint8_t)(frames / 4500);
            toc[18] = (uint8_t)((frames / 75) % 60);
            toc[19] = (uint8_t)(frames % 75);
        }
        bridge_write_iostatus(ios_va, status, status == STATUS_SUCCESS ? 804 : 0);
        g_eax = status;
        return;
    }
    if (handle == BRIDGE_CDROM_HANDLE) {"""),
        (r'    return _stricmp(path, "\\Device\\CdRom0") == 0;',
         r'    return _stricmp(path, "\\Device\\CdRom0") == 0 || !_stricmp(path, "CDROM0:");'),
        ("    if (state_ptr) BRIDGE_MEM32(state_ptr) = 0x10;  /* No disc */\n"
         "    if (count_ptr) BRIDGE_MEM32(count_ptr) = 0;",
         "    ULONG tray, count;\n    xbox_HalReadSMCTrayState(&tray, &count);\n"
         "    if (state_ptr) BRIDGE_MEM32(state_ptr) = tray;\n"
         "    if (count_ptr) BRIDGE_MEM32(count_ptr) = count;"),
        ("static void bridge_ExQueryNonVolatileSetting(void)", """
NTSTATUS native_query(ULONG, PULONG, PVOID, ULONG, PULONG);
NTSTATUS native_save(ULONG, ULONG, PVOID, ULONG);
static void bridge_ExQueryNonVolatileSetting(void)"""),
        ("NTSTATUS st = xbox_ExQueryNonVolatileSetting(", "NTSTATUS st = native_query("),
        ("g_eax = (uint32_t)xbox_ExSaveNonVolatileSetting(\n"
         "        STACK_ARG(0), STACK_ARG(1), XBOX_TO_NATIVE(STACK_ARG(2)),",
         "g_eax = (uint32_t)native_save(\n"
         "        STACK_ARG(0), STACK_ARG(1), STACK_ARG(2) ? XBOX_TO_NATIVE(STACK_ARG(2)) : NULL,"),
        ("    /* Object-type exports.", """
    if (_wgetenv(L"XBOX_NATIVE_IN")) {
        FILE *in = _wfopen(_wgetenv(L"XBOX_NATIVE_IN"), L"rb");
        uint32_t page = xbox_HeapAlloc(4096, 4096);
        if (!in || !page || fread(XBOX_TO_NATIVE(page), 1, 4096, in) != 4096 ||
            fgetc(in) != EOF || ferror(in)) ExitProcess(35);
        fclose(in);
        BRIDGE_MEM32(XBOX_KERNEL_DATA_BASE + KDATA_LAUNCH_DATA_PAGE) = page;
    }

    /* Object-type exports."""),
        ('    fprintf(stderr, "  Kernel data exports: initialized', """
    const char *image = getenv("XBOX_NATIVE_IMAGE");
    if (image) {
        size_t len = strlen(image);
        if (len >= 64) ExitProcess(35);
        memcpy(XBOX_TO_NATIVE(XBOX_KERNEL_DATA_BASE + KDATA_XE_IMAGE_BUF), image, len + 1);
        BRIDGE_MEM16(XBOX_KERNEL_DATA_BASE + KDATA_XE_IMAGE_FILENAME) = (uint16_t)len;
        BRIDGE_MEM16(XBOX_KERNEL_DATA_BASE + KDATA_XE_IMAGE_FILENAME + 2) = (uint16_t)(len + 1);
    }
    fprintf(stderr, "  Kernel data exports: initialized"""),
        ("    xbox_HalReturnToFirmware(routine);", """
    if (routine == 2 && _wgetenv(L"XBOX_NATIVE_OUT")) {
        uint32_t page = BRIDGE_MEM32(XBOX_KERNEL_DATA_BASE + KDATA_LAUNCH_DATA_PAGE);
        if (page) {
            if ((page & 0xfff) || (page & 0x7fffffff) >= 0x04000000u) ExitProcess(35);
            FILE *out = _wfopen(_wgetenv(L"XBOX_NATIVE_OUT"), L"wb");
            if (!out || fwrite(XBOX_TO_NATIVE(page), 1, 4096, out) != 4096 ||
                fclose(out)) ExitProcess(35);
        }
    }
    xbox_HalReturnToFirmware(routine);"""),
    ]
    for anchor, value in patches:
        if source.count(anchor) != 1:
            raise ValueError("unexpected launch bridge")
        source = source.replace(anchor, value)
    return source


def mount_source(path, hal):
    # A mounted optical volume must never replace partition 2.
    rule = "            sub_dir   = s_rules[i].sub_win;"
    if path.count(rule) != 1:
        raise ValueError("unexpected volume resolver")
    path = path.replace(rule, rule + r"""
            if (!_strnicmp(s_rules[i].prefix, "\\Device\\CdRom0", 14)) {
                const wchar_t *disc = _wgetenv(L"XBOX_NATIVE_DISC");
                if (disc) {
                    if (wcslen(disc) + strlen(remainder) + 2 > buf_size ||
                        strstr(remainder, "..") || strchr(remainder, ':')) return FALSE;
                    base_dir = disc;
                }
            }""")
    function = "ULONG __stdcall xbox_HalReadSMCTrayState("
    if hal.count(function) != 1:
        raise ValueError("unexpected tray query")
    hal = hal.replace(function, """
static ULONG native_tray(ULONG *changes)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static ULONG last = 0x40, count;
    const wchar_t *open = _wgetenv(L"XBOX_NATIVE_TRAY_OPEN");
    ULONG state = open && GetFileAttributesW(open) != INVALID_FILE_ATTRIBUTES
                ? 0x10 : (_wgetenv(L"XBOX_NATIVE_DISC") ? 0x60 : 0x40);
    AcquireSRWLockExclusive(&lock);
    if (state != last) {
        ++count;
        last = state;
        fprintf(stderr, "[DVD] state %lX change %lu\\n", state, count);
    }
    if (changes) *changes = count;
    ReleaseSRWLockExclusive(&lock);
    return state;
}

""" + function)
    tray = "        *TrayState = 0x10;"
    change = "        *TrayStateChangeCount = 0;"
    smbus = "            *DataValue = 0x60;"
    block = "    if (TrayState)\n" + tray + "\n    if (TrayStateChangeCount)\n" + change
    if hal.count(block) != 1 or hal.count(smbus) != 1:
        raise ValueError("unexpected tray implementation")
    hal = hal.replace(block, "    ULONG state = native_tray(TrayStateChangeCount);\n"
                             "    if (TrayState) *TrayState = state;")
    return path, hal.replace(smbus, "            *DataValue = native_tray(NULL);")
