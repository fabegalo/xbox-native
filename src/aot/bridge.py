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
        extern unsigned long long native_disc_sectors(void);
        uint64_t frames = native_disc_sectors();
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
    /* HalRebootRoutine and HalQuickRebootRoutine both start the console again.
     * Memory, and so the launch page, survives only the quick one. An empty
     * file asks the supervisor for the kernel's own boot order. */
    if ((routine == 1 || routine == 2) && _wgetenv(L"XBOX_NATIVE_OUT")) {
        uint32_t page = routine == 2 ? BRIDGE_MEM32(XBOX_KERNEL_DATA_BASE + KDATA_LAUNCH_DATA_PAGE) : 0;
        FILE *out = _wfopen(_wgetenv(L"XBOX_NATIVE_OUT"), L"wb");
        if (!out) ExitProcess(35);
        if (page) {
            if ((page & 0xfff) || (page & 0x7fffffff) >= 0x04000000u) ExitProcess(35);
            if (fwrite(XBOX_TO_NATIVE(page), 1, 4096, out) != 4096) ExitProcess(35);
        }
        if (fclose(out)) ExitProcess(35);
    }
    xbox_HalReturnToFirmware(routine);"""),
    ]
    for anchor, value in patches:
        if source.count(anchor) != 1:
            raise ValueError("unexpected launch bridge")
        source = source.replace(anchor, value)
    return source


def link_source(io):
    # The object manager ignores case: a title may link b: and open B:.
    match = "strcmp(g_symlinks[i].link, name) == 0"
    if io.count(match) != 1:
        raise ValueError("unexpected symbolic link table")
    return io.replace(match, "_stricmp(g_symlinks[i].link, name) == 0")


def mount_source(path, hal):
    # The console kernel links CdRom0: to the optical device by itself. Titles
    # never register it, and the SDK resolves only single drive letters.
    link = r"""    if (match_prefix(xbox_path, "\\??\\") && xbox_path[4] && xbox_path[5] == ':')"""
    if path.count(link) != 1:
        raise ValueError("unexpected symbolic link resolver")
    path = path.replace(link, r"""    rest = xbox_path + match_prefix(xbox_path, "\\??\\");
    i = match_prefix(rest, "CdRom0:");
    if (i) {
        rest += i;
        while (*rest == '\\' || *rest == '/') rest++;
        i = snprintf(out, out_size, "\\Device\\CdRom0\\%s", rest);
        return i > 0 && (size_t)i < out_size;
    }

""" + link)
    include = "static int resolve_symlink("
    if path.count(include) != 1:
        raise ValueError("unexpected symbolic link resolver")
    path = path.replace(include, "const wchar_t *native_disc(void);\n" + include)
    # A mounted optical volume must never replace partition 2.
    rule = "            sub_dir   = s_rules[i].sub_win;"
    if path.count(rule) != 1:
        raise ValueError("unexpected volume resolver")
    path = path.replace(rule, rule + r"""
            if (!_strnicmp(s_rules[i].prefix, "\\Device\\CdRom0", 14)) {
                /* An empty or open drive holds no files. */
                const wchar_t *disc = native_disc();
                if (!disc || wcslen(disc) + strlen(remainder) + 2 > buf_size ||
                    strstr(remainder, "..") || strchr(remainder, ':')) return FALSE;
                base_dir = disc;
            }""")
    function = "ULONG __stdcall xbox_HalReadSMCTrayState("
    if hal.count(function) != 1:
        raise ValueError("unexpected tray query")
    hal = hal.replace(function, """
/* The supervisor owns the drive and replaces one small file: the tray state,
 * the disc's sectors and its files. Opens share deletion so it can do that
 * at any time. An unreadable file keeps the previous state. */
static SRWLOCK native_drive_lock = SRWLOCK_INIT;
static ULONG native_drive_state = 0x40, native_drive_changes;
static unsigned long long native_drive_sectors;
static wchar_t native_drive_media[1024];

static void native_drive_poll(void)
{
    static ULONGLONG next;
    ULONGLONG now = GetTickCount64();
    const wchar_t *name = _wgetenv(L"XBOX_NATIVE_DRIVE");
    if (!name || now < next) return;
    next = now + 100;
    HANDLE file = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    char text[4096], *end, *line;
    DWORD size = 0;
    BOOL ok = ReadFile(file, text, sizeof(text) - 1, &size, NULL);
    CloseHandle(file);
    text[ok ? size : 0] = 0;
    ULONG state = strtoul(text, &end, 16);
    unsigned long long sectors = strtoull(end, &end, 10);
    if (*end != '\\n' || !(line = strchr(end + 1, '\\n'))) return;
    *line = 0;
    if (state == native_drive_state) return;
    if (!MultiByteToWideChar(CP_UTF8, 0, end + 1, -1, native_drive_media, 1024)) return;
    native_drive_state = state;
    native_drive_sectors = sectors;
    ++native_drive_changes;
    fprintf(stderr, "[DVD] state %lX change %lu\\n", state, native_drive_changes);
}

static ULONG native_tray(ULONG *changes)
{
    AcquireSRWLockExclusive(&native_drive_lock);
    native_drive_poll();
    ULONG state = native_drive_state;
    if (changes) *changes = native_drive_changes;
    ReleaseSRWLockExclusive(&native_drive_lock);
    return state;
}

unsigned long long native_disc_sectors(void)
{
    AcquireSRWLockExclusive(&native_drive_lock);
    native_drive_poll();
    unsigned long long sectors = native_drive_state == 0x60 ? native_drive_sectors : 0;
    ReleaseSRWLockExclusive(&native_drive_lock);
    return sectors;
}

const wchar_t *native_disc(void)
{
    static __declspec(thread) wchar_t media[1024];
    AcquireSRWLockExclusive(&native_drive_lock);
    native_drive_poll();
    BOOL loaded = native_drive_state == 0x60;
    if (loaded) wcscpy_s(media, 1024, native_drive_media);
    ReleaseSRWLockExclusive(&native_drive_lock);
    return loaded ? media : NULL;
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
