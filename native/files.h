/* Directory operations and conservative file changes. */
#ifdef _WIN32
#define SEP "\\"
#define SEPARATORS "/\\"
#define tx_getcwd(s, n) _getcwd((s), (int)(n))
#define chdir _chdir
#define mkdir_one(p) _mkdir(p)
#define rmdir _rmdir
#define unlink _unlink
#define tx_stat _stat64
typedef struct _stat64 FileInfo;
#else
#define SEP "/"
#define SEPARATORS "/"
#define tx_getcwd(s, n) getcwd((s), (n))
#define mkdir_one(p) mkdir(p, 0777)
#define tx_stat stat
typedef struct stat FileInfo;
#endif

static char *cwd(void) {
    size_t cap = 256;
    do {
        char *s = alloc_items(cap, 1);
        if (tx_getcwd(s, cap)) return s;
        cap *= 2;
    } while (errno == ERANGE && cap <= (size_t)INT_MAX);
    return NULL;
}

static bool separator(char c) { return c && strchr(SEPARATORS, c); }

static const char *base_name(const char *path) {
    const char *name = path;
    for (; *path; path++) if (separator(*path)) name = path + 1;
    return name;
}

static char *strip_trailing_seps(const char *path) {
    size_t n = strlen(path);
    size_t min_len = 1;
#ifdef _WIN32
    if (isalpha((unsigned char)path[0]) && path[1] == ':')
        min_len = separator(path[2]) ? 3 : 2;
#endif
    while (n > min_len && separator(path[n - 1])) n--;
    return slice(path, n);
}

static char *entry_path(const char *root) {
    /* A trailing slash or /. makes lstat follow the final directory link. */
    char *entry = strip_trailing_seps(root);
    size_t len = strlen(entry);
    while (len >= 2 && entry[len-1] == '.' && separator(entry[len-2])) {
        entry[--len] = '\0';
        while (len > 1 && separator(entry[len-1])) entry[--len] = '\0';
    }
    return entry;
}

static char *path_join(const char *dir, const char *name) {
    if (!*dir || separator(dir[strlen(dir)-1])) return join(dir, name);
    return join(join(dir, SEP), name);
}

static bool directory(const char *path) {
    FileInfo st;
    return !tx_stat(path, &st) && S_ISDIR(st.st_mode);
}

static bool link_path(const char *path) {
#ifdef _WIN32
    DWORD flags = GetFileAttributesA(path);
    return flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat st;
    return !lstat(path, &st) && S_ISLNK(st.st_mode);
#endif
}

static bool list_names(const char *dir, Strings *names) {
#ifdef _WIN32
    WIN32_FIND_DATAA data;
    HANDLE h = FindFirstFileA(path_join(dir, "*"), &data);
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND && directory(dir)) return true;
        errno = GetLastError() == ERROR_ACCESS_DENIED ? EACCES : ENOENT;
        return false;
    }
    do {
        const char *name = data.cFileName;
        if (strcmp(name, ".") && strcmp(name, "..")) push(names, duplicate(name));
    } while (FindNextFileA(h, &data));
    DWORD code = GetLastError();
    FindClose(h);
    if (code != ERROR_NO_MORE_FILES) { errno = EIO; return false; }
#else
    DIR *stream = opendir(dir);
    if (!stream) return false;
    struct dirent *item;
    errno = 0;
    while ((item = readdir(stream))) {
        const char *name = item->d_name;
        if (strcmp(name, ".") && strcmp(name, "..")) push(names, duplicate(name));
        errno = 0;
    }
    int code = errno;
    closedir(stream);
    if (code) { errno = code; return false; }
#endif
    sort_strings(names);
    return true;
}

static void list_dir(char *args, bool attributes) {
    char *dir = *args ? one_path(args) : cwd();
    if (!dir) return;
    Strings names = {0};
    if (attributes && *args) push(&names, dir);
    else if (!list_names(dir, &names)) { file_error(dir); return; }
    if (!attributes) printf(" Directory of %s\n\n", dir);
    size_t files = 0, dirs = 0;
    unsigned long long total = 0;
    for (size_t i = 0; i < names.n && !interrupted; ++i) {
        char *name = names.v[i], *path = attributes ? name : path_join(dir, name);
        FileInfo st;
        if (tx_stat(path, &st)) { file_error(path); continue; }
        bool folder = S_ISDIR(st.st_mode);
        if (attributes) {
            char flags[4] = {0};
            bool hidden = *base_name(entry_path(name)) == '.';
#ifdef _WIN32
            DWORD attr = GetFileAttributesA(path);
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_HIDDEN) != 0) hidden = true;
#endif
            if (folder) strcat(flags, "D");
            if (!(st.st_mode & S_IWUSR)) strcat(flags, "R");
            if (hidden) strcat(flags, "H");
            printf("%-10s %s\n", flags, name);
            continue;
        }
        char stamp[64] = "?";
        time_t modified = (time_t)st.st_mtime;
        struct tm *local = localtime(&modified);
        if (local) strftime(stamp, sizeof(stamp), "%m/%d/%Y  %I:%M %p", local);
        if (folder) {
            dirs++;
            printf("%s    <DIR>          %s\n", stamp, name);
        } else {
            unsigned long long size = st.st_size > 0 ? (unsigned long long)st.st_size : 0;
            files++;
            total += size;
            printf("%s        %12s %s\n", stamp, number(size), name);
        }
    }
    if (!attributes) {
        printf("%15zu File(s) %15s bytes\n%15zu Dir(s)\n", files, number(total), dirs);
    }
}

