/* Files uses live VibeFS node IDs. Sorting and filtering never reorder the disk. */
#include "net/picture.h"
enum FileAction { FILES_BROWSE, FILES_NEW_FILE, FILES_NEW_DIR, FILES_RENAME, FILES_FIND, FILES_PROPS };
static enum FileAction files_action;
static char files_field[FS_NAME_MAX + 1], files_filter[FS_NAME_MAX + 1];
static const char *files_status;
static int files_field_selected, files_target = -1;
static u32 files_target_identity;
static int files_by_size, files_reverse;
static int files_clip_node = -1, files_clip_move;
static u32 files_clip_identity;
static int files_last_click = -1;
static u32 files_click_time;
static int files_picture = -1, picture_w, picture_h, picture_stride, picture_top, picture_bytes;
static u32 picture_offset;
static u32 picture_lines[MAX_SCREEN_H], picture_palette;
static u8 picture_row[MAX_SCREEN_W];
static int picture_zoom;
static u8 picture_data[FS_FILE_MAX];
static struct picture files_pixels;
static char picture_path[192];
static int files_props_node = -1;
static u32 files_props_identity, files_props_crc, files_props_size;
static u32 files_props_lines, files_props_words;
static int files_props_crc_ok, files_props_is_text;
static int files_props_children, files_props_files, files_props_dirs;
static const char *files_props_type;
static int files_preview = -1;
static u32 files_preview_size;
static int files_preview_hex, files_preview_scroll, files_preview_lines;
static char files_dup_msg[48];
static int sound_file_open(int node);

static void files_closed(void)
{
    picture_release(&files_pixels);
    files_action = FILES_BROWSE;
    files_picture = files_preview = files_props_node = files_last_click = -1;
    files_preview_size = 0;
    files_preview_hex = files_preview_scroll = files_preview_lines = 0;
    files_status = NULL;
}

static int file_contains(const char *name, const char *needle)
{
    if (!*needle) return 1;
    for (; *name; name++) {
        int n = 0;
        while (needle[n] && name[n] && upper_char(needle[n]) == upper_char(name[n])) n++;
        if (!needle[n]) return 1;
    }
    return 0;
}

static int file_order(int a, int b)
{
    if (fs_dir[a].type != fs_dir[b].type) return fs_is_dir(a) ? -1 : 1;
    int difference = files_by_size ? (int)fs_dir[a].size - (int)fs_dir[b].size : 0;
    if (!difference) {
        const char *x = fs_dir[a].name, *y = fs_dir[b].name;
        while (*x && upper_char(*x) == upper_char(*y)) { x++; y++; }
        difference = upper_char(*x) - upper_char(*y);
    }
    return files_reverse ? -difference : difference;
}

static int files_list(int list[FS_MAX_NODES])
{
    int count = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used || fs_dir[i].parent != files_dir || !file_contains(fs_dir[i].name, files_filter)) continue;
        int p = count++;
        while (p && file_order(i, list[p - 1]) < 0) { list[p] = list[p - 1]; p--; }
        list[p] = i;
    }
    if (files_selection >= count) files_selection = count - 1;
    if (files_selection < 0) files_selection = 0;
    return count;
}

static int selected_file(void)
{
    int list[FS_MAX_NODES];
    return files_list(list) ? list[files_selection] : -1;
}

static void files_select(int node)
{
    int list[FS_MAX_NODES], count = files_list(list);
    for (int i = 0; i < count; i++) if (list[i] == node) files_selection = i;
}

static void files_show_folder(int dir, int select_node)
{
    if (!fs_is_dir(dir)) return;
    picture_release(&files_pixels);
    files_dir = dir;
    files_selection = files_scroll = 0;
    files_action = FILES_BROWSE;
    files_picture = files_preview = files_props_node = files_last_click = -1;
    files_preview_size = 0;
    files_preview_hex = files_preview_scroll = files_preview_lines = 0;
    files_filter[0] = 0;
    files_status = NULL;
    files_select(select_node);
}

static u32 file_identity(int node)
{
    u32 hash = 2166136261u;
    while (node > FS_ROOT && node < FS_MAX_NODES) {
        for (const char *s = fs_dir[node].name; *s; s++) hash = (hash ^ (u8)*s) * 16777619u;
        hash = (hash ^ (u8)'/') * 16777619u;
        node = fs_dir[node].parent;
    }
    return hash;
}

static int special_folder(const char *path)
{
    int dir = fs_resolve(path);
    if (dir < 0 && fs_mkdir_path(path)) dir = fs_resolve(path);
    return fs_is_dir(dir) ? dir : -1;
}

static void files_move_entry(int node, int parent, const char *name, int trashing, int restoring)
{
    if (node <= FS_ROOT || !fs_dir[node].used || !fs_is_dir(parent)) return;
    int conflict = fs_find_child(parent, name);
    if (conflict >= 0 && conflict != node) { files_status = "Name in use. Rename the item and retry."; return; }
    if (fs_is_dir(node) && fs_is_descendant(parent, node)) {
        files_status = "Choose a folder outside the item being moved."; return;
    }
    int moved_editor = fs_is_file(editor_node) && fs_resolve(editor_path) == editor_node &&
                       fs_is_descendant(editor_node, node);
    struct FsEntry old = fs_dir[node];
    if (trashing) {
        fs_dir[node].reserved[0] = 'T';
        fs_dir[node].reserved[1] = (u8)old.parent;
        u32 identity = file_identity(old.parent);
        k_memcpy(fs_dir[node].reserved + 2, &identity, sizeof(identity));
    } else if (restoring || (old.parent != parent && old.reserved[0] == 'T')) {
        fs_dir[node].reserved[0] = 0;
    }
    fs_dir[node].parent = parent;
    str_copy(fs_dir[node].name, name, sizeof(fs_dir[node].name));
    if (!fs_commit_entry(node, old)) { files_status = "Disk write failed. Item was kept."; return; }
    if (moved_editor) fs_path_for_node(editor_node, editor_path, sizeof(editor_path));
    files_status = trashing ? "Moved to Trash. Alt+T opens Trash." : restoring ? "Item restored." : "Item updated.";
    files_action = FILES_BROWSE;
    files_select(node);
}

static void files_trash(void)
{
    int node = selected_file();
    if (node < 0) return;
    int trash = special_folder("/Trash");
    if (trash < 0) { files_status = "Cannot create Trash. Check free file slots."; return; }
    if (node == trash) { files_status = "Trash holds recoverable items."; return; }
    if (files_dir == trash) {
        int parent = fs_dir[node].reserved[1];
        u32 identity;
        k_memcpy(&identity, fs_dir[node].reserved + 2, sizeof(identity));
        if (fs_dir[node].reserved[0] != 'T' || !fs_is_dir(parent) || identity != file_identity(parent)) {
            files_status = "Original folder unavailable. Cut and paste into a folder."; return;
        }
        files_move_entry(node, parent, fs_dir[node].name, 0, 1);
    } else files_move_entry(node, trash, fs_dir[node].name, 1, 0);
}

static void files_paste(void)
{
    int node = files_clip_node;
    if (node < 0 || !fs_dir[node].used || files_clip_identity != file_identity(node)) {
        files_status = "Copy or cut an item first."; return;
    }
    if (fs_find_child(files_dir, fs_dir[node].name) >= 0) { files_status = "Name in use. Choose a different folder."; return; }
    if (!files_clip_move && files_dir == fs_resolve("/Trash")) {
        files_status = "Use Move to Trash in the original folder."; return;
    }
    if (files_clip_move) {
        files_move_entry(node, files_dir, fs_dir[node].name, files_dir == fs_resolve("/Trash"), 0);
        if (fs_dir[node].parent == files_dir) files_clip_node = -1;
        return;
    }
    u32 size;
    if (!fs_is_file(node) || !fs_read_node(node, file_buf, FS_FILE_MAX, &size)) {
        files_status = "Could not read source."; return;
    }
    int slot = fs_create_node(files_dir, fs_dir[node].name, FS_TYPE_FILE);
    if (slot < 0) { files_status = "No free file slot."; return; }
    if (!fs_write_node(slot, file_buf, size)) {
        fs_dir[slot] = (struct FsEntry){0};
        files_status = "Copy failed. Source was kept."; return;
    }
    files_select(slot);
    files_status = "File copied.";
}

