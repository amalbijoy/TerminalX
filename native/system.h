static const char *user_name(void) {
    const char *keys[] = {"LOGNAME", "USER", "LNAME", "USERNAME"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
        const char *s = getenv(keys[i]);
        if (s && *s) return s;
    }
#ifdef _WIN32
    char *user = alloc_items(512, 1);
    DWORD len = 512;
    if (GetUserNameA(user, &len)) return user;
#else
    struct passwd *pw = getpwuid(getuid());
    if (pw) return pw->pw_name;
#endif
    return "Unknown";
}

static void whoami(void) {
    const char *domain = getenv("USERDOMAIN");
    if (domain && *domain) printf("%s\\", domain);
    puts(user_name());
}

static void date_time(bool date) {
    struct timespec t = {0};
#ifdef _WIN32
    SYSTEMTIME now;
    GetLocalTime(&now);
    t.tv_nsec = (long)now.wMilliseconds * 1000000;
    struct tm win_local = {0};
    win_local.tm_sec = now.wSecond;
    win_local.tm_min = now.wMinute;
    win_local.tm_hour = now.wHour;
    win_local.tm_mday = now.wDay;
    win_local.tm_mon = now.wMonth - 1;
    win_local.tm_year = now.wYear - 1900;
    win_local.tm_wday = now.wDayOfWeek;
    struct tm *local = &win_local;
#else
    if (clock_gettime(CLOCK_REALTIME, &t)) { error_msg(strerror(errno)); return; }
    struct tm *local = localtime(&t.tv_sec);
    if (!local) { error_msg("Unable to read local time."); return; }
#endif
    char text[80];
    if (date) {
        strftime(text, sizeof(text), "%a %m/%d/%Y", local);
        printf("The current date is: %s\n", text);
    } else {
        strftime(text, sizeof(text), "%I:%M:%S", local);
        printf("The current time is: %s.%02ld %s\n", text, t.tv_nsec / 10000000L,
               local->tm_hour < 12 ? "AM" : "PM");
    }
}

static void system_info(bool full) {
    const char *platform_name = "Unknown", *release = "", *version = "Unknown", *arch = "Unknown";
    double total = 0, available = 0;
#ifdef _WIN32
    platform_name = "Windows";
    OSVERSIONINFOEXW info = {0};
    info.dwOSVersionInfoSize = (DWORD)sizeof(info);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    typedef LONG (WINAPI *VersionFunc)(OSVERSIONINFOEXW *);
    union { FARPROC address; VersionFunc call; } query;
    query.address = ntdll ? GetProcAddress(ntdll, "RtlGetVersion") : NULL;
    if (query.call && !query.call(&info)) {
        char *buf = alloc_items(64, 1);
        snprintf(buf, 64, "%lu.%lu.%lu", info.dwMajorVersion, info.dwMinorVersion, info.dwBuildNumber);
        version = buf;
        release = info.dwMajorVersion == 10 ? (info.dwBuildNumber >= 22000 ? "11" : "10") : buf;
    }
    arch = getenv("PROCESSOR_ARCHITECTURE") ? getenv("PROCESSOR_ARCHITECTURE") : arch;
    MEMORYSTATUSEX mem = {0};
    mem.dwLength = (DWORD)sizeof(mem);
    if (full && GlobalMemoryStatusEx(&mem)) {
        total = (double)mem.ullTotalPhys;
        available = (double)mem.ullAvailPhys;
    }
#else
    struct utsname u;
    if (!uname(&u)) {
        platform_name = u.sysname;
        release = u.release;
        version = u.version;
        arch = u.machine;
    }
    if (full) {
        long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGESIZE);
        if (pages > 0 && page > 0) total = (double)pages * (double)page;
#ifdef __APPLE__
        mach_msg_type_number_t count = HOST_VM_INFO_COUNT;
        vm_statistics_data_t vm;
        mach_port_t host = mach_host_self();
        if (page > 0 && host_statistics(host, HOST_VM_INFO, (host_info_t)&vm, &count) == KERN_SUCCESS)
            available = ((double)vm.free_count + (double)vm.inactive_count) * (double)page;
        mach_port_deallocate(mach_task_self(), host);
#else
        FILE *mem = fopen("/proc/meminfo", "r");
        if (mem) {
            char line[200];
            unsigned long long kb;
            while (fgets(line, sizeof(line), mem)) {
                if (sscanf(line, "MemAvailable: %llu", &kb) == 1) {
                    available = (double)kb * 1024.0;
                    break;
                }
            }
            fclose(mem);
        }
#endif
    }
#endif
    if (!full) {
        puts("TerminalX [Version " TX_VERSION "]");
        printf("Based on: %s %s\n", platform_name, release);
        return;
    }
    printf("Host name: %s\nOperating system: %s %s\n", host_name(), platform_name, release);
    printf("OS version: %s\nArchitecture: %s\nProcessor: %s\n", version, arch, arch);
    printf("Runtime: native C\nCurrent user: %s\n", user_name());
    if (total) printf("Total physical memory: %.1f GiB\n", total / 1073741824.0);
    if (available) printf("Available physical memory: %.1f GiB\n", available / 1073741824.0);
}