typedef struct Node {
    const char *path, *prefix;
    bool last, descend;
    struct Node *next;
} Node;

static void tree(char *args) {
    char *root = *args ? one_path(args) : cwd();
    if (!root) return;
    char *entry = entry_path(root);
    if (link_path(entry)) { puts(root); return; }
    if (!directory(root)) { error_msg(root); return; }
    Node start = {root, NULL, true, true, NULL}, *stack = &start;
    while (stack && !interrupted) {
        Node *n = stack;
        stack = n->next;
        const char *prefix = n->prefix;
        if (prefix) printf("%s%s%s\n", prefix, n->last ? "`-- " : "|-- ", base_name(n->path));
        else puts(root);
        if (!n->descend) continue;
        prefix = prefix ? join(prefix, n->last ? "    " : "|   ") : "";
        Strings names = {0}, folders = {0}, files = {0};
        if (!list_names(n->path, &names)) { file_error(n->path); continue; }
        for (size_t i = 0; i < names.n; i++) {
            char *path = path_join(n->path, names.v[i]);
            push(!link_path(path) && directory(path) ? &folders : &files, path);
        }
        for (size_t i = names.n; i > 0; --i) {
            bool folder = i <= folders.n;
            char *path = folder ? folders.v[i-1] : files.v[i-1-folders.n];
            Node *child = alloc_items(1, sizeof(*child));
            *child = (Node){path, prefix, i == names.n, folder, stack};
            stack = child;
        }
    }
}

static const char *home_dir(void) {
#ifdef _WIN32
    return getenv("USERPROFILE");
#else
    const char *home = getenv("HOME");
    if (home) return home;
    struct passwd *pw = getpwuid(getuid());
    return pw ? pw->pw_dir : NULL;
#endif
}

static void change_dir(char *args) {
    if (!*args) { char *p = cwd(); if (p) puts(p); else file_error("."); return; }
    char *path = one_path(skip_flag(args, 'd'));
    if (!path) return;
    if (*path == '~' && (!path[1] || separator(path[1]))) {
        const char *home = home_dir();
        if (home) path = join(home, path + 1);
    }
#ifdef _WIN32
    if (isalpha((unsigned char)*path) && path[1] == ':' && !path[2]) path = join(path, SEP);
#endif
    if (chdir(path)) file_error(path);
}

static void make_dirs(char *args) {
    char *path = one_path(args);
    if (!path) return;
    char *p = path;
#ifdef _WIN32
    if (p[1] == ':') {
        p += 2;
        if (separator(*p)) ++p;
    } else if (separator(p[0]) && separator(p[1])) {
        p += 2;
        p += strcspn(p, SEPARATORS);
        if (*p) ++p;
        p += strcspn(p, SEPARATORS);
    }
#endif
    for (; ; p++) {
        if (*p && !separator(*p)) continue;
        char c = *p;
        *p = 0;
        if (*path && !directory(path) && mkdir_one(path)) {
            int code = errno;
            if (!(code == EEXIST && directory(path))) {
                errno = code;
                file_error(path);
                return;
            }
        }
        *p = c;
        if (!c) break;
    }
    puts("Directory created successfully.");
}

static void touch_file(char *args) {
    char *path = one_path(args);
    if (!path) return;
    if (*path && (separator(path[strlen(path) - 1]) || !strcmp(base_name(path), ".")) &&
            !directory(path)) {
        error_msg("This path requires an existing directory.");
        return;
    }
    if (utime(path, NULL) == 0) return;
    if (errno != ENOENT) { file_error(path); return; }
    FILE *fp = fopen(path, "ab");
    if (!fp || fclose(fp)) file_error(path);
}