static void files_duplicate(void)
{
    int node = selected_file();
    if (!fs_is_file(node)) {
        files_status = "Select a file to duplicate.";
        return;
    }
    const char *src = fs_dir[node].name;
    int src_len = k_strlen(src);
    char candidate[FS_NAME_MAX + 1];
    int found = 0;
    for (int attempt = 1; attempt <= FS_MAX_NODES; attempt++) {
        char suf[16] = "-copy";
        if (attempt > 1) append_u32(suf, sizeof(suf), (u32)attempt);
        int suf_len = k_strlen(suf);
        int base_max = FS_NAME_MAX - suf_len;
        if (base_max < 1) break;
        int base_len = src_len > base_max ? base_max : src_len;
        k_memcpy(candidate, src, (u32)base_len);
        candidate[base_len] = 0;
        append_str(candidate, sizeof(candidate), suf);
        if (fs_valid_name(candidate) && fs_find_child(files_dir, candidate) < 0) {
            found = 1;
            break;
        }
    }
    if (!found) {
        files_status = "Could not pick a unique copy name.";
        return;
    }
    u32 size = 0;
    if (!fs_read_node(node, file_buf, FS_FILE_MAX, &size)) {
        files_status = "Could not read source file.";
        return;
    }
    int slot = fs_create_node(files_dir, candidate, FS_TYPE_FILE);
    if (slot < 0) {
        files_status = "No free file slot.";
        return;
    }
    if (!fs_write_node(slot, file_buf, size)) {
        fs_dir[slot] = (struct FsEntry){0};
        files_status = "Duplicate failed. Source was kept.";
        return;
    }
    if (files_filter[0] && !file_contains(candidate, files_filter)) {
        files_filter[0] = 0;
    }
    files_select(slot);
    str_copy(files_dup_msg, "Duplicated: ", sizeof(files_dup_msg));
    append_str(files_dup_msg, sizeof(files_dup_msg), candidate);
    files_status = files_dup_msg;
}

static void files_empty_trash(void)
{
    int trash = fs_resolve("/Trash");
    if (trash <= FS_ROOT || !fs_is_dir(trash) || files_dir != trash) return;
    int removed = 0, failed = 0;
    char path[256];
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_is_file(i) || !fs_is_descendant(i, trash)) continue;
        fs_path_for_node(i, path, sizeof(path));
        if (fs_resolve(path) == i && fs_delete(path)) removed++;
        else failed++;
    }
    for (int pass = 0; pass < FS_MAX_NODES; pass++) {
        int progress = 0;
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (i == trash || !fs_is_dir(i) || !fs_is_descendant(i, trash)) continue;
            if (fs_child_count(i) > 0) continue;
            fs_path_for_node(i, path, sizeof(path));
            if (fs_resolve(path) == i && fs_rmdir_path(path)) {
                removed++;
                progress = 1;
            }
        }
        if (!progress) break;
    }
    if (files_clip_node >= 0 && !fs_dir[files_clip_node].used) files_clip_node = -1;
    files_selection = files_scroll = 0;
    files_filter[0] = 0;
    if (!removed && !failed) {
        files_status = "Trash is already empty.";
        return;
    }
    if (failed && !removed) {
        files_status = "Could not empty Trash.";
        return;
    }
    files_status = "Trash emptied.";
    char note[64] = "Removed ";
    append_u32(note, sizeof(note), (u32)removed);
    append_str(note, sizeof(note), removed == 1 ? " item from /Trash." : " items from /Trash.");
    notify_post("Trash Emptied", note, NOTIFY_INFO);
}

static void files_start(enum FileAction action)
{
    files_target = selected_file();
    if (action == FILES_RENAME && files_target < 0) return;
    files_target_identity = file_identity(files_target);
    files_action = action;
    files_status = NULL;
    str_copy(files_field, action == FILES_FIND ? files_filter : action == FILES_RENAME ?
             fs_dir[files_target].name : "", sizeof(files_field));
    files_field_selected = 1;
    struct Window *w = &windows[window_for_app(APP_FILES)];
    if (w->w < 240 || w->h < TITLEBAR_H + 86) wm_restore_geometry(w);
}

static void files_submit(void)
{
    if (files_action == FILES_FIND) {
        str_copy(files_filter, files_field, sizeof(files_filter));
        files_selection = files_scroll = 0;
        files_action = FILES_BROWSE;
        return;
    }
    if (!fs_valid_name(files_field)) { files_status = "Enter a valid filename."; return; }
    int conflict = fs_find_child(files_dir, files_field);
    if (conflict >= 0 && !(files_action == FILES_RENAME && conflict == files_target)) {
        files_status = "Name in use. Choose another."; return;
    }
    if (files_action == FILES_RENAME) {
        if (files_target == fs_resolve("/Trash")) { files_status = "Trash lives at /Trash."; return; }
        if (files_target <= 0 || !fs_dir[files_target].used || file_identity(files_target) != files_target_identity) {
            files_status = "Item moved or removed."; return;
        }
        files_move_entry(files_target, files_dir, files_field, 0, 0);
        return;
    }
    int slot = fs_create_node(files_dir, files_field, files_action == FILES_NEW_DIR ? FS_TYPE_DIR : FS_TYPE_FILE);
    if (slot < 0) { files_status = "No free file slot."; return; }
    if (!fs_commit_entry(slot, (struct FsEntry){0})) { files_status = "Could not save item. Retry."; return; }
    files_filter[0] = 0;
    files_select(slot);
    files_status = "Item created.";
    files_action = FILES_BROWSE;
}

