/* WAV files (slice.h): RIFF chunks, `fmt ` before `data`, each padded to an even size. PCM only. */
#include "io/slice.h"
#include <string.h>
#include "defs.h"
#include "qbrt/qbrt.h"

enum { PCM = 1, EXTENSIBLE = 0xFFFE, FMT_BYTES = 16 };

static uint32_t le16(const uint8_t *const p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *const p) { return le16(p) | le16(p + 2) << 16; }

/* n bytes of h to p: false, fewer. */
static bool take(const PfilHandle h, void *const p, const uint32_t n)
{
    uint32_t got;

    return pfil_read(h, p, n, &got) == PFIL_OK && got == n;
}

uint16_t wav_slice(const PfilHandle h, SampleSlice *const s)
{
    uint8_t head[12], fmt[FMT_BYTES] = {0};
    bool formed = false;
    uint32_t at = sizeof head, end;

    if (pfil_seek(h, 0, PFIL_END, &end) != PFIL_OK || pfil_seek(h, 0, PFIL_SET, &at) != PFIL_OK ||
        !take(h, head, sizeof head) || memcmp(head, "RIFF", 4) || memcmp(head + 8, "WAVE", 4))
        return QB_BAD_FILE_MODE;
    at = sizeof head;
    while (take(h, head, 8)) {
        const uint32_t size = le32(head + 4);

        at += 8;
        if (!memcmp(head, "data", 4) && formed) {
            *s = (SampleSlice){at, size < end - at ? size : end - at, le32(fmt + 4), (uint8_t)le16(fmt + 14),
                               (uint8_t)le16(fmt + 2)};
            return size > end - at ? QB_PAST_END : 0;
        }
        if (!memcmp(head, "fmt ", 4)) {
            const uint32_t tag = size >= FMT_BYTES && take(h, fmt, FMT_BYTES) ? le16(fmt) : 0;
            const uint32_t bits = le16(fmt + 14), channels = le16(fmt + 2), rate = le32(fmt + 4);

            if ((tag != PCM && tag != EXTENSIBLE) || (bits != 8 && bits != 16) || (channels != 1 && channels != 2) ||
                !rate || rate > QBRT_SAMPLE_RATE_MOST)
                return QB_BAD_FILE_MODE;
            formed = true;
        }
        at += size + (size & 1);
        if (pfil_seek(h, (int32_t)at, PFIL_SET, &at) != PFIL_OK)
            break;
    }
    return QB_BAD_FILE_MODE;
}
