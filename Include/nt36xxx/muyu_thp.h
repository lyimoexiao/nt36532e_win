#pragma once

#define MUYU_FRAME_BYTES 5433
#define MUYU_COLUMNS 60
#define MUYU_ROWS 40
#define MUYU_CELLS (MUYU_COLUMNS * MUYU_ROWS)
#define MUYU_CONTACTS 10
#define MUYU_WIDTH 3200
#define MUYU_HEIGHT 2136
#define MUYU_CALIBRATION_VERSION 2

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
    if (!(calibration->version == 1 && calibration->swapHalves == 1) &&
        !(calibration->version == MUYU_CALIBRATION_VERSION && calibration->swapHalves == 0))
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
    int stepX;
    int stepY;
} MUYU_POINT;

typedef struct {
    unsigned short pending[MUYU_CELLS];
    unsigned short weights[MUYU_CELLS];
    MUYU_POINT slots[MUYU_CONTACTS];
    MUYU_CALIBRATION calibration;
    unsigned hidSlots;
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

static inline int MuyuHasPenPacket(const unsigned char *frame)
{
    return frame[256 + 56] == 0x1d;
}

static inline int MuyuDistanceSquared(int deltaX, int deltaY)
{
    return deltaX * deltaX + deltaY * deltaY;
}

static inline void MuyuTrack(MUYU_MATRIX *matrix, MUYU_POINT contacts[], unsigned count, unsigned dropped)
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
                    int distance = MuyuDistanceSquared(deltaX, deltaY);
                    int resume = !weak && distance >= 800 * 800 && distance < 1600 * 1600 &&
                        count == 1 && reserved == (1U << slot) && previous->stable && !previous->weak &&
                        dropped + previous->missed == 1 &&
                        MuyuDistanceSquared(deltaX - 2 * previous->stepX, deltaY - 2 * previous->stepY) < 160 * 160;
                    if (distance < best || resume) {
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
            int deltaX = next->horizontal - previous->horizontal;
            int deltaY = next->vertical - previous->vertical;
            int uninterrupted = !weak && !previous->weak && !dropped && !previous->missed;
            int moving = uninterrupted && best >= 8 * 8 &&
                MuyuDistanceSquared(deltaX - previous->stepX, deltaY - previous->stepY) <= best / 4;
            int gain = best > 48 * 48 || moving ? 4 : 3;
            previous->stepX = uninterrupted ? deltaX : 0;
            previous->stepY = uninterrupted ? deltaY : 0;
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
    unsigned unavailable = reserved | matrix->hidSlots;
    for (unsigned index = 0; index < count; ++index) {
        if (!contacts[index].active || contacts[index].weak)
            continue;
        while (freeSlot < MUYU_CONTACTS && (unavailable & (1U << freeSlot)))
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
        if (!added && previous->stable && !previous->missed) {
            previous->missed = 1;
            if (dropped)
                previous->stepX = previous->stepY = 0;
        } else {
            previous->active = 0;
        }
    }
}

static inline void MuyuDecodeValid(MUYU_MATRIX *matrix, const unsigned char *frame, unsigned dropped)
{
    MUYU_POINT contacts[MUYU_CONTACTS] = {0};
    unsigned count = 0;
    unsigned first = 0, end = 0;
    for (unsigned row = 0; row < MUYU_ROWS; ++row) {
        unsigned sourceRow = (row + MUYU_ROWS / 2) % MUYU_ROWS;
        const unsigned char *samples = frame + 320 + sourceRow * MUYU_COLUMNS * 2;
        unsigned short peak = 0;
        for (unsigned column = 0; column < MUYU_COLUMNS; ++column) {
            const unsigned char *sample = samples + column * 2;
            int level = (short)(sample[0] | (sample[1] << 8)) - 10000;
            unsigned short weight = level >= 120 ? (unsigned short)(level - 60) : 0;
            matrix->weights[row * MUYU_COLUMNS + column] = weight;
            if (weight > peak)
                peak = weight;
        }
        if (peak >= 120) {
            if (!end)
                first = row * MUYU_COLUMNS;
            end = (row + 1) * MUYU_COLUMNS;
        }
    }
    int follow = 0;
    for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot)
        follow |= matrix->slots[slot].active;
    unsigned scans = follow ? 2 : 1;
    unsigned span = end - first;
    for (unsigned scan = 0; scan < span * scans && count < MUYU_CONTACTS; ++scan) {
        int weak = scan >= span;
        unsigned seed = first + (weak ? scan - span : scan);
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
    MuyuTrack(matrix, contacts, count, dropped);
}

static inline int MuyuDecode(MUYU_MATRIX *matrix, const unsigned char *frame, unsigned length)
{
    if (!MuyuValidHeader(frame, length) || MuyuHasPenPacket(frame))
        return 0;
    MuyuDecodeValid(matrix, frame, 0);
    return 1;
}