static u32 picture_u32(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

/* Validate and index each RLE8 scanline. Encoded and literal runs are
   supported; delta jumps and sparse rows are deliberately rejected. */
static int picture_index_rows(u32 size, int colors)
{
    u32 pos = picture_offset;
    for (int y = 0; y < picture_h; y++) {
        int x = 0;
        picture_lines[y] = pos;
        while (pos + 2 <= size) {
            int length = picture_data[pos++], value = picture_data[pos++];
            if (!length && !value && x == picture_w) break;
            if (!length && value < 3) return 0;
            if (length) {
                if (value >= colors) return 0;
                x += length;
            } else {
                u32 bytes = (value + 1) & ~1;
                if (bytes > size - pos) return 0;
                for (int i = 0; i < value; i++) if (picture_data[pos+i] >= colors) return 0;
                pos += bytes;
                x += value;
            }
            if (x > picture_w) return 0;
        }
        if (x != picture_w) return 0;
    }
    return pos + 2 <= size && !picture_data[pos] && picture_data[pos+1] == 1;
}

static void picture_decode_row(int sy)
{
    u32 pos = picture_lines[sy];
    int x = 0;
    while (x < picture_w) {
        int length = picture_data[pos++], value = picture_data[pos++];
        if (length) {
            k_memset(picture_row + x, value, length);
            x += length;
        } else {
            k_memcpy(picture_row + x, picture_data + pos, value);
            x += value;
            pos += (value + 1) & ~1;
        }
    }
}

static int picture_header(u32 size)
{
    if (size < 54 || picture_data[0] != 'B' || picture_data[1] != 'M') return 0;
    u32 dib = picture_u32(picture_data + 14);
    u32 offset = picture_u32(picture_data + 10);
    if (offset > size || offset < 54 || dib < 40 || dib > offset - 14) return 0;
    if (picture_data[26] != 1 || picture_data[27]) return 0;
    int bits = picture_data[28] | (int)picture_data[29] << 8;
    int width = (int)picture_u32(picture_data + 18), height = (int)picture_u32(picture_data + 22);
    u32 compression = picture_u32(picture_data + 30);
    if (bits == 8 && compression == 1) {
        u32 colors = picture_u32(picture_data + 46);
        if (!colors) colors = 256;
        if (width < 1 || width > MAX_SCREEN_W || height < 1 || height > MAX_SCREEN_H ||
            colors > 256 || colors * 4 > offset - dib - 14) return 0;
        picture_w = width; picture_h = height; picture_top = 0;
        picture_bytes = picture_stride = 0;
        picture_palette = 14 + dib; picture_offset = offset;
        return picture_index_rows(size, colors);
    }
    if ((bits != 24 && bits != 32) || compression) return 0;
    if (width < 1 || width > (int)FS_FILE_MAX / 3 || height < -(int)FS_FILE_MAX || height > (int)FS_FILE_MAX || !height) return 0;
    int stride = (width * (bits / 8) + 3) & ~3;
    int rows = height < 0 ? -height : height;
    if ((u32)rows > (size - offset) / (u32)stride) return 0;
    picture_w = width; picture_h = rows; picture_top = height < 0;
    picture_bytes = bits / 8; picture_stride = stride; picture_offset = offset;
    return 1;
}

static const char *files_ext(int node)
{
    if (!fs_is_file(node)) return NULL;
    const char *ext = NULL;
    for (const char *p = fs_dir[node].name; *p; p++) if (*p == '.') ext = p + 1;
    return ext;
}

static int files_buf_is_text(const u8 *data, u32 size)
{
    for (u32 i = 0; i < size; i++) {
        u8 c = data[i];
        if (c == 0 || c == 127 || (c < 32 && c != '\t' && c != '\n' && c != '\r' && c != '\f')) {
            return 0;
        }
    }
    return 1;
}

static const char *files_type_name(int node, const u8 *data, u32 size, int has_data)
{
    if (fs_is_dir(node)) return "Folder";
    if (!fs_is_file(node)) return "Binary";
    const char *ext = files_ext(node);
    if ((ext && str_eq_ci(ext, "bmp")) ||
        (has_data && size >= 2u && data[0] == 'B' && data[1] == 'M')) return "BMP";
    if ((ext && str_eq_ci(ext, "png")) ||
        (has_data && size >= 4u && data[0] == 0x89u && data[1] == 'P' && data[2] == 'N' && data[3] == 'G')) return "PNG";
    if ((ext && (str_eq_ci(ext, "jpg") || str_eq_ci(ext, "jpeg"))) ||
        (has_data && size >= 3u && data[0] == 0xFFu && data[1] == 0xD8u && data[2] == 0xFFu)) return "JPEG";
    if ((ext && str_eq_ci(ext, "wav")) ||
        (has_data && size >= 12u && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F' &&
         data[8] == 'W' && data[9] == 'A' && data[10] == 'V' && data[11] == 'E')) return "WAV";
    if ((ext && (str_eq_ci(ext, "mid") || str_eq_ci(ext, "midi"))) ||
        (has_data && size >= 4u && data[0] == 'M' && data[1] == 'T' && data[2] == 'h' && data[3] == 'd')) return "MIDI";
    if (ext && (str_eq_ci(ext, "bin") || str_eq_ci(ext, "elf") ||
                str_eq_ci(ext, "o") || str_eq_ci(ext, "img"))) return "Binary";
    if (has_data && files_buf_is_text(data, size)) return "Text";
    return "Binary";
}

static const char *files_bank_name(int node)
{
    if (!fs_is_file(node)) return "Directory";
    u32 lba = fs_dir[node].start_lba;
    u32 legacy = FS_DATA_LBA + (u32)node * FS_LEGACY_SECTORS;
#ifdef FS_USER_BANK
    u32 bank_base = FS_USER_BANK;
#else
    u32 bank_base = FS_BANK_LBA;
#endif
    u32 bank_a = bank_base + (u32)node * FS_SLOT_SECTORS;
    u32 bank_b = bank_a + FS_BANK_SECTORS;
    if (lba == legacy) return "Legacy";
    if (lba == bank_a) return "Bank A";
    if (lba == bank_b) return "Bank B";
    return "Custom";
}

static void files_storage_stats(int *used_slots, u32 *total_bytes)
{
    int used = 0;
    u32 bytes = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) continue;
        used++;
        if (fs_is_file(i)) bytes += fs_dir[i].size;
    }
    if (used_slots) *used_slots = used;
    if (total_bytes) *total_bytes = bytes;
}

static void files_open_props(int node)
{
    if (node < 0 || node >= FS_MAX_NODES || !fs_dir[node].used) return;
    files_props_node = node;
    files_props_identity = file_identity(node);
    files_props_crc = 0;
    files_props_crc_ok = 0;
    files_props_size = fs_is_file(node) ? fs_dir[node].size : 0u;
    files_props_lines = 0;
    files_props_words = 0;
    files_props_is_text = 0;
    files_props_children = fs_is_dir(node) ? fs_child_count(node) : 0;
    files_props_files = 0;
    files_props_dirs = 0;
    if (fs_is_dir(node)) {
        files_props_type = "Folder";
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (fs_dir[i].used && i != node && fs_dir[i].parent == (u16)node) {
                if (fs_is_dir(i)) files_props_dirs++;
                else if (fs_is_file(i)) files_props_files++;
            }
        }
    } else {
        u32 crc = 0, sz = 0;
        files_props_crc_ok = fs_file_crc32(node, &crc, &sz);
        files_props_crc = crc;
        if (files_props_crc_ok) files_props_size = sz;
        u32 read_sz = 0;
        int got = fs_read_node(node, file_buf, FS_FILE_MAX, &read_sz);
        files_props_type = files_type_name(node, file_buf, read_sz, got);
        if (got && str_eq_ci(files_props_type, "Text")) {
            files_props_is_text = 1;
            u32 lines = 0, words = 0;
            int in_word = 0;
            for (u32 i = 0; i < read_sz; i++) {
                u8 c = file_buf[i];
                if (c == '\n') lines++;
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') in_word = 0;
                else if (!in_word) { in_word = 1; words++; }
            }
            if (read_sz > 0u && file_buf[read_sz - 1u] != '\n') lines++;
            files_props_lines = lines;
            files_props_words = words;
        }
    }
    files_action = FILES_PROPS;
    files_status = NULL;
    int wi = window_for_app(APP_FILES);
    if (wi >= 0) {
        struct Window *w = &windows[wi];
        if (w->w < 260 || w->h < TITLEBAR_H + 170) wm_restore_geometry(w);
    }
}

static void files_open_preview(int node)
{
    if (!fs_is_file(node)) {
        files_status = "Select a file to preview.";
        return;
    }
    picture_release(&files_pixels);
    files_picture = -1;
    files_props_node = -1;
    files_action = FILES_BROWSE;
    u32 size = 0;
    if (!fs_read_node(node, picture_data, sizeof(picture_data), &size)) {
        files_preview = -1;
        files_preview_size = 0;
        files_status = "Could not read file.";
        return;
    }
    files_preview = node;
    files_preview_size = size;
    files_preview_scroll = 0;
    const char *tname = files_type_name(node, picture_data, size, 1);
    files_preview_hex = !str_eq_ci(tname, "Text");
    int lines = 0;
    for (u32 i = 0; i < size; i++) {
        if (picture_data[i] == '\n') lines++;
    }
    if (size > 0u && picture_data[size - 1u] != '\n') lines++;
    files_preview_lines = lines;
    fs_path_for_node(node, picture_path, sizeof(picture_path));
    files_status = NULL;
}

static const char *image_extension(int node)
{
    const char *ext = files_ext(node);
    if (ext && (str_eq_ci(ext, "bmp") || str_eq_ci(ext, "png") ||
                str_eq_ci(ext, "jpg") || str_eq_ci(ext, "jpeg"))) return ext;
    return NULL;
}

static void browser_go(const char *url);

static int html_path(const char *path)
{
    int len = k_strlen(path);
    return (len > 4 && str_eq_ci(path + len - 4, ".htm")) ||
           (len > 5 && str_eq_ci(path + len - 5, ".html"));
}