#ifdef _WIN32
static bool copy_identity(const char *path, BY_HANDLE_FILE_INFORMATION *info, char *resolved) {
    HANDLE file = CreateFileA(path, FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    bool ok = GetFileInformationByHandle(file, info) && !(info->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    if (ok && resolved) {
        DWORD size = GetFinalPathNameByHandleA(file, resolved, MAX_PATH, 0);
        ok = size > 0 && size < MAX_PATH;
    }
    CloseHandle(file);
    return ok;
}
#endif

/* Publish only after every write succeeds. Staging beside the target keeps
 * the final rename on one filesystem, even for a cross-volume move. */
static bool copy_file(const char *src, const char *dst, bool follow_destination) {
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION from, to;
    char target[MAX_PATH], parent[MAX_PATH], stage[MAX_PATH], *name = NULL;
    if (!copy_identity(src, &from, NULL)) {
        error_msg("Cannot read source file.");
        return false;
    }
    DWORD attr = GetFileAttributesA(dst);
    if (attr != INVALID_FILE_ATTRIBUTES) {
        bool link = (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        if (link && !follow_destination) {
            error_msg(join("Cannot move through a destination link: ", dst));
            return false;
        }
        if (!copy_identity(dst, &to, link ? target : NULL) ||
            (from.dwVolumeSerialNumber == to.dwVolumeSerialNumber &&
             from.nFileIndexHigh == to.nFileIndexHigh && from.nFileIndexLow == to.nFileIndexLow)) {
            error_msg("Destination must be a different regular file.");
            return false;
        }
        if (link) dst = target;
    } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        error_msg("Cannot access destination.");
        return false;
    }
    DWORD length = GetFullPathNameA(dst, MAX_PATH, parent, &name);
    if (!length || length >= MAX_PATH || !name || !*name) {
        error_msg("Invalid destination.");
        return false;
    }
    *name = '\0';
    if (!GetTempFileNameA(parent, "txc", 0, stage)) {
        error_msg("Cannot create temporary copy.");
        return false;
    }
    if (CopyFileA(src, stage, FALSE) && !interrupted &&
        MoveFileExA(stage, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    SetFileAttributesA(stage, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(stage);
    error_msg("Unable to finish copy.");
    return false;
#else
    int in = open(src, O_RDONLY | O_NONBLOCK);
    if (in < 0) { file_error(src); return false; }
    struct stat a, b;
    if (fstat(in, &a) || !S_ISREG(a.st_mode)) {
        error_msg("Expected a regular source file.");
        close(in);
        return false;
    }
    if (link_path(dst)) {
        if (!follow_destination) {
            error_msg(join("Cannot move through a destination link: ", dst));
            close(in);
            return false;
        }
        char *resolved = realpath(dst, NULL);
        if (!resolved) { file_error(dst); close(in); return false; }
        dst = duplicate(resolved);
        free(resolved);
    }
    if (!stat(dst, &b)) {
        if (!S_ISREG(b.st_mode) || (a.st_dev == b.st_dev && a.st_ino == b.st_ino)) {
            error_msg("Destination must be a different regular file.");
            close(in);
            return false;
        }
        if (access(dst, W_OK)) { file_error(dst); close(in); return false; }
    } else if (errno != ENOENT) {
        file_error(dst); close(in); return false;
    }
    char *stage = join(slice(dst, (size_t)(base_name(dst) - dst)), ".terminalx-XXXXXX");
    int out = mkstemp(stage);
    if (out < 0) { file_error(dst); close(in); return false; }
    bool ok = true;
    int saved_errno = 0;
    char buffer[65536];
    while (ok && !interrupted) {
        ssize_t n = read(in, buffer, sizeof(buffer));
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR && !interrupted) continue;
            saved_errno = errno;
            ok = false;
            break;
        }
        for (ssize_t pos = 0; pos < n;) {
            ssize_t written = write(out, buffer + pos, (size_t)(n-pos));
            if (written <= 0) {
                if (written < 0 && errno == EINTR && !interrupted) continue;
                saved_errno = written < 0 ? errno : EIO;
                ok = false;
                break;
            }
            pos += written;
        }
    }
    if (ok && !interrupted) {
#ifdef __APPLE__
        struct timespec stamps[] = {a.st_atimespec, a.st_mtimespec};
#else
        struct timespec stamps[] = {a.st_atim, a.st_mtim};
#endif
        ok = !fchmod(out, (mode_t)(a.st_mode & 0777)) && !futimens(out, stamps) && !fsync(out);
        if (!ok) saved_errno = errno;
    }
    if (close(out) && ok) { saved_errno = errno; ok = false; }
    close(in);
    if (ok && !interrupted && !rename(stage, dst)) return true;
    if (ok) saved_errno = interrupted ? EINTR : errno;
    unlink(stage);
    errno = saved_errno;
    file_error(dst);
    return false;
#endif
}

/* Compare directory entries without mistaking a symlink for its target. */
static bool same_move_entry(const char *src, const char *dst) {
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION a, b;
    return !link_path(src) && !link_path(dst) &&
           copy_identity(src, &a, NULL) && copy_identity(dst, &b, NULL) &&
           a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
           a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
#else
    struct stat a, b;
    return !lstat(src, &a) && !lstat(dst, &b) &&
           a.st_dev == b.st_dev && a.st_ino == b.st_ino;
#endif
}

static void transfer(CommandID id, char *args) {
    char *src, *dst;
    if (!pair(args, &src, &dst)) return;
    char *clean = strip_trailing_seps(src);
    if (id != TX_REN && strcmp(clean, src) && !directory(clean)) {
        error_msg("Source is not a directory.");
        return;
    }
    if (id == TX_MOVE && strcmp(clean, src) && link_path(clean)) {
        error_msg("Remove the trailing separator to move the link itself.");
        return;
    }
    bool into_dir = id != TX_REN && directory(dst);
    if (into_dir) {
        src = clean;
        dst = path_join(dst, base_name(src));
    } else if (id == TX_REN) {
        if (base_name(dst) == dst)
            dst = join(slice(src, (size_t)(base_name(clean) - clean)), dst);
        if (strcmp(clean, src) && !link_path(clean) && directory(clean))
            src = clean;
    }
    FileInfo st;
    bool no_replace = id == TX_REN || (id == TX_MOVE && into_dir);
    if ((no_replace && (!tx_stat(dst, &st) || link_path(dst))) ||
            (id == TX_MOVE && !into_dir && link_path(dst) && tx_stat(dst, &st))) {
        error_msg(join("Destination already exists: ", dst));
        return;
    }
    if (id == TX_COPY) {
        if (copy_file(src, dst, true)) puts("1 file copied.");
        return;
    }
    if (id == TX_MOVE && same_move_entry(src, dst)) {
        error_msg("Source and destination are the same file.");
        return;
    }
    if (rename(src, dst)) {
        int code = errno;
        if (code != EXDEV || id != TX_MOVE || directory(src) || link_path(src)) {
            errno = code;
            file_error(src);
            return;
        }
        if (!copy_file(src, dst, false)) return;
        if (unlink(src)) { file_error(src); return; }
    }
    puts(id == TX_MOVE ? "Move completed." : "Rename completed.");
}

#ifdef _WIN32
/* FindFirstFile also matches short DOS names. Match long names only. */
static bool matches(const char *p, const char *s) {
    const char *star = NULL, *restart = NULL;
    if (*s == '.' && *p != '.') return false;
    while (*s) {
        if (*p == '*') { star = ++p; restart = s; }
        else if (*p == '?' || tolower((unsigned char)*p) == tolower((unsigned char)*s)) {
            ++p; ++s;
        } else if (star) { p = star; s = ++restart; }
        else return false;
    }
    while (*p == '*') p++;
    return !*p;
}
#endif

static void remove_paths(char *args, bool folder) {
    Strings words = {0};
    if (!split_fields(args, &words, false)) return;
    for (size_t i = 0; i < words.n; i++) {
        char *word = words.v[i];
        if (equal(word, "/s") || equal(word, "/q") ||
            (!folder && (equal(word, "/p") || equal(word, "/f")))) {
            error_msg(folder ? "Only empty directories can be removed. /S and /Q are unsupported."
                             : "Deletion switches are unsupported.");
            return;
        }
    }
    char *path = one_path(args);
    if (!path) return;
    if (folder) {
        if (rmdir(path)) file_error(path);
        else puts("Directory removed successfully.");
        return;
    }
    Strings targets = {0};
    if (!strchr(args, '"') && strpbrk(path, "*?")) {
#ifdef _WIN32
        const char *pattern = base_name(path);
        char *dir = slice(path, (size_t)(pattern - path));
        Strings entries = {0};
        if (!list_names(*dir ? dir : ".", &entries)) { file_error(dir); return; }
        for (size_t i = 0; i < entries.n; ++i) {
            if (matches(pattern, entries.v[i])) push(&targets, join(dir, entries.v[i]));
        }
#else
        glob_t results = {0};
        int status = glob(path, GLOB_NOESCAPE | GLOB_ERR, NULL, &results);
        if (!status) {
            for (size_t i = 0; i < results.gl_pathc; i++)
                push(&targets, duplicate(results.gl_pathv[i]));
        }
        globfree(&results);
        if (status && status != GLOB_NOMATCH) { error_msg("Cannot enumerate targets."); return; }
#endif
        if (!targets.n) { error_msg(join("No matches for ", path)); return; }
    } else push(&targets, path);
    for (size_t i = 0; i < targets.n; i++) {
        if (directory(targets.v[i]) && !link_path(targets.v[i])) {
            error_msg(join("Cannot delete a directory: ", targets.v[i]));
            return;
        }
    }
    for (size_t i = 0; i < targets.n; i++) {
        if (interrupted) return;
        if (unlink(targets.v[i])) { file_error(targets.v[i]); return; }
    }
    printf("%zu file(s) deleted.\n", targets.n);
}
