#pragma once

#define MUYU_FRAME_BYTES 5433
#define MUYU_PAYLOAD_OFFSET (256U + 20U)
#define MUYU_SHORT_BYTES (MUYU_PAYLOAD_OFFSET + 4U * 0x4bfU)
#define MUYU_SHORT_CONFIRM 8U
#define MUYU_COLUMNS 60
#define MUYU_ROWS 40
#define MUYU_CELLS (MUYU_COLUMNS * MUYU_ROWS)
#define MUYU_CONTACTS 10
#define MUYU_WIDTH 3200
#define MUYU_HEIGHT 2136
#define MUYU_CALIBRATION_VERSION 2
#define MUYU_STALE_US 150000U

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
    unsigned elapsedUs;
    unsigned fastMatches;
    unsigned replacements;
    unsigned lastChangeUs;
    unsigned lastChangeDistance2;
    unsigned emptyLifts;
    unsigned gapMatches;
    unsigned onsetRecoveries;
    unsigned lastChangeFlags;
    unsigned lastChangeStep2;
} MUYU_MATRIX;

static inline int MuyuShortTouch(const unsigned char *frame)
{
    return frame[264] == 0xbf && frame[265] == 4 && !frame[266] && !frame[267] && frame[312] == 3;
}

static inline int MuyuValidHeader(const unsigned char *frame, unsigned length)
{
    if (!frame || (length != MUYU_FRAME_BYTES && length != MUYU_SHORT_BYTES) ||
        frame[256] != 0xa5 || frame[257] != 0x61)
        return 0;
    unsigned words = frame[264] | ((unsigned)frame[265] << 8) |
        ((unsigned)frame[266] << 16) | ((unsigned)frame[267] << 24);
    if ((words != 0x4bfU && words != 0x509U) || words > (length - MUYU_PAYLOAD_OFFSET) / 4U)
        return 0;
    for (unsigned offset = 260; offset < 268; ++offset) {
        if (offset == 262 || offset == 263)
            continue;
        if ((frame[offset] ^ frame[offset + 8]) != 255)
            return 0;
    }
    return length == MUYU_FRAME_BYTES || MuyuShortTouch(frame);
}

static inline int MuyuHasPenPacket(const unsigned char *frame)
{
    return frame[256 + 56] == 0x1d;
}

static inline int MuyuDistanceSquared(int deltaX, int deltaY)
{
    return deltaX * deltaX + deltaY * deltaY;
}

enum { MuyuNoMatch = 100000000 };

static inline int MuyuMatchCost(const MUYU_POINT *previous, const MUYU_POINT *next,
                                unsigned dropped, int sameCount)
{
    int deltaX = next->horizontal - previous->horizontal;
    int deltaY = next->vertical - previous->vertical;
    int distance = MuyuDistanceSquared(deltaX, deltaY);
    if (next->weak)
        return distance < 200 * 200 ? distance : MuyuNoMatch;
    unsigned gap = dropped + previous->missed;
    if (!previous->stable || previous->weak || gap > 1 || (!previous->stepX && !previous->stepY))
        return distance < 800 * 800 ? distance : MuyuNoMatch;
    int frames = gap ? 2 : 1;
    int residual = MuyuDistanceSquared(deltaX - frames * previous->stepX, deltaY - frames * previous->stepY);
    if (distance >= 800 * 800 &&
        (!sameCount || residual >= 160 * 160 || distance >= (gap ? 1600 * 1600 : 960 * 960)))
        return MuyuNoMatch;
    return residual + distance / 64;
}