static void files_open_item(int node)
{
    if (fs_is_dir(node)) { files_show_folder(node, -1); return; }
    if (!fs_is_file(node)) return;
    files_preview = -1;
    files_preview_size = 0;
    files_props_node = -1;
    files_action = FILES_BROWSE;
    const char *extension = image_extension(node);
    if (extension) {
        if (fs_dir[node].parent != files_dir) files_show_folder(fs_dir[node].parent, node);
        u32 size = 0;
        files_picture = -1;
        picture_release(&files_pixels);
        files_status = NULL;
        if (!fs_read_node(node, picture_data, sizeof(picture_data), &size)) files_status = "Could not read image.";
        else if (str_eq_ci(extension, "bmp")) {
            if (!picture_header(size)) files_status = "Unsupported BMP. Use 24/32-bit RGB or RLE8.";
        } else {
            files_status = picture_decode(picture_data, size, &files_pixels);
            if (!files_status) { picture_w = files_pixels.w; picture_h = files_pixels.h; }
        }
        if (!files_status) {
            files_picture = node; picture_zoom = 0;
            fs_path_for_node(node, picture_path, sizeof(picture_path));
        }
        open_app(APP_FILES);
    } else if (html_path(fs_dir[node].name)) {
        char url[512] = "file://";
        fs_path_for_node(node, url + 7, sizeof(url) - 7);
        if (fs_resolve(url + 7) != node) { files_status = "Path too long for Browser."; return; }
        open_app(APP_BROWSER);
        browser_go(url);
    } else if (!sound_file_open(node)) {
        editor_load_node(node);
        open_app(APP_EDITOR);
    }
}

static void draw_picture(struct Window *w)
{
    int x = w->x + 5, y = w->y + TITLEBAR_H + 30;
    int width = w->w - 10, height = w->h - TITLEBAR_H - 58;
    if (width < 1 || height < 1) return;
    int dw, dh;
    if (picture_zoom) {
        dw = picture_w * picture_zoom; dh = picture_h * picture_zoom;
    } else if (width * picture_h < height * picture_w) {
        dw = width; dh = width * picture_h / picture_w;
    } else {
        dh = height; dw = height * picture_w / picture_h;
    }
    if (!dw) dw = 1;
    if (!dh) dh = 1;
    int left = x + (width - dw) / 2, top = y + (height - dh) / 2;
    fill_rect(x, y, width, height, RGB(24, 33, 40));
    int x1 = left < x ? x : left, y1 = top < y ? y : top;
    int x2 = left + dw > x + width ? x + width : left + dw;
    int y2 = top + dh > y + height ? y + height : top + dh;
    if (x1 < clip_x) x1 = clip_x;
    if (x2 > clip_right) x2 = clip_right;
    if (y1 < clip_y) y1 = clip_y;
    if (y2 > clip_bottom) y2 = clip_bottom;
    int decoded = -1;
    for (int py = y1; py < y2; py++) {
        int sy = picture_zoom ? (py - top) / picture_zoom : (py - top) * picture_h / dh;
        sy = files_pixels.pixels || picture_top ? sy : picture_h - 1 - sy;
        const u8 *line = NULL;
        if (!files_pixels.pixels) {
            line = picture_data + picture_offset + sy * picture_stride;
            if (!picture_bytes && sy != decoded) { picture_decode_row(sy); decoded = sy; }
        }
        for (int px = x1; px < x2; px++) {
            int sx = picture_zoom ? (px - left) / picture_zoom : (px - left) * picture_w / dw;
            if (files_pixels.pixels) put_pixel(px, py, files_pixels.pixels[sy * picture_w + sx]);
            else {
                const u8 *pixel = picture_bytes ? line + sx * picture_bytes : picture_data + picture_palette + picture_row[sx] * 4;
                put_pixel(px, py, RGB(pixel[2], pixel[1], pixel[0]));
            }
        }
    }
    wm_text_fit(x + 3, w->y + w->h - 19, width - 6, "Esc back   0 fit   1 actual   2 double   Left/Right images",
                RGB(50, 66, 78), RGB(246, 248, 250));
}

static int files_toolbar_y(struct Window *w) { return w->y + TITLEBAR_H + 26; }
static int files_list_y(struct Window *w) { return files_toolbar_y(w) + 42; }
static int files_visible_rows(struct Window *w)
{
    int rows = (w->y + w->h - 40 - files_list_y(w)) / WM_FILE_ROW;
    return rows > 0 ? rows : 1;
}

static void files_dialog_rect(struct Window *w, int *x, int *y, int *width)
{
    *width = w->w < 342 ? w->w - 8 : 334;
    *x = w->x + (w->w - *width) / 2;
    *y = w->y + TITLEBAR_H + (w->h - TITLEBAR_H - 84) / 2;
}

static void files_tool_btn(int x, int y, int w, int h, const char *label, int active, int hovered)
{
    if (w < 4 || h < 4) return;
    u32 accent = accent_color();
    u32 bg = active ? accent : hovered ? RGB(223, 234, 242) : RGB(238, 243, 247);
    u32 fg = active ? RGB(255, 255, 255) : RGB(24, 40, 52);
    u32 border = active ? ui_shade(accent, -28) : hovered ? RGB(144, 166, 182) : RGB(182, 194, 204);
    ui_panel(x, y, w, h, bg, border);
    int tw = k_strlen(label) * FONT_W;
    int pad = (w - tw) / 2;
    if (pad < 3) pad = 3;
    wm_text_fit(x + pad, y + (h - FONT_H) / 2, w - 2 * pad, label, fg, bg);
}

static int files_preview_row_h(void) { return FONT_H + 2; }

static int files_preview_bpr(struct Window *w)
{
    int vw = w->w - 12;
    int inner_w = vw - (vw >= 120 ? UI_SCROLL_W : 0) - 8;
    int cols = inner_w / FONT_W;
    if (cols >= 74) return 16;
    if (cols >= 42) return 8;
    return 4;
}

static int files_preview_vis_rows(struct Window *w)
{
    int vh = w->h - TITLEBAR_H - 52;
    int rows = (vh - 6) / files_preview_row_h();
    return rows > 0 ? rows : 1;
}

static int files_preview_total_rows(struct Window *w)
{
    if (!files_preview_size) return 0;
    if (files_preview_hex) {
        u32 bpr = (u32)files_preview_bpr(w);
        return (int)((files_preview_size + bpr - 1u) / bpr);
    }
    return files_preview_lines;
}

static int files_preview_max_scroll(struct Window *w)
{
    int total = files_preview_total_rows(w);
    int vis = files_preview_vis_rows(w);
    return total > vis ? total - vis : 0;
}

