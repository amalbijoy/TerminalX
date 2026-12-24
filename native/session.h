static bool colored, interactive;
static char prompt_color[32] = "\033[0m";
static const char *reset_color(void) { return colored ? "\033[0m" : ""; }

static void clear_screen(void) {
    if (interactive) { fputs("\033[2J\033[H", stdout); fflush(stdout); }
}

static void set_color(char *args) {
    const int palette[] = {0,4,2,6,1,5,3,7};
    if (!*args) { strcpy(prompt_color, "\033[0m"); return; }
    if (strlen(args) != 2 || !isxdigit((unsigned char)args[0]) ||
        !isxdigit((unsigned char)args[1]) ||
        tolower((unsigned char)args[0]) == tolower((unsigned char)args[1])) {
        error_msg("Use two different hexadecimal digits, for example 0A.");
        return;
    }
    if (!colored) { puts("Prompt colors are disabled."); return; }
    int value = (int)strtol(args, NULL, 16);
    int bg = (value >= 128 ? 100 : 40) + palette[value / 16 % 8];
    int fg = (value % 16 >= 8 ? 90 : 30) + palette[value % 8];
    snprintf(prompt_color, sizeof(prompt_color), "\033[%d;%dm", bg, fg);
}

static void title(char *args) {
    if (!*args) { error_msg("Use a printable title."); return; }
    for (const unsigned char *p = (const unsigned char *)args; *p; p++) {
        if (iscntrl(*p) || (*p == 0xc2 && p[1] >= 0x80 && p[1] <= 0x9f)) {
            error_msg("Use a printable title.");
            return;
        }
    }
    if (interactive) { printf("\033]0;%s\007", args); fflush(stdout); }
    else puts("TITLE requires an interactive terminal.");
}

static void help(char *args) {
    if (*args) {
        const Command *c = lookup(args);
        if (!c) { printf("No help available for: %s\n", args); return; }
        puts(c->usage);
        puts(c->help);
        if (*c->aliases) printf("Aliases: %s\n", c->aliases);
        return;
    }
    puts("TerminalX commands\n");
    for (size_t i = 0; i < sizeof(commands) / sizeof(*commands); ++i)
        printf("  %-33s %s\n", commands[i].usage, commands[i].help);
    puts("\nUse HELP command for aliases. Put paths with spaces in double quotes.");
}

static void update_variable(const char *key, const char *value) {
#ifdef _WIN32
    if (_putenv_s(key, value)) error_msg("Invalid environment variable.");
#else
    if (*value ? setenv(key, value, 1) : unsetenv(key)) file_error(key);
#endif
}

static void set_variable(char *args) {
    if (!*args) {
        Strings all = {0};
#ifdef _WIN32
        char **env = _environ;
#elif defined(__APPLE__)
        char **env = *_NSGetEnviron();
#else
        extern char **environ;
        char **env = environ;
#endif
        for (; env && *env; env++) push(&all, *env);
        sort_strings(&all);
        for (size_t i = 0; i < all.n; i++) puts(all.v[i]);
        return;
    }
    char *value = strchr(args, '=');
    if (value) *value++ = 0;
    char *key = trim(args);
    if (!*key) { error_msg("Missing variable name."); return; }
    if (value) update_variable(key, trim(value));
    else if (getenv(key)) printf("%s=%s\n", key, getenv(key));
    else printf("Environment variable %s not defined.\n", key);
}

static void echo_text(char *args) {
    if (equal(args, "on") || equal(args, "off"))
        update_variable("ECHO", equal(args, "on") ? "ON" : "OFF");
    else if (*args) puts(args);
    else printf("ECHO is %s.\n", getenv("ECHO") ? getenv("ECHO") : "ON");
}

static void wait_seconds(char *args) {
    Strings parts = {0};
    if (!split_fields(args, &parts, false)) return;
    if (parts.n && equal(parts.v[parts.n-1], "/nobreak")) --parts.n;
    size_t i = (parts.n && equal(parts.v[0], "/t")) ? 1 : 0;
    unsigned long seconds;
    if (parts.n != i+1 || !decimal(parts.v[i], &seconds)) { usage(); return; }
    printf("Waiting for %lu seconds. Press Ctrl+C to stop.\n", seconds);
    fflush(stdout);
#ifdef _WIN32
    for (unsigned long s = 0; s < seconds && !interrupted; s++) Sleep(1000);
#else
    if (seconds) sleep((unsigned)seconds);
#endif
}

static void where_program(char *args) {
    char *name = one_path(args);
    if (!name) return;
#ifdef _WIN32
    const char *exts[] = {NULL, ".exe", ".com", ".cmd", ".bat"};
    for (size_t i = 0; i < sizeof(exts) / sizeof(*exts); i++) {
        DWORD size = SearchPathA(getenv("PATH"), name, exts[i], 0, NULL, NULL);
        if (!size) continue;
        char *match = alloc_items(size, 1);
        DWORD n = SearchPathA(getenv("PATH"), name, exts[i], size, match, NULL);
        if (n && n < size && !directory(match)) { puts(match); return; }
    }
#else
    const char *path = getenv("PATH");
    if (!path) path = "/bin:/usr/bin";
    if (strchr(name, '/')) {
        if (!access(name, X_OK) && !directory(name)) { puts(name); return; }
    } else if (*path) {
        while (true) {
            const char *end = strchr(path, ':');
            char *dir = slice(path, end ? (size_t)(end-path) : strlen(path));
            char *candidate = path_join(dir, name);
            if (!access(candidate, X_OK) && !directory(candidate)) { puts(candidate); return; }
            if (!end) break;
            path = end + 1;
        }
    }
#endif
    printf("Could not find executable: %s\n", name);
}

#ifdef _WIN32
/* Quote argv for the Windows CRT. CreateProcess receives the original input
 * unchanged for external programs, just as subprocess.run does on Windows. */
static char *windows_line(char **argv) {
    Buffer b = {0};
    for (; *argv; ++argv) {
        if (b.len) append(&b, ' ');
        append(&b, '"');
        const char *p = *argv;
        while (*p) {
            size_t slashes = 0;
            while (*p == '\\') { ++p; ++slashes; }
            if (!*p || *p == '"') slashes *= 2;
            for (size_t i = 0; i < slashes; i++) append(&b, '\\');
            if (*p == '"') append(&b, '\\');
            if (*p) append(&b, *p++);
        }
        append(&b, '"');
    }
    return b.data;
}

static void run_line(char *line) {
    STARTUPINFOA start = {0};
    PROCESS_INFORMATION process = {0};
    start.cb = (DWORD)sizeof(start);
    fflush(stdout);
    if (!CreateProcessA(NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &start, &process)) {
        printf("Command not found: %s\n", slice(line, strcspn(line, " \t")));
        return;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}
#endif

static void run_program(char **argv) {
#ifdef _WIN32
    run_line(windows_line(argv));
#else
    pid_t pid;
    fflush(stdout);
#ifdef __APPLE__
    char **env = *_NSGetEnviron();
#else
    extern char **environ;
    char **env = environ;
#endif
    int err = posix_spawnp(&pid, argv[0], NULL, NULL, argv, env);
    if (!err) {
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
    } else if (err == ENOENT) printf("Command not found: %s\n", argv[0]);
    else printf("Command failed: %s\n", strerror(err));
#endif
}

static void external(char *line) {
#ifdef _WIN32
    run_line(line);
#else
    Strings fields = {0};
    if (split_fields(line, &fields, true) && fields.n) run_program(fields.v);
#endif
}