static inline int MuyuSingleMatch(const MUYU_POINT *previous, const MUYU_POINT *next,
                                  unsigned dropped, unsigned elapsedUs)
{
    if (elapsedUs > MUYU_STALE_US)
        return MuyuNoMatch;
    int cost = MuyuMatchCost(previous, next, dropped, 1);
    unsigned gap = dropped + previous->missed;
    if (cost != MuyuNoMatch || !elapsedUs || gap > 1)
        return cost;

    int deltaX = next->horizontal - previous->horizontal;
    int deltaY = next->vertical - previous->vertical;
    int distance = MuyuDistanceSquared(deltaX, deltaY);
    int step = MuyuDistanceSquared(previous->stepX, previous->stepY);
    int limit = (int)((elapsedUs * 30 + 999) / 1000);
    int maximum = gap ? 2240 : 1440;
    if (limit > maximum)
        limit = maximum;
    if (distance > limit * limit)
        return MuyuNoMatch;
    long long forward = deltaX * previous->stepX + deltaY * previous->stepY;
    long long side = deltaX * previous->stepY - deltaY * previous->stepX;
    if (side < 0)
        side = -side;
    if (next->weak && previous->stable && !previous->weak && elapsedUs <= 120000) {
        if ((gap || elapsedUs >= 75000) && step >= 80 * 80 && distance <= 864 * 864) {
            int residual = MuyuDistanceSquared(deltaX - 2 * previous->stepX, deltaY - 2 * previous->stepY);
            if (residual <= 160 * 160 && residual <= step / 4)
                return distance;
        }
        if (!gap && step >= 48 * 48 && distance <= 480 * 480 &&
            forward > 0 && 3 * side * side <= forward * forward)
            return distance;
    }
    if (!next->weak && elapsedUs <= 120000) {
        int radius = (int)(elapsedUs * (gap ? 12 : 20) / 1000);
        int cap = gap ? 960 : 864;
        if (previous->missed && !dropped && !previous->stable && !previous->weak && !step)
            cap = 1024;
        if (radius > cap)
            radius = cap;
        if (distance <= radius * radius)
            return distance;
    }
    if (!previous->stable || step < 80 * 80)
        return gap || previous->weak || next->weak ? MuyuNoMatch : distance;

    int halfCell = (MUYU_WIDTH + MUYU_COLUMNS) / (2 * MUYU_COLUMNS);
    if (!next->weak && !previous->weak && forward < 0 &&
        distance <= (gap ? 1056 * 1056 : 960 * 960) &&
        MuyuDistanceSquared(deltaX + previous->stepX, deltaY + previous->stepY) <= 4 * halfCell * halfCell)
        return distance;
    long long excess = side * (gap ? 2 : 1) - forward;
    if (forward <= 0 || (excess > 0 && (next->weak || excess * excess > (long long)halfCell * halfCell * step)))
        return MuyuNoMatch;
    if (next->weak) {
        int error = MuyuDistanceSquared(deltaX - previous->stepX, deltaY - previous->stepY);
        if (gap || error > step / 4)
            return MuyuNoMatch;
    } else if (gap && (previous->weak || (distance > (1344 + halfCell) * (1344 + halfCell) && distance > 8 * step))) {
        return MuyuNoMatch;
    }
    return distance;
}

static inline void MuyuAssign(int costs[][MUYU_CONTACTS], unsigned size, unsigned owners[])
{
    int rowCost[MUYU_CONTACTS + 1] = {0}, columnCost[MUYU_CONTACTS + 1] = {0};
    for (unsigned row = 1; row <= size; ++row) {
        unsigned path[MUYU_CONTACTS + 1], used = 0, column = 0;
        int minimum[MUYU_CONTACTS + 1];
        owners[0] = row;
        for (unsigned index = 1; index <= size; ++index)
            minimum[index] = 2 * MuyuNoMatch;
        do {
            used |= 1U << column;
            unsigned current = owners[column], next = 0;
            int delta = 2 * MuyuNoMatch;
            for (unsigned index = 1; index <= size; ++index) {
                if (used & (1U << index))
                    continue;
                int reduced = costs[current - 1][index - 1] - rowCost[current] - columnCost[index];
                if (reduced < minimum[index]) {
                    minimum[index] = reduced;
                    path[index] = column;
                }
                if (minimum[index] < delta) {
                    delta = minimum[index];
                    next = index;
                }
            }
            for (unsigned index = 0; index <= size; ++index) {
                if (used & (1U << index)) {
                    rowCost[owners[index]] += delta;
                    columnCost[index] -= delta;
                } else {
                    minimum[index] -= delta;
                }
            }
            column = next;
        } while (owners[column]);
        do {
            unsigned prior = path[column];
            owners[column] = owners[prior];
            column = prior;
        } while (column);
    }
}

