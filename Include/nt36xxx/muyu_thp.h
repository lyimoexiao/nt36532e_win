#pragma once

#define MUYU_FRAME_BYTES 5433
#define MUYU_COLUMNS 60
#define MUYU_ROWS 40
#define MUYU_CELLS (MUYU_COLUMNS * MUYU_ROWS)
#define MUYU_CONTACTS 10
#define MUYU_WIDTH 3200
#define MUYU_HEIGHT 2136

typedef struct {
    int version;
    int swapHalves;
    int horizontal[3];
    int vertical[3];
} MUYU_CALIBRATION;

static inline int MuyuAxis(const int axis[3], int horizontal, int vertical, int limit)
{
    long long value = (long long)axis[0] * horizontal + (long long)axis[1] * vertical + axis[2];
    value = (value + 32768) / 65536;
    return value < 0 ? 0 : (value > limit ? limit : (int)value);
}

static inline int MuyuValidCalibration(const MUYU_CALIBRATION *calibration)
{
    if (calibration->version != 1 || (unsigned)calibration->swapHalves > 1)
        return 0;
    for (int index = 0; index < 2; ++index) {
        if (calibration->horizontal[index] < -131072 || calibration->horizontal[index] > 131072 ||
            calibration->vertical[index] < -131072 || calibration->vertical[index] > 131072)
            return 0;
    }
    long long determinant = (long long)calibration->horizontal[0] * calibration->vertical[1] -
                            (long long)calibration->horizontal[1] * calibration->vertical[0];
    if (determinant < 0)
        determinant = -determinant;
    return determinant >= (1LL << 31) && determinant <= (1LL << 33) &&
        calibration->horizontal[2] >= -65536 * MUYU_WIDTH && calibration->horizontal[2] <= 2 * 65536 * MUYU_WIDTH &&
        calibration->vertical[2] >= -65536 * MUYU_HEIGHT && calibration->vertical[2] <= 2 * 65536 * MUYU_HEIGHT;
}

typedef struct {
    int horizontal;
    int vertical;
    int active;
    int stable;
    int missed;
    int weak;
} MUYU_POINT;

typedef struct {
    unsigned short pending[MUYU_CELLS];
    unsigned short weights[MUYU_CELLS];
    MUYU_POINT slots[MUYU_CONTACTS];
    MUYU_CALIBRATION calibration;
    unsigned bridged;
    unsigned continued;
} MUYU_MATRIX;

static inline int MuyuValidHeader(const unsigned char *frame, unsigned length)
{
    if (length != MUYU_FRAME_BYTES || frame[256] != 0xa5 || frame[257] != 0x61)
        return 0;
    for (unsigned offset = 260; offset < 268; ++offset) {
        if (offset == 262 || offset == 263)
            continue;
        if ((frame[offset] ^ frame[offset + 8]) != 255)
            return 0;
    }
    return 1;
}

static inline void MuyuTrack(MUYU_MATRIX *matrix, MUYU_POINT contacts[], unsigned count)
{
    unsigned reserved = 0, matched = 0;
    for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot)
        if (matrix->slots[slot].active)
            reserved |= 1U << slot;
    for (int weak = 0; weak <= 1; ++weak) {
        for (;;) {
            int best = weak ? 200 * 200 : 800 * 800;
            unsigned selected = MUYU_CONTACTS, nearest = count;
            for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot) {
                MUYU_POINT *previous = &matrix->slots[slot];
                if (!previous->active || (matched & (1U << slot)) || (weak && previous->weak >= 2))
                    continue;
                for (unsigned index = 0; index < count; ++index) {
                    if (!contacts[index].active || contacts[index].weak != weak)
                        continue;
                    int deltaX = contacts[index].horizontal - previous->horizontal;
                    int deltaY = contacts[index].vertical - previous->vertical;
                    int distance = deltaX * deltaX + deltaY * deltaY;
                    if (distance < best) {
                        selected = slot;
                        nearest = index;
                        best = distance;
                    }
                }
            }
            if (nearest == count)
                break;
            MUYU_POINT *previous = &matrix->slots[selected];
            MUYU_POINT *next = &contacts[nearest];
            int gain = best > 48 * 48 ? 4 : 3;
            previous->horizontal = ((4 - gain) * previous->horizontal + gain * next->horizontal + 2) / 4;
            previous->vertical = ((4 - gain) * previous->vertical + gain * next->vertical + 2) / 4;
            previous->stable = 1;
            previous->weak = weak ? previous->weak + 1 : 0;
            matrix->continued += weak;
            matrix->bridged += previous->missed;
            previous->missed = 0;
            matched |= 1U << selected;
            next->active = 0;
        }
    }
    unsigned freeSlot = 0, added = 0;
    for (unsigned index = 0; index < count; ++index) {
        if (!contacts[index].active || contacts[index].weak)
            continue;
        while (freeSlot < MUYU_CONTACTS && (reserved & (1U << freeSlot)))
            ++freeSlot;
        if (freeSlot < MUYU_CONTACTS) {
            matrix->slots[freeSlot++] = contacts[index];
            ++added;
        }
    }
    for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot) {
        if (!((reserved & ~matched) & (1U << slot)))
            continue;
        MUYU_POINT *previous = &matrix->slots[slot];
        if (matrix->calibration.version && !added && previous->stable && !previous->missed)
            previous->missed = 1;
        else
            previous->active = 0;
    }
}

