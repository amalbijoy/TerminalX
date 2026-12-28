/* Lines retain their length so TYPE, HEAD, TAIL and FC preserve NUL bytes. */
static bool valid_utf8(const Buffer *line) {
    for (size_t i = 0; i < line->len; ) {
        unsigned char c = (unsigned char)line->data[i++];
        if (c < 0x80) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        int extra = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (line->len - i < (size_t)extra) return false;
        unsigned char next = (unsigned char)line->data[i];
        if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
            (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90)) return false;
        while (extra--) if ((line->data[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}

static FILE *open_text(char *path) {
    if (directory(path)) { errno = EISDIR; file_error(path); return NULL; }
    FILE *fp = fopen(path, "rb");
    if (!fp) file_error(path);
    return fp;
}

static void write_line(const Buffer *b, bool ensure_newline) {
    if (b->len) fwrite(b->data, 1, b->len, stdout);
    if (ensure_newline && (!b->len || b->data[b->len-1] != '\n')) putchar('\n');
}

static bool contains_folded(const Buffer *line, const char *needle) {
    size_t n = strlen(needle);
    for (size_t i = 0; i + n <= line->len; i++)
        if (!strncasecmp(line->data + i, needle, n)) return true;
    return false;
}

static void text_file(CommandID id, char *args) {
    char *needle = NULL, *path;
    if (id == TX_FINDSTR) {
        if (!pair(skip_flag(args, 'i'), &needle, &path)) return;
    } else {
        path = one_path(args);
        if (!path) return;
    }
    FILE *fp = open_text(path);
    if (!fp) return;
    Buffer lines[10] = {{0}}, answer = {0};
    Strings sorted = {0};
    bool matched = false, ok = true;
    size_t count = 0;
    while (id != TX_HEAD || count < 10) {
        Buffer *line = &lines[id == TX_TAIL ? count % 10 : 0];
        size_t old = line->len;
        if (!read_line(fp, line)) { line->len = old; break; }
        if (!valid_utf8(line)) { error_msg("Invalid UTF-8 text."); ok = false; break; }
        if (id == TX_MORE && count && count % 20 == 0 &&
                isatty(fileno(stdin)) && !ask("-- More --", &answer)) break;
        count++;
        if (id == TX_TAIL) continue;
        if (id == TX_SORT) {
            if (memchr(line->data, 0, line->len)) {
                error_msg("Cannot sort lines with embedded NUL bytes.");
                ok = false;
                break;
            }
            size_t n = line->len - (size_t)(line->data[line->len - 1] == '\n');
            push(&sorted, slice(line->data, n));
        } else if (id == TX_FINDSTR) {
            if (contains_folded(line, needle)) {
                matched = true;
                printf("%s:%zu:", path, count);
                write_line(line, true);
            }
        } else write_line(line, false);
    }
    if (ferror(fp)) { file_error(path); ok = false; }
    fclose(fp);
    if (!ok || interrupted) return;
    if (id == TX_FINDSTR && !matched) puts("FINDSTR: No matches found.");
    if (id == TX_TAIL) {
        for (size_t i = count > 10 ? count - 10 : 0; i < count; i++)
            write_line(&lines[i%10], false);
    }
    if (id == TX_SORT) {
        sort_strings(&sorted);
        for (size_t i = 0; i < sorted.n; i++) puts(sorted.v[i]);
    }
}

static void compare_text(char *args) {
    char *paths[2];
    if (!pair(args, &paths[0], &paths[1])) return;
    FILE *a = open_text(paths[0]);
    if (!a) return;
    FILE *b = open_text(paths[1]);
    if (!b) { fclose(a); return; }
    bool different = false;
    Buffer line[2] = {{0}};
    for (size_t i = 1; !interrupted; ++i) {
        bool left = read_line(a, &line[0]);
        bool right = read_line(b, &line[1]);
        if (ferror(a) || ferror(b)) {
            file_error(ferror(a) ? paths[0] : paths[1]);
            break;
        }
        if (!left && !right) {
            if (!different && !interrupted) puts("FC: no differences encountered.");
            break;
        }
        if (!valid_utf8(&line[0]) || !valid_utf8(&line[1])) {
            error_msg("Invalid UTF-8 text.");
            break;
        }
        if (line[0].len == line[1].len && !memcmp(line[0].data, line[1].data, line[0].len)) continue;
        different = true;
        for (int j = 0; j < 2; j++) {
            printf("***** %s\n%5zu: ", paths[j], i);
            if (line[j].len) write_line(&line[j], true);
            else puts("[end of file]");
        }
    }
    fclose(b);
    fclose(a);
}
