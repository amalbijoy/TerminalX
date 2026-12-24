/* Common utilities. All temporary strings belong to the current command.
 * Stream large inputs with reusable buffers rather than keeping file contents. */
typedef struct Block {
    struct Block *next;
    max_align_t alignment;
} Block;
static Block *blocks;

static void *alloc_items(size_t count, size_t size) {
    if (count > (SIZE_MAX - sizeof(Block)) / size) {
        fputs("Input too large.\n", stderr);
        exit(EXIT_FAILURE);
    }
    Block *b = calloc(1, sizeof(*b) + count * size);
    if (!b) {
        fputs("Out of memory.\n", stderr);
        exit(EXIT_FAILURE);
    }
    b->next = blocks;
    blocks = b;
    return b + 1;
}

static void release_command(void) {
    while (blocks) {
        Block *next = blocks->next;
        free(blocks);
        blocks = next;
    }
}

static char *slice(const char *s, size_t n) {
    char *copy = alloc_items(n + 1, 1);
    memcpy(copy, s, n);
    return copy;
}

static char *duplicate(const char *s) { return slice(s, strlen(s)); }

static char *join(const char *left, const char *right) {
    size_t n = strlen(left), m = strlen(right);
    char *s = alloc_items(n + m + 1, 1);
    memcpy(s, left, n);
    memcpy(s + n, right, m);
    return s;
}

typedef struct {
    char *data;
    size_t len, cap;
} Buffer;

static void append(Buffer *b, int c) {
    if (b->len + 1 >= b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 128;
        char *s = alloc_items(cap, 1);
        if (b->len) memcpy(s, b->data, b->len);
        b->data = s;
        b->cap = cap;
    }
    b->data[b->len++] = (char)c;
    b->data[b->len] = 0;
}

static volatile sig_atomic_t interrupted;
static void on_interrupt(int sig) {
    (void)sig;
    interrupted = 1;
}

/* Keep the newline and byte length, including embedded NULs in text files. */
static bool read_line(FILE *in, Buffer *b) {
    b->len = 0;
    int c;
    while (!interrupted && (c = fgetc(in)) != EOF) {
        if (c == '\r') {
            int next = fgetc(in);
            if (next != '\n' && next != EOF) ungetc(next, in);
            c = '\n';
        }
        append(b, c);
        if (c == '\n') break;
    }
    return b->len && !interrupted;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    return s;
}

static char *ask(const char *prompt, Buffer *b) {
    fputs(prompt, stdout);
    fflush(stdout);
    if (!read_line(stdin, b)) return NULL;
    if (memchr(b->data, 0, b->len)) {
        puts("Invalid input: embedded NUL.");
        b->data[0] = 0;
    }
    return trim(b->data);
}

typedef struct {
    char **v;
    size_t n, cap;
} Strings;

static void push(Strings *a, char *s) {
    if (a->n + 1 >= a->cap) {
        size_t cap = a->cap ? a->cap * 2 : 8;
        char **v = alloc_items(cap, sizeof(*v));
        if (a->n) memcpy(v, a->v, a->n * sizeof(*v));
        a->v = v;
        a->cap = cap;
    }
    a->v[a->n++] = s;
    a->v[a->n] = NULL;
}

static int compare_strings(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void sort_strings(Strings *a) {
    if (a->n > 1) qsort(a->v, a->n, sizeof(*a->v), compare_strings);
}

static bool equal(const char *a, const char *b) { return strcasecmp(a, b) == 0; }

static const Command *lookup(const char *name) {
    for (size_t i = 0; i < sizeof(commands) / sizeof(*commands); ++i) {
        if (equal(name, commands[i].name)) return &commands[i];
        const char *a = commands[i].aliases;
        while (*a) {
            size_t n = strcspn(a, ",");
            if (strlen(name) == n && !strncasecmp(a, name, n)) return &commands[i];
            a += n;
            if (*a) a += 2;
        }
    }
    return NULL;
}

static const Command *current;
static void error_msg(const char *message) {
    const char *usage = current->usage;
    printf("%.*s: %s\n", (int)strcspn(usage, " "), usage, message);
}

static void usage(void) { error_msg(current->usage); }
static void file_error(const char *path) {
    int code = errno;
    const char *msg = strerror(code);
    error_msg(join(join(msg, ": "), path));
}

static bool decimal(const char *s, unsigned long *out) {
    if (!*s || strspn(s, "0123456789") != strlen(s)) return false;
    errno = 0;
    *out = strtoul(s, NULL, 10);
    return !errno && *out <= INT_MAX;
}

/* Built-ins preserve Windows backslashes. Only external POSIX commands use
 * shell-style quoting, with no shell expansion or evaluation. */
static bool split_fields(const char *s, Strings *fields, bool external) {
    char *out = alloc_items(strlen(s) + 1, 1);
    while (*s) {
        while (isspace((unsigned char)*s)) ++s;
        if (!*s) break;
        char *start = out;
        int quote = 0;
        while (*s) {
            int c = (unsigned char)*s++;
            if (c == quote) {
                quote = 0;
            } else if (!quote && (c == '"' || (external && c == '\''))) {
                quote = c;
            } else if (!quote && isspace(c)) {
                break;
            } else if (external && c == '\\' && quote != '\'') {
                if (!*s) {
                    puts("Invalid command syntax: No escaped character");
                    return false;
                }
                if (quote && *s != '"' && *s != '\\') *out++ = '\\';
                *out++ = *s++;
            } else {
                *out++ = (char)c;
            }
        }
        if (quote) {
            if (external) puts("Invalid command syntax: No closing quotation");
            else error_msg("No closing quotation");
            return false;
        }
        *out++ = 0;
        push(fields, start);
    }
    return true;
}

static char *one_path(char *args) {
    if (strchr(args, '"')) {
        Strings fields = {0};
        if (!split_fields(args, &fields, false)) return NULL;
        if (fields.n != 1) {
            error_msg("Expected one path. Put paths with spaces in double quotes.");
            return NULL;
        }
        args = fields.v[0];
    }
    if (*args) return args;
    error_msg("A path is required.");
    return NULL;
}

static bool pair(char *args, char **first, char **second) {
    Strings fields = {0};
    if (!split_fields(args, &fields, false)) return false;
    if (fields.n != 2 || !*fields.v[0] || !*fields.v[1]) {
        error_msg("Expected two arguments. Put paths with spaces in double quotes.");
        return false;
    }
    *first = fields.v[0];
    *second = fields.v[1];
    return true;
}

static char *skip_flag(char *args, char flag) {
    if (args[0] == '/' && tolower((unsigned char)args[1]) == flag &&
        (args[2] == ' ' || args[2] == '\t')) return trim(args + 2);
    return args;
}

static char *number(unsigned long long value) {
    char *s = (char *)alloc_items(32, 1) + 31;
    unsigned i = 0;
    do {
        if (i && i % 3 == 0) *--s = ',';
        *--s = (char)('0' + (value % 10));
        value /= 10;
        i++;
    } while (value);
    return s;
}