static void draw_preview(struct Window *w)
{
    u32 bg = RGB(246, 248, 250), ink = RGB(24, 40, 52), muted = RGB(96, 114, 128);
    int vx = w->x + 6, vy = w->y + TITLEBAR_H + 28;
    int vw = w->w - 12, vh = w->h - TITLEBAR_H - 52;
    int header = w->y + TITLEBAR_H + 4;
    if (vw >= 180) {
        int hx = vx + vw - 98, bx = vx + vw - 46;
        int hh = point_in_rect(ui_hover_x, ui_hover_y, hx, header + 1, 48, 18);
        int bh = point_in_rect(ui_hover_x, ui_hover_y, bx, header + 1, 46, 18);
        files_tool_btn(hx, header + 1, 48, 18, files_preview_hex ? "HEX" : "TEXT", files_preview_hex, hh);
        files_tool_btn(bx, header + 1, 46, 18, "Back", 0, bh);
    }
    if (vw < 24 || vh < 24) return;
    int has_sb = vw >= 120;
    int cw = has_sb ? vw - UI_SCROLL_W : vw;
    ui_card(vx, vy, cw, vh);
    int total = files_preview_total_rows(w);
    int vis = files_preview_vis_rows(w);
    int max_s = total > vis ? total - vis : 0;
    if (files_preview_scroll > max_s) files_preview_scroll = max_s;
    if (files_preview_scroll < 0) files_preview_scroll = 0;
    if (has_sb) ui_scrollbar(vx + cw, vy, vh, total, vis, files_preview_scroll);

    int row_h = files_preview_row_h();
    if (!files_preview_size) {
        wm_text_fit(vx + 8, vy + 8, cw - 16, "Empty file (0 B)", muted, RGB(255, 255, 255));
    } else if (!files_preview_hex) {
        int gutter_w = cw >= 110 ? 38 : 0;
        if (gutter_w) {
            fill_rect(vx + 1, vy + 1, gutter_w - 1, vh - 2, RGB(238, 243, 247));
            fill_rect(vx + gutter_w, vy + 1, 1, vh - 2, RGB(214, 222, 228));
        }
        u32 pos = 0;
        int cur_line = 0;
        while (pos < files_preview_size && cur_line < files_preview_scroll) {
            if (picture_data[pos++] == '\n') cur_line++;
        }
        int text_x = vx + gutter_w + 5;
        int text_w = cw - gutter_w - 8;
        for (int r = 0; r < vis && pos < files_preview_size; r++) {
            int ry = vy + 3 + r * row_h;
            if (ry + FONT_H > vy + vh - 2) break;
            if (gutter_w) {
                char lnum[12] = "";
                append_u32(lnum, sizeof(lnum), (u32)(files_preview_scroll + r + 1));
                int lw = k_strlen(lnum) * FONT_W;
                int lx = vx + gutter_w - 4 - lw;
                if (lx < vx + 2) lx = vx + 2;
                wm_text_fit(lx, ry, gutter_w - 5, lnum, muted, RGB(238, 243, 247));
            }
            char line[160];
            int n = 0;
            while (pos < files_preview_size && picture_data[pos] != '\n') {
                u8 c = picture_data[pos++];
                if (c == '\r') continue;
                if (c == '\t') {
                    int spaces = 4 - (n & 3);
                    while (spaces-- > 0 && n < (int)sizeof(line) - 1) line[n++] = ' ';
                } else if (n < (int)sizeof(line) - 1) {
                    line[n++] = (c >= 32 && c <= 126) ? (char)c : '.';
                }
            }
            if (pos < files_preview_size && picture_data[pos] == '\n') pos++;
            line[n] = 0;
            if (text_w > 0) wm_text_fit(text_x, ry, text_w, line, ink, RGB(255, 255, 255));
        }
    } else {
        static const char digits[] = "0123456789abcdef";
        int bpr = files_preview_bpr(w);
        int half = bpr > 4 ? bpr / 2 : 0;
        for (int r = 0; r < vis; r++) {
            u32 off = (u32)(files_preview_scroll + r) * (u32)bpr;
            if (off >= files_preview_size) break;
            int ry = vy + 3 + r * row_h;
            if (ry + FONT_H > vy + vh - 2) break;
            u32 row_bg = ((files_preview_scroll + r) & 1) ? RGB(247, 250, 252) : RGB(255, 255, 255);
            if ((files_preview_scroll + r) & 1) fill_rect(vx + 1, ry - 1, cw - 2, row_h, row_bg);
            char addr[8];
            addr[0] = digits[(off >> 12) & 15u];
            addr[1] = digits[(off >> 8) & 15u];
            addr[2] = digits[(off >> 4) & 15u];
            addr[3] = digits[off & 15u];
            addr[4] = ':';
            addr[5] = 0;
            char hexpart[64];
            char ascpart[20];
            int hp = 0, ap = 0;
            ascpart[ap++] = '|';
            for (int i = 0; i < bpr; i++) {
                if (half && i == half) hexpart[hp++] = ' ';
                if (off + (u32)i < files_preview_size) {
                    u8 b = picture_data[off + (u32)i];
                    hexpart[hp++] = digits[b >> 4];
                    hexpart[hp++] = digits[b & 15u];
                    hexpart[hp++] = ' ';
                    ascpart[ap++] = (b >= 32 && b <= 126) ? (char)b : '.';
                } else {
                    hexpart[hp++] = ' ';
                    hexpart[hp++] = ' ';
                    hexpart[hp++] = ' ';
                    ascpart[ap++] = ' ';
                }
            }
            hexpart[hp] = 0;
            ascpart[ap++] = '|';
            ascpart[ap] = 0;
            int ax = vx + 4;
            int hx = ax + 6 * FONT_W;
            int sx = hx + hp * FONT_W;
            int right = vx + cw - 3;
            if (right > ax) wm_text_fit(ax, ry, right - ax, addr, muted, row_bg);
            if (right > hx) wm_text_fit(hx, ry, right - hx, hexpart, ink, row_bg);
            if (right > sx) wm_text_fit(sx, ry, right - sx, ascpart, RGB(20, 102, 118), row_bg);
        }
    }

    char foot[96] = "";
    append_str(foot, sizeof(foot), files_preview_hex ? "HEX  " : "TEXT  ");
    if (!files_preview_hex) {
        append_u32(foot, sizeof(foot), (u32)files_preview_lines);
        append_str(foot, sizeof(foot), "L  ");
    }
    append_u32(foot, sizeof(foot), files_preview_size);
    append_str(foot, sizeof(foot), " B  |  Esc back   H hex/text   Up/Down scroll");
    wm_text_fit(vx + 2, w->y + w->h - 19, vw - 4, foot, RGB(50, 66, 78), bg);
}

static void files_props_row(int cx, int cy, int cw, int ch, int idx,
                            const char *label, const char *value)
{
    int ry = cy + 4 + idx * 18;
    if (ry + FONT_H > cy + ch - 2) return;
    if (idx > 0) ui_hline(cx + 6, ry - 3, cw - 12, RGB(232, 238, 242));
    int lw = cw >= 240 ? 64 : 52;
    wm_text_fit(cx + 8, ry, lw - 6, label, RGB(88, 106, 120), RGB(255, 255, 255));
    wm_text_fit(cx + 8 + lw, ry, cw - lw - 14, value, RGB(20, 36, 48), RGB(255, 255, 255));
}

static void draw_files_props(struct Window *w)
{
    int node = files_props_node;
    if (node < 0 || node >= FS_MAX_NODES || !fs_dir[node].used ||
        file_identity(node) != files_props_identity) {
        files_action = FILES_BROWSE;
        files_props_node = -1;
        return;
    }
    int avail_w = w->w - 16;
    int avail_h = w->h - TITLEBAR_H - 12;
    int dw = avail_w < 368 ? avail_w : 368;
    if (dw < 190) dw = w->w - 8;
    int dh = 194;
    if (dh > avail_h) dh = avail_h;
    if (dh < 96) dh = 96;
    int dx = w->x + (w->w - dw) / 2;
    int dy = w->y + TITLEBAR_H + (w->h - TITLEBAR_H - dh) / 2;
    if (dy < w->y + TITLEBAR_H + 4) dy = w->y + TITLEBAR_H + 4;

    glass_dialog(dx, dy, dw, dh);
    const char *title = fs_is_dir(node) ? "Folder Properties" : "File Properties";
    const char *tname = files_props_type ? files_props_type : "Binary";
    int badge_w = k_strlen(tname) * FONT_W + 12;
    int show_badge = dw > badge_w + 150;
    wm_text_fit(dx + 10, dy + 7, dw - (show_badge ? badge_w + 24 : 20), title, 0xffffff, GLASS_TEXT);
    if (show_badge) {
        u32 badge_bg = fs_is_dir(node) ? RGB(204, 152, 48) :
                       files_props_is_text ? RGB(36, 134, 92) : accent_color();
        ui_badge(dx + dw - badge_w - 8, dy + 5, tname, badge_bg, RGB(255, 255, 255));
    }

    int cx = dx + 8, cy = dy + 26, cw = dw - 16;
    int btn_h = 20, btn_y = dy + dh - btn_h - 6;
    int ch = btn_y - cy - 6;
    if (ch >= 24) {
        ui_card(cx, cy, cw, ch);
        char path[192] = "";
        fs_path_for_node(node, path, sizeof(path));
        files_props_row(cx, cy, cw, ch, 0, "Path", path);
        files_props_row(cx, cy, cw, ch, 1, "Type", tname);

        char val[64] = "";
        if (fs_is_dir(node)) {
            str_copy(val, "0 B (directory)", sizeof(val));
        } else {
            append_u32(val, sizeof(val), files_props_size);
            append_str(val, sizeof(val), " B");
            if (files_props_size >= 1024u) {
                append_str(val, sizeof(val), " (");
                append_u32(val, sizeof(val), files_props_size / 1024u);
                append_str(val, sizeof(val), " KiB)");
            }
        }
        files_props_row(cx, cy, cw, ch, 2, "Size", val);

        val[0] = 0;
        append_str(val, sizeof(val), files_bank_name(node));
        append_str(val, sizeof(val), "  (slot ");
        append_u32(val, sizeof(val), (u32)node);
        append_str(val, sizeof(val), ")");
        files_props_row(cx, cy, cw, ch, 3, "Bank", val);

        val[0] = 0;
        append_u32(val, sizeof(val), fs_dir[node].start_lba);
        files_props_row(cx, cy, cw, ch, 4, "LBA", val);

        val[0] = 0;
        if (fs_is_dir(node)) {
            str_copy(val, "N/A (folder)", sizeof(val));
        } else if (files_props_crc_ok) {
            str_copy(val, "0x", sizeof(val));
            append_hex32(val, (int)sizeof(val), files_props_crc);
        } else {
            str_copy(val, "Read error", sizeof(val));
        }
        files_props_row(cx, cy, cw, ch, 5, "CRC-32", val);

        val[0] = 0;
        if (fs_is_dir(node)) {
            append_u32(val, sizeof(val), (u32)files_props_children);
            append_str(val, sizeof(val), files_props_children == 1 ? " item (" : " items (");
            append_u32(val, sizeof(val), (u32)files_props_files);
            append_str(val, sizeof(val), "F, ");
            append_u32(val, sizeof(val), (u32)files_props_dirs);
            append_str(val, sizeof(val), "D)");
            files_props_row(cx, cy, cw, ch, 6, "Items", val);
        } else if (files_props_is_text) {
            append_u32(val, sizeof(val), files_props_lines);
            append_str(val, sizeof(val), files_props_lines == 1u ? " line, " : " lines, ");
            append_u32(val, sizeof(val), files_props_words);
            append_str(val, sizeof(val), files_props_words == 1u ? " word" : " words");
            files_props_row(cx, cy, cw, ch, 6, "Text", val);
        } else {
            append_str(val, sizeof(val), tname);
            append_str(val, sizeof(val), " file (Alt+V hex)");
            files_props_row(cx, cy, cw, ch, 6, "Info", val);
        }
    }

    glass_choice(dx + dw / 2 - 44, btn_y, 88, btn_h, "Close", 1);
    if (dw >= 290) {
        wm_text_fit(dx + 10, btn_y + 4, dw / 2 - 58, "Esc / Enter", 0xc8dff8, GLASS_TEXT);
    }
}