static inline void MuyuTrack(MUYU_MATRIX *matrix, MUYU_POINT contacts[], unsigned count, unsigned dropped)
{
    unsigned reserved = 0, matched = 0;
    for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot)
        if (matrix->slots[slot].active)
            reserved |= 1U << slot;
    int single = count == 1 && reserved && !(reserved & (reserved - 1));
    for (int weak = 0; weak <= 1 && count && matched != reserved; ++weak) {
        unsigned slots[MUYU_CONTACTS], candidates[MUYU_CONTACTS], rows = 0, columns = 0;
        for (unsigned index = 0; index < count; ++index)
            if (contacts[index].active && contacts[index].weak == weak)
                candidates[columns++] = index;
        if (!columns)
            continue;
        for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot)
            if (((reserved & ~matched) & (1U << slot)) && (!weak || matrix->slots[slot].weak < 2))
                slots[rows++] = slot;
        if (!rows)
            continue;
        unsigned size = rows > columns ? rows : columns;
        int costs[MUYU_CONTACTS][MUYU_CONTACTS];
        unsigned owners[MUYU_CONTACTS + 1] = {0};
        if (single) {
            costs[0][0] = MuyuSingleMatch(&matrix->slots[slots[0]], &contacts[candidates[0]],
                                          dropped, matrix->elapsedUs);
        } else {
            for (unsigned row = 0; row < size; ++row)
                for (unsigned column = 0; column < size; ++column)
                    costs[row][column] = row < rows && column < columns ?
                        MuyuMatchCost(&matrix->slots[slots[row]], &contacts[candidates[column]],
                                      dropped, rows == columns && columns == count) : MuyuNoMatch;
        }
        if (size == 1)
            owners[1] = 1;
        else
            MuyuAssign(costs, size, owners);
        for (unsigned column = 0; column < columns; ++column) {
            unsigned row = owners[column + 1] - 1;
            if (costs[row][column] == MuyuNoMatch)
                continue;
            unsigned selected = slots[row];
            MUYU_POINT *previous = &matrix->slots[selected];
            MUYU_POINT *next = &contacts[candidates[column]];
            int deltaX = next->horizontal - previous->horizontal;
            int deltaY = next->vertical - previous->vertical;
            int best = MuyuDistanceSquared(deltaX, deltaY);
            if (single && best >= 800 * 800)
                ++matrix->fastMatches;
            if (single && dropped + previous->missed == 1) {
                ++matrix->gapMatches;
                if (!previous->stable)
                    ++matrix->onsetRecoveries;
            }
            int uninterrupted = !weak && !previous->weak && !dropped && !previous->missed;
            int resumed = !weak && !previous->weak && previous->stable && dropped + previous->missed == 1 &&
                MuyuDistanceSquared(deltaX - 2 * previous->stepX, deltaY - 2 * previous->stepY) < 160 * 160;
            int frames = resumed ? 2 : 1;
            int moving = (uninterrupted || (single && resumed)) && best >= frames * frames * 8 * 8 &&
                MuyuDistanceSquared(deltaX - frames * previous->stepX, deltaY - frames * previous->stepY) <= best / 4;
            int gain = best > 48 * 48 || moving ? 4 : 3;
            if (uninterrupted && previous->stable && best <= 2 * 2)
                gain = 0;
            int follow = single && !dropped && !previous->missed && (!weak || best >= 200 * 200);
            int recovered = single && dropped + previous->missed == 1 && best >= 800 * 800;
            int divisor = (uninterrupted || follow) && gain ? 1 : (resumed || recovered ? 2 : 0);
            previous->stepX = divisor ? deltaX / divisor : 0;
            previous->stepY = divisor ? deltaY / divisor : 0;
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
        int onset = !count && !(reserved & (reserved - 1)) && !dropped &&
            matrix->elapsedUs && matrix->elapsedUs <= 75000;
        if (!added && (previous->stable || onset) && !previous->missed) {
            previous->missed = 1;
            if (dropped)
                previous->stepX = previous->stepY = 0;
        } else {
            if (added && single) {
                ++matrix->replacements;
                matrix->lastChangeUs = matrix->elapsedUs;
                matrix->lastChangeDistance2 = MuyuDistanceSquared(contacts[0].horizontal - previous->horizontal,
                                                                  contacts[0].vertical - previous->vertical);
                matrix->lastChangeStep2 = MuyuDistanceSquared(previous->stepX, previous->stepY);
                matrix->lastChangeFlags = dropped | (previous->missed ? 4U : 0U) |
                    (previous->stable ? 8U : 0U) | (previous->weak ? 16U : 0U);
            }
            if (!count)
                ++matrix->emptyLifts;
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