static inline int MuyuDecode(MUYU_MATRIX *matrix, const unsigned char *frame, unsigned length)
{
    if (!MuyuValidHeader(frame, length))
        return 0;
    MUYU_POINT contacts[MUYU_CONTACTS] = {0};
    unsigned count = 0;
    for (unsigned cell = 0; cell < MUYU_CELLS; ++cell) {
        unsigned source = matrix->calibration.swapHalves ? (cell + MUYU_CELLS / 2) % MUYU_CELLS : cell;
        const unsigned char *sample = frame + 320 + source * 2;
        int level = (short)(sample[0] | (sample[1] << 8)) - 10000;
        matrix->weights[cell] = level >= 120 ? (unsigned short)(level - 60) : 0;
    }
    int follow = 0;
    for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot)
        follow |= matrix->slots[slot].active;
    unsigned scans = matrix->calibration.version && follow ? 2 : 1;
    for (unsigned scan = 0; scan < MUYU_CELLS * scans && count < MUYU_CONTACTS; ++scan) {
        unsigned seed = scan % MUYU_CELLS;
        int weak = scan >= MUYU_CELLS;
        if (matrix->weights[seed] < (weak ? 120 : 220))
            continue;
        unsigned head = 0, tail = 1;
        matrix->pending[0] = (unsigned short)seed;
        long long total = 0, horizontal = 0, vertical = 0;
        while (head < tail) {
            unsigned cell = matrix->pending[head++];
            int row = cell / MUYU_COLUMNS, column = cell % MUYU_COLUMNS;
            int weight = matrix->weights[cell] & 0x7fff;
            matrix->weights[cell] = 0;
            total += weight;
            horizontal += (2 * column + 1) * weight;
            vertical += (2 * row + 1) * weight;
            for (int scanRow = row - 1; scanRow <= row + 1; ++scanRow) {
                if (scanRow < 0 || scanRow >= MUYU_ROWS)
                    continue;
                for (int scanColumn = column - 1; scanColumn <= column + 1; ++scanColumn) {
                    if (scanColumn < 0 || scanColumn >= MUYU_COLUMNS)
                        continue;
                    unsigned next = scanRow * MUYU_COLUMNS + scanColumn;
                    if (!matrix->weights[next] || (matrix->weights[next] & 0x8000))
                        continue;
                    matrix->weights[next] |= 0x8000;
                    matrix->pending[tail++] = (unsigned short)next;
                }
            }
        }
        MUYU_POINT *contact = &contacts[count++];
        int rawX = (int)(horizontal * MUYU_WIDTH / (2 * MUYU_COLUMNS * total));
        int rawY = MUYU_HEIGHT - (int)(vertical * MUYU_HEIGHT / (2 * MUYU_ROWS * total));
        contact->horizontal = matrix->calibration.version ?
            MuyuAxis(matrix->calibration.horizontal, rawX, rawY, MUYU_WIDTH) : rawX;
        contact->vertical = matrix->calibration.version ?
            MuyuAxis(matrix->calibration.vertical, rawX, rawY, MUYU_HEIGHT) : rawY;
        contact->active = 1;
        contact->weak = weak;
    }
    MuyuTrack(matrix, contacts, count);
    return 1;
}