static void draw_files_footer(struct Window *w, u32 ink, u32 accent)
{
    int fx = w->x + 2, fw = w->w - 4;
    int fy = w->y + w->h - 38, fh = 36;
    if (fw < 16 || fy < files_list_y(w)) return;
    u32 foot_bg = RGB(234, 240, 244);
    u32 muted = RGB(76, 94, 108);
    fill_rect(fx, fy, fw, fh, foot_bg);
    ui_hline(fx, fy, fw, RGB(204, 214, 222));

    int pad_x = w->x + 6, inner_w = w->w - 12;
    int trash = fs_resolve("/Trash");
    const char *status = files_status ? files_status : files_filter[0] ? files_filter :
                         (trash > FS_ROOT && files_dir == trash) ?
                         "Delete Restore  Alt+E Empty  Alt+I Info  Alt+V View" :
                         "Alt+H Home  Alt+D Dl  Alt+T Trash  Alt+V View  Alt+I Info  Ctrl+D Dup";
    wm_text_fit(pad_x + 2, fy + 4, inner_w - 4, status, ink, foot_bg);

    int used_slots = 0;
    u32 total_bytes = 0;
    files_storage_stats(&used_slots, &total_bytes);
    u32 kib = total_bytes ? (total_bytes + 1023u) / 1024u : 0u;
    int pct = used_slots * 100 / (FS_MAX_NODES - 1);
    char cap[48] = "";
    append_u32(cap, sizeof(cap), (u32)used_slots);
    append_str(cap, sizeof(cap), "/");
    append_u32(cap, sizeof(cap), (u32)(FS_MAX_NODES - 1));
    append_str(cap, sizeof(cap), " slots | ");
    append_u32(cap, sizeof(cap), kib);
    append_str(cap, sizeof(cap), " KiB");

    int cap_w = k_strlen(cap) * FONT_W;
    int bar_w = inner_w - cap_w - 14;
    if (bar_w > 120) bar_w = 120;
    if (bar_w >= 36) {
        wm_text_fit(pad_x + 2, fy + 20, inner_w - bar_w - 10, cap, muted, foot_bg);
        u32 bar_col = pct >= 90 ? RGB(196, 54, 58) :
                      pct >= 70 ? RGB(202, 138, 28) : accent;
        ui_progress(pad_x + inner_w - bar_w - 2, fy + 21, bar_w, pct, bar_col);
    } else {
        wm_text_fit(pad_x + 2, fy + 20, inner_w - 4, cap, muted, foot_bg);
    }
}

static void draw_files_content(struct Window *w)
{
    u32 bg = RGB(246, 248, 250), ink = RGB(24, 40, 52), accent = accent_color();
    int x = w->x + 6, width = w->w - 12;
    int header = w->y + TITLEBAR_H + 4, toolbar = files_toolbar_y(w), list_y = files_list_y(w);
    fill_rect(w->x + 2, w->y + TITLEBAR_H, w->w - 4, w->h - TITLEBAR_H - 2, bg);
    if (files_preview >= 0 && (files_preview >= FS_MAX_NODES || !fs_is_file(files_preview))) {
        files_preview = -1;
        files_preview_size = 0;
    }
    char path[192] = "";
    fs_path_for_node(files_dir, path, sizeof(path));
    if (files_picture >= 0) {
        wm_text_fit(x + 3, header + 4, width - 6, picture_path, ink, bg);
        draw_picture(w);
        return;
    }
    if (files_preview >= 0) {
        int path_w = width >= 180 ? width - 106 : width - 6;
        wm_text_fit(x + 3, header + 4, path_w, picture_path, ink, bg);
        draw_preview(w);
        return;
    }
    int trash = fs_resolve("/Trash");
    int in_trash = trash > FS_ROOT && files_dir == trash;
    int show_empty = in_trash && width >= 200;
    wm_text_fit(x + 3, header + 4, show_empty ? width - 62 : width - 6, path, ink, bg);
    if (show_empty) {
        int ex = x + width - 54, ey = header + 1;
        int ehov = point_in_rect(ui_hover_x, ui_hover_y, ex, ey, 54, 18);
        u32 ebg = ehov ? RGB(246, 222, 222) : RGB(240, 232, 232);
        u32 ebd = ehov ? RGB(196, 112, 114) : RGB(194, 168, 170);
        ui_panel(ex, ey, 54, 18, ebg, ebd);
        wm_text_fit(ex + 7, ey + 3, 40, "Empty", RGB(144, 38, 42), ebg);
    }
    int bw = width / 7;
    const char *buttons[] = {
        "Up",
        bw >= 70 ? "New file" : "File+",
        bw >= 70 ? "New dir" : "Dir+",
        bw >= 56 ? "Rename" : "Name",
        in_trash ? (bw >= 64 ? "Restore" : "Undo") : "Trash",
        "Find",
        "Info"
    };
    for (int i = 0; i < 7; i++) {
        int bx = x + bw * i;
        int btn_w = i == 6 ? (x + width - bx) : (bw - 2);
        int hov = files_action == FILES_BROWSE && point_in_rect(ui_hover_x, ui_hover_y, bx, toolbar, btn_w, 20);
        files_tool_btn(bx, toolbar, btn_w, 20, buttons[i], i == 6 && files_action == FILES_PROPS, hov);
    }
    ui_list_header(x, toolbar + 22, width);
    wm_text_fit(x + 23, toolbar + 26, width - 102, files_by_size ? "Name" : files_reverse ? "Name v" : "Name ^", ink, GLASS_TEXT);
    wm_text_fit(x + width - 74, toolbar + 26, 72, !files_by_size ? "Size" : files_reverse ? "Size v" : "Size ^", ink, GLASS_TEXT);
    int list[FS_MAX_NODES], count = files_list(list), rows = files_visible_rows(w);
    if (files_selection < files_scroll) files_scroll = files_selection;
    if (files_selection >= files_scroll + rows) files_scroll = files_selection - rows + 1;
    if (files_scroll > count - rows) files_scroll = count - rows;
    if (files_scroll < 0) files_scroll = 0;
    for (int i = files_scroll; i < count && i < files_scroll + rows; i++) {
        int node = list[i], ry = list_y + (i - files_scroll) * WM_FILE_ROW;
        u32 row_bg = i == files_selection ? accent : bg;
        u32 fg = i == files_selection ? RGB(255,255,255) : ink;
        fill_rect(x, ry, width, WM_FILE_ROW - 1, row_bg);
        ui_file_icon(x + 3, ry + 2, fs_is_dir(node), accent);
        wm_text_fit(x + 23, ry + 3, width - 101, fs_dir[node].name, fg, row_bg);
        char detail[16] = "";
        if (fs_is_file(node)) { append_u32(detail, sizeof(detail), fs_dir[node].size); append_str(detail, sizeof(detail), " B"); }
        else str_copy(detail, "Folder", sizeof(detail));
        wm_text_fit(x + width - 74, ry + 3, 72, detail, fg, row_bg);
    }
    if (!count) wm_text_fit(x + 3, list_y + 3, width - 6, files_filter[0] ? "No matches. Esc clears search." : "Empty folder", ink, bg);
    draw_files_footer(w, ink, accent);
    if (files_action == FILES_PROPS) {
        draw_files_props(w);
    } else if (files_action != FILES_BROWSE) {
        int dx, dy, dw;
        files_dialog_rect(w, &dx, &dy, &dw);
        glass_dialog(dx, dy, dw, 84);
        const char *labels[] = {"", "New file", "New folder", "Rename", "Find in this folder"};
        wm_text_fit(dx + 9, dy + 5, dw - 18, labels[files_action], 0xffffff, GLASS_TEXT);
        u32 field = files_field_selected ? RGB(202,222,240) : RGB(255,255,255);
        fill_rect(dx + 6, dy + 20, dw - 12, 20, field);
        wm_text_fit(dx + 9, dy + 24, dw - 18, files_field, ink, field);
        wm_text_fit(dx + 9, dy + 43, dw - 18, files_status ? files_status : "Enter to apply, Escape to cancel",
                    0xd3e6ff, GLASS_TEXT);
        glass_choice(dx + 6, dy + 60, dw/2 - 8, 20, "Apply", 1);
        glass_choice(dx + dw/2 + 2, dy + 60, dw/2 - 8, 20, "Cancel", 0);
    }
}