static void disk_usage(void) {
    puts("Read-only mode. LIST VOLUME shows the current filesystem. Use EXIT to return.");
    Buffer input = {0};
    while (!interrupted) {
        char *choice = ask("DISKPART> ", &input);
        if (!choice) { putchar('\n'); return; }
        if (equal(choice, "exit")) return;
        if (!equal(choice, "list volume") && !equal(choice, "list disk")) {
            puts("Available commands: LIST VOLUME, LIST DISK, EXIT");
            continue;
        }
        char *dir = cwd();
        if (!dir) { file_error("."); return; }
#ifdef _WIN32
        ULARGE_INTEGER total, available;
        if (!GetDiskFreeSpaceExA(dir, &available, &total, NULL)) {
            error_msg("Volume information unavailable.");
            return;
        }
        char *size = number(total.QuadPart), *space = number(available.QuadPart);
#else
        struct statvfs info;
        if (statvfs(dir, &info)) { file_error(dir); return; }
        char *size = number((unsigned long long)info.f_blocks * info.f_frsize);
        char *space = number((unsigned long long)info.f_bavail * info.f_frsize);
#endif
        printf("%s: %s bytes total, %s bytes free\n", dir, size, space);
    }
}

static void terminate_pid(unsigned long pid, bool force) {
    if (!pid || pid > INT_MAX) { error_msg("Expected a positive process ID."); return; }
#ifdef _WIN32
    (void)force;
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, (DWORD)pid);
    bool ok = h && TerminateProcess(h, 1);
    if (h) CloseHandle(h);
    if (!ok) { error_msg("Unable to terminate the requested process."); return; }
#else
    if (kill((pid_t)pid, force ? SIGKILL : SIGTERM)) { error_msg(strerror(errno)); return; }
#endif
    printf("Sent a termination request to PID %lu.\n", pid);
}

typedef struct {
    const char *filter;
    bool force, found;
} ProcessQuery;

static void process_entry(ProcessQuery *query, unsigned long pid, const char *name, long long rss) {
    if (query->filter) {
        if (pid && equal(name, query->filter)) {
            query->found = true;
            terminate_pid(pid, query->force);
        }
        return;
    }
    char memory[40] = "Unknown";
    if (rss >= 0) snprintf(memory, sizeof(memory), "%lld MiB", rss / 1048576);
    printf("%-25s %-8lu %15s\n", *name ? name : "Unknown", pid, memory);
}

static void list_processes(ProcessQuery *query) {
    if (!query->filter) printf("%-25s %-8s %15s\n", "Image Name", "PID", "Memory Usage");
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) { error_msg("Cannot list processes."); return; }
    PROCESSENTRY32 entry = {0};
    entry.dwSize = (DWORD)sizeof(entry);
    if (Process32First(snap, &entry)) {
        do {
            long long rss = -1;
            if (!query->filter) {
                HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, entry.th32ProcessID);
                if (h) {
                    PROCESS_MEMORY_COUNTERS mem;
                    if (GetProcessMemoryInfo(h, &mem, (DWORD)sizeof(mem))) rss = (long long)mem.WorkingSetSize;
                    CloseHandle(h);
                }
            }
            process_entry(query, entry.th32ProcessID, entry.szExeFile, rss);
        } while (!interrupted && Process32Next(snap, &entry));
    }
    CloseHandle(snap);
#elif defined(__APPLE__)
    int count = proc_listallpids(NULL, 0);
    if (count <= 0) { error_msg("Cannot list processes."); return; }
    size_t cap = (size_t)count + 64;
    pid_t *pids = alloc_items(cap, sizeof(pid_t));
    count = proc_listallpids(pids, (int)(cap * sizeof(pid_t)));
    for (int i = 0; i < count && !interrupted; ++i) {
        char name[1024] = {0};
        if (proc_name(pids[i], name, (uint32_t)sizeof(name)) <= 0) continue;
        struct proc_taskinfo info;
        long long rss = -1;
        if (proc_pidinfo(pids[i], PROC_PIDTASKINFO, 0, &info, (int)sizeof(info)) == (int)sizeof(info))
            rss = (long long)info.pti_resident_size;
        process_entry(query, (unsigned long)pids[i], name, rss);
    }
#else
    DIR *proc = opendir("/proc");
    if (!proc) { file_error("/proc"); return; }
    struct dirent *item;
    while (!interrupted && (item = readdir(proc))) {
        unsigned long pid;
        if (!decimal(item->d_name, &pid) || !pid) continue;
        char path[80], name[256];
        snprintf(path, sizeof(path), "/proc/%lu/comm", pid);
        FILE *fp = fopen(path, "r");
        if (!fp) continue;
        bool read_ok = fgets(name, sizeof(name), fp) != NULL;
        fclose(fp);
        if (!read_ok) continue;
        name[strcspn(name, "\n")] = 0;
        long long rss = -1;
        if (!query->filter) {
            snprintf(path, sizeof(path), "/proc/%lu/statm", pid);
            fp = fopen(path, "r");
            if (fp) {
                long long pages;
                long page_size = sysconf(_SC_PAGESIZE);
                if (fscanf(fp, "%*s %lld", &pages) == 1 && pages >= 0 && page_size > 0)
                    rss = pages * page_size;
                fclose(fp);
            }
        }
        process_entry(query, pid, name, rss);
    }
    closedir(proc);
#endif
    if (query->filter && !query->found) printf("No process named %s was found.\n", query->filter);
}

static void taskkill(char *args) {
    Strings fields = {0};
    if (!split_fields(args, &fields, false)) return;
    char **v = fields.v;
    unsigned long pid;
    if (fields.n == 1) {
        if (equal(v[0], "/?")) puts(current->usage);
        else if (decimal(v[0], &pid)) terminate_pid(pid, false);
        else usage();
        return;
    }
    bool force = fields.n == 3;
    if (force && equal(v[0], "/f")) ++v;
    else if (force && !equal(v[2], "/f")) { usage(); return; }
    if ((!force && fields.n != 2) || !*v[1]) { usage(); return; }
    if (equal(v[0], "/pid")) {
        if (!decimal(v[1], &pid)) { error_msg("Expected a positive process ID."); return; }
        terminate_pid(pid, force);
    } else if (equal(v[0], "/im")) {
        ProcessQuery query = {v[1], force, false};
        list_processes(&query);
    } else usage();
}
