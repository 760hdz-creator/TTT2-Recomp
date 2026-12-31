/*
 * oodle.c as a program of its own, for computers whose processor is not an x86-64 one: Tekken 8's decompressor is
 * x86-64 code, so there this program runs in the translator such a computer runs Steam's games with, and the importer
 * hands it the blocks (tekken8/translated.py starts it). It needs no C library (oodle_alone.h).
 *
 * usage: oodle_helper EXE
 * Little-endian on both sides. It first writes a u32 length and that many bytes of text: none once the
 * decompressor is ready, else why not, and ends. Then, until its input ends, for each block:
 *   in:  u32 compressed size, u32 size, the compressed bytes
 *   out: i32 result of oodle8_decompress; the block's bytes when that is the size, else u32 length and text: why
 */
#define OODLE8_ALONE
#include "oodle.c"

#define LARGEST (64u << 20) /* a container's blocks are far smaller */
#define SPARE 64u           /* Oodle writes a little past a block's end */

typedef struct { uint8_t *at; size_t size; } Room;

static int grow(Room *room, size_t size) {
    if (size <= room->size) return 1;
    size = (size + 0xfffff) & ~(size_t)0xfffff;
    if (room->at) munmap(room->at, room->size);
    room->size = 0;
    room->at = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (room->at == MAP_FAILED) return room->at = NULL, 0;
    room->size = size;
    return 1;
}
static int get(uint8_t *at, size_t n) {
    while (n) {
        const ssize_t got = read(0, at, n);
        if (got <= 0) return 0;
        at += got;
        n -= (size_t)got;
    }
    return 1;
}
static int put(const uint8_t *at, size_t n) {
    while (n) {
        const ssize_t done = write(1, at, n);
        if (done <= 0) return 0;
        at += done;
        n -= (size_t)done;
    }
    return 1;
}
/* `result` (when there is one) and the text with its length, in one piece */
static int put_text(const int32_t *result, const char *text) {
    uint8_t out[8 + sizeof g_error];
    const uint32_t n = (uint32_t)strlen(text);
    size_t size = 0;
    if (result) memcpy(out, result, 4), size = 4;
    memcpy(out + size, &n, 4);
    memcpy(out + size + 4, text, n);
    return put(out, size + 4 + n);
}

int main(int argc, char **argv) {
    char error[sizeof g_error] = "";
    Room in = {0}, out = {0};
    uint32_t sizes[2];
    if (argc != 2) {
        static const char usage[] = "usage: oodle_helper EXE\n";
        write(2, usage, sizeof usage - 1);
        return 2;
    }
    if (oodle8_open(argv[1], error, sizeof error) != 0) return put_text(NULL, error[0] ? error : "unknown reason"), 1;
    if (!put_text(NULL, "")) return 1;
    while (get((uint8_t *)sizes, sizeof sizes)) {
        int32_t result;
        if (sizes[0] > LARGEST || sizes[1] > LARGEST || !grow(&in, sizes[0]) || !grow(&out, 4 + sizes[1] + SPARE) ||
            !get(in.at, sizes[0]))
            return 1;
        /* (the block starts 4 bytes in, so that it leaves in one piece with its result) */
        result = (int32_t)oodle8_decompress(in.at, sizes[0], out.at + 4, sizes[1]);
        memcpy(out.at, &result, 4);
        if (result == (int32_t)sizes[1] ? !put(out.at, 4 + (size_t)sizes[1]) : !put_text(&result, g_error)) return 1;
    }
    return 0;
}