static void files_up(void)
{
    int old = files_dir;
    files_show_folder(fs_parent_dir(old), old);
}

static int files_click(struct Window *w, int x, int y)
{
    if (files_picture >= 0) {
        if (y < w->y + TITLEBAR_H + 28 || y >= w->y + w->h - 23) files_closed();
        return 1;
    }
    if (files_preview >= 0) {
        int left = w->x + 6, width = w->w - 12, header = w->y + TITLEBAR_H + 4;
        if (width >= 180 && point_in_rect(x, y, left + width - 98, header + 1, 48, 18)) {
            files_preview_hex = !files_preview_hex;
            files_preview_scroll = 0;
            return 1;
        }
        if ((width >= 180 && point_in_rect(x, y, left + width - 46, header + 1, 46, 18)) ||
            y < w->y + TITLEBAR_H + 28 || y >= w->y + w->h - 23) {
            files_preview = -1;
            files_preview_size = 0;
            files_status = NULL;
            return 1;
        }
        int vy = w->y + TITLEBAR_H + 28, vh = w->h - TITLEBAR_H - 52;
        if (width >= 120 && point_in_rect(x, y, left + width - UI_SCROLL_W, vy, UI_SCROLL_W, vh)) {
            int step = files_preview_vis_rows(w) - 1;
            if (step < 1) step = 1;
            int max_s = files_preview_max_scroll(w);
            if (y < vy + vh / 2) files_preview_scroll -= step;
            else files_preview_scroll += step;
            if (files_preview_scroll < 0) files_preview_scroll = 0;
            if (files_preview_scroll > max_s) files_preview_scroll = max_s;
        }
        return 1;
    }
    if (files_action == FILES_PROPS) {
        files_action = FILES_BROWSE;
        files_props_node = -1;
        return 1;
    }
    if (files_action != FILES_BROWSE) {
        int dx, dy, width;
        files_dialog_rect(w, &dx, &dy, &width);
        if (point_in_rect(x, y, dx + 6, dy + 60, width - 12, 20)) {
            if (x < dx + width / 2) files_submit();
            else { files_action = FILES_BROWSE; files_status = NULL; }
        }
        return 1;
    }
    int left = w->x + 6, width = w->w - 12, toolbar = files_toolbar_y(w);
    int trash = fs_resolve("/Trash");
    if (trash > FS_ROOT && files_dir == trash && width >= 200 &&
        point_in_rect(x, y, left + width - 54, w->y + TITLEBAR_H + 5, 54, 18)) {
        files_empty_trash();
        return 1;
    }
    if (point_in_rect(x, y, left, toolbar, width, 20)) {
        int bw = width / 7;
        int button = bw > 0 ? (x - left) / bw : 0;
        if (button > 6) button = 6;
        if (button == 0) files_up();
        else if (button == 4) files_trash();
        else if (button == 6) {
            int node = selected_file();
            files_open_props(node >= 0 ? node : files_dir);
        } else {
            files_start(button == 1 ? FILES_NEW_FILE : button == 2 ? FILES_NEW_DIR :
                        button == 3 ? FILES_RENAME : FILES_FIND);
        }
        return 1;
    }
    if (point_in_rect(x, y, left, toolbar + 22, width, 17)) {
        int node = selected_file();
        int by_size = x >= left + width - 78;
        files_reverse = by_size == files_by_size ? !files_reverse : 0;
        files_by_size = by_size;
        files_select(node);
        return 1;
    }
    int list_y = files_list_y(w);
    if (point_in_rect(x, y, left, list_y, width, WM_FILE_ROW * files_visible_rows(w))) {
        int list[FS_MAX_NODES], count = files_list(list);
        int index = files_scroll + (y - list_y) / WM_FILE_ROW;
        if (index >= count) return 1;
        files_selection = index;
        int node = list[index];
        u32 now = platform_ticks_ms();
        if (files_last_click == node && now - files_click_time < 400) {
            files_last_click = -1;
            files_open_item(node);
        } else { files_last_click = node; files_click_time = now; files_status = NULL; }
    }
    return 1;
}

