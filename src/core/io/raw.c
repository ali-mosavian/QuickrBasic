/* Raw frames (slice.h): a slice of any file, its format as given. */
#include "io/slice.h"
#include "defs.h"
#include "qbrt/qbrt.h"

uint16_t raw_slice(const PfilHandle h, const SampleSlice *const s)
{
    uint32_t end;

    if ((s->bits != 8 && s->bits != 16) || (s->channels != 1 && s->channels != 2) || !s->rate ||
        s->rate > QBRT_SAMPLE_RATE_MOST || !s->bytes)
        return E_IQ;
    if (pfil_seek(h, 0, PFIL_END, &end) != PFIL_OK || s->offset > end || s->bytes > end - s->offset)
        return QB_PAST_END;
    return 0;
}