static int handle_files_key(int key)
{
    if (files_picture >= 0) {
        if (key == KEY_ESC || key == KEY_BACKSPACE) files_closed();
        else if (key >= '0' && key <= '2') picture_zoom = key - '0';
        else if (key == KEY_LEFT || key == KEY_RIGHT) {
            int list[FS_MAX_NODES], count = files_list(list);
            for (int n = 1; n <= count; n++) {
                int i = (files_selection + count + (key == KEY_LEFT ? -n : n)) % count;
                if (image_extension(list[i])) { files_selection = i; files_open_item(list[i]); break; }
            }
        } else return 0;
        return 1;
    }
    if (files_preview >= 0) {
        int wi = window_for_app(APP_FILES);
        struct Window *w = wi >= 0 ? &windows[wi] : NULL;
        int vis = w ? files_preview_vis_rows(w) : 12;
        int max_s = w ? files_preview_max_scroll(w) : 0;
        int page = vis > 1 ? vis - 1 : 1;
        if (key == KEY_ESC || key == KEY_BACKSPACE) {
            files_preview = -1;
            files_preview_size = 0;
            files_status = NULL;
        } else if (!keyboard_ctrl && !keyboard_alt && (key == 'h' || key == 'H')) {
            files_preview_hex = !files_preview_hex;
            files_preview_scroll = 0;
        } else if (key == KEY_UP || (!keyboard_ctrl && !keyboard_alt && key == 'k')) {
            if (files_preview_scroll > 0) files_preview_scroll--;
        } else if (key == KEY_DOWN || (!keyboard_ctrl && !keyboard_alt && key == 'j')) {
            if (files_preview_scroll < max_s) files_preview_scroll++;
        } else if (key == KEY_PGUP) {
            files_preview_scroll = files_preview_scroll > page ? files_preview_scroll - page : 0;
        } else if (key == KEY_PGDOWN || (!keyboard_ctrl && !keyboard_alt && key == ' ')) {
            files_preview_scroll += page;
            if (files_preview_scroll > max_s) files_preview_scroll = max_s;
        } else if (key == KEY_HOME) {
            files_preview_scroll = 0;
        } else if (key == KEY_END) {
            files_preview_scroll = max_s;
        } else return 0;
        return 1;
    }
    if (files_action == FILES_PROPS) {
        if (key == KEY_ESC || key == KEY_ENTER) {
            files_action = FILES_BROWSE;
            files_props_node = -1;
            return 1;
        }
        if (key == KEY_F2 || key == KEY_F3 || key == KEY_TAB || key == KEY_F5 || key == KEY_F6) return 0;
        return 1;
    }
    if (files_action != FILES_BROWSE) {
        int len = k_strlen(files_field);
        if (key == KEY_ESC) { files_action = FILES_BROWSE; files_status = NULL; }
        else if (key == KEY_ENTER) files_submit();
        else if (key == 1) files_field_selected = 1;
        else if (key == KEY_BACKSPACE || key == KEY_DELETE) {
            if (files_field_selected) files_field[0] = 0;
            else if (len) files_field[len - 1] = 0;
            files_field_selected = 0;
        } else if (key >= 32 && key <= 126) {
            if (files_field_selected) len = 0;
            if (len >= FS_NAME_MAX) { files_status = "Maximum filename length is 27."; return 1; }
            files_field[len] = key;
            files_field[len + 1] = 0;
            files_field_selected = 0;
            files_status = NULL;
        } else return 0;
        return 1;
    }
    if (keyboard_alt && !keyboard_ctrl && key >= 32 && key <= 126) {
        char k = upper_char((char)key);
        if (k == 'H' || k == 'D' || k == 'T') {
            int dir = k == 'H' ? fs_resolve("/home/user") :
                      special_folder(k == 'D' ? "/Downloads" : "/Trash");
            if (fs_is_dir(dir)) files_show_folder(dir, -1);
            else files_status = "Folder unavailable. Check free file slots.";
            return 1;
        }
        if (k == 'I') {
            int node = selected_file();
            files_open_props(node >= 0 ? node : files_dir);
            return 1;
        }
        if (k == 'V') {
            files_open_preview(selected_file());
            return 1;
        }
        if (k == 'E') {
            int trash = fs_resolve("/Trash");
            if (trash > FS_ROOT && files_dir == trash) files_empty_trash();
            else files_status = "Open /Trash (Alt+T) to empty Trash.";
            return 1;
        }
        return 0;
    } else if (key == 9) {
        int node = selected_file();
        if (!fs_is_file(node)) files_status = "Select a document to analyze.";
        else files_status = job_start(node, NULL) ? "Analyzing document. See System > Jobs." : "Job unavailable. See Terminal.";
    } else if (key == 4 && !keyboard_alt) files_duplicate();
    else if (key == 14) files_start(keyboard_shift ? FILES_NEW_DIR : FILES_NEW_FILE);
    else if (key == 18) files_start(FILES_RENAME);
    else if (key == 6) files_start(FILES_FIND);
    else if (key == KEY_DELETE) files_trash();
    else if (key == 3 || key == 24) {
        int node = selected_file();
        if (node < 0) return 1;
        if (key == 3 && fs_is_dir(node)) files_status = "Select a file to copy. Use Cut to move a folder.";
        else {
            files_clip_node = node;
            files_clip_move = key == 24;
            files_clip_identity = file_identity(node);
            files_status = key == 24 ? "Cut. Paste in the destination folder." : "Copied. Paste in the destination folder.";
        }
    } else if (key == 22) files_paste();
    else if (key == KEY_UP || key == KEY_DOWN) {
        int list[FS_MAX_NODES];
        files_selection += key == KEY_UP ? -1 : 1;
        files_list(list);
    } else if (key == KEY_HOME || key == KEY_END) {
        int list[FS_MAX_NODES], count = files_list(list);
        files_selection = key == KEY_HOME || !count ? 0 : count - 1;
    } else if (key == KEY_PGUP || key == KEY_PGDOWN) {
        int wi = window_for_app(APP_FILES);
        int step = wi >= 0 ? files_visible_rows(&windows[wi]) - 1 : 6;
        if (step < 1) step = 1;
        int list[FS_MAX_NODES];
        files_selection += key == KEY_PGUP ? -step : step;
        files_list(list);
    } else if (key == KEY_BACKSPACE || key == KEY_LEFT) files_up();
    else if (key == KEY_ESC && files_filter[0]) { files_filter[0] = 0; files_selection = files_scroll = 0; }
    else if (key == KEY_ENTER || key == KEY_RIGHT) files_open_item(selected_file());
    else return 0;
    return 1;
}

static void bmp_word(u8 *out, u32 value)
{
    for (int i = 0; i < 4; i++) out[i] = value >> (i * 8);
}

static u8 capture_color(u32 color)
{
    return (u8)(((color >> 16) & 0xe0) | ((color >> 11) & 0x1c) | ((color >> 6) & 3));
}

static u32 capture_bmp(const u32 *pixels, int step, int *width, int *height)
{
    *width = ((int)screen_w + step - 1) / step;
    *height = ((int)screen_h + step - 1) / step;
    const int offset = 54 + 256 * 4;
    k_memset(file_buf, 0, offset);
    file_buf[0] = 'B'; file_buf[1] = 'M';
    bmp_word(file_buf + 10, offset);
    bmp_word(file_buf + 14, 40);
    bmp_word(file_buf + 18, *width);
    bmp_word(file_buf + 22, *height);
    file_buf[26] = 1; file_buf[28] = 8; file_buf[30] = 1;
    for (int i = 0; i < 256; i++) {
        u8 *entry = file_buf + 54 + i*4;
        entry[0] = (i & 3) * 255 / 3;
        entry[1] = ((i >> 2) & 7) * 255 / 7;
        entry[2] = (i >> 5) * 255 / 7;
    }
    u32 pos = offset;
    for (int y = *height - 1; y >= 0; y--) {
        const u32 *line = pixels + y*step*screen_w;
        for (int x = 0; x < *width;) {
            u8 value = capture_color(line[x*step]);
            int count = 1;
            while (count < 255 && x + count < *width && capture_color(line[(x + count)*step]) == value) count++;
            if (pos + 6 > FS_FILE_MAX) return 0;
            file_buf[pos++] = count; file_buf[pos++] = value;
            x += count;
        }
        file_buf[pos++] = 0; file_buf[pos++] = 0;
    }
    file_buf[pos++] = 0; file_buf[pos++] = 1;
    bmp_word(file_buf + 2, pos); bmp_word(file_buf + 34, pos - offset);
    return pos;
}

static void files_screenshot(int reveal)
{
    int dir = special_folder("/Screenshots");
    if (dir < 0) { term_println("Could not create /Screenshots."); return; }
    char path[64];
    for (int n = 1; n <= FS_MAX_NODES; n++) {
        str_copy(path, "/Screenshots/screen-", sizeof(path));
        append_u32(path, sizeof(path), n); append_str(path, sizeof(path), ".bmp");
        if (fs_resolve(path) < 0) break;
    }
    int width = 0, height = 0;
    u32 size = 0;
    const u32 *pixels = backbuffer;
    if (desktop_gpu) {
        if (!gpu_readback((u32 *)SHADOWBUFFER_ADDR, screen_w * screen_h)) {
            if (!gpu_active()) gpu_fallback();
            term_println("Could not read back the GPU display.");
            if (reveal) session_notice("Could not read back the GPU display.");
            return;
        }
        pixels = (const u32 *)SHADOWBUFFER_ADDR;
    }
    for (int step = 1; !size && step <= 16; step *= 2) size = capture_bmp(pixels, step, &width, &height);
    if (!size || fs_resolve(path) >= 0 || !fs_write_file(path, file_buf, size)) {
        term_println("Screenshot failed. Check free file slots.");
        if (reveal) session_notice("Screenshot failed. Check free file slots.");
        return;
    }
    char line[96] = "Saved ";
    append_str(line, sizeof(line), path); append_str(line, sizeof(line), " (");
    append_u32(line, sizeof(line), width); append_str(line, sizeof(line), "x");
    append_u32(line, sizeof(line), height); append_str(line, sizeof(line), ")");
    term_println(line);
    if (reveal) { files_show_folder(dir, fs_resolve(path)); open_app(APP_FILES); damage_all(); }
}
