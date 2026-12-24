// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ramimage.h"

#include <algorithm>

namespace properprobe {
namespace {

constexpr uint32_t RamLimit = 0x200000; // more than any chip here has

struct Piece {
    uint32_t address;
    std::vector<uint8_t> data;
};
using File = std::vector<uint8_t>;

[[noreturn]] void damaged(const char *text) { throw ImageError(ImageError::Damaged, text); }

uint32_t number(const File &f, size_t at, size_t bytes)
{
    if (at > f.size() || bytes > f.size() - at)
        damaged("the file ends too early");
    uint32_t v = 0;
    for (size_t i = 0; i < bytes; ++i)
        v |= uint32_t(f[at + i]) << (8 * i);
    return v;
}

std::vector<Piece> readElf(const File &f)
{
    if (number(f, 4, 1) != 1 || number(f, 5, 1) != 1 || number(f, 18, 2) != 40)
        damaged("not a 32 bit ARM program");
    if (number(f, 16, 2) != 2)
        damaged("not a linked program");
    const size_t table = number(f, 28, 4), step = number(f, 42, 2), count = number(f, 44, 2);
    if (step < 32)
        damaged("no program headers");
    std::vector<Piece> out;
    for (size_t i = 0; i < count; ++i) {
        const size_t h = table + i * step;
        const size_t at = number(f, h + 4, 4), size = number(f, h + 16, 4);
        if (number(f, h, 4) != 1 || size == 0) // PT_LOAD
            continue;
        if (at > f.size() || size > f.size() - at)
            damaged("the file ends too early");
        out.push_back({number(f, h + 12, 4), File(f.begin() + long(at), f.begin() + long(at + size))});
    }
    return out;
}

int digit(uint8_t c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

std::vector<Piece> readHex(const File &f)
{
    std::vector<Piece> out;
    uint32_t upper = 0;
    for (size_t i = 0; i < f.size();) {
        if (f[i] == '\r' || f[i] == '\n') {
            ++i;
            continue;
        }
        if (f[i++] != ':')
            damaged("a line does not start with a colon");
        File line;
        uint8_t sum = 0;
        for (; i + 1 < f.size() && digit(f[i]) >= 0; i += 2) {
            if (digit(f[i + 1]) < 0)
                damaged("unexpected character");
            line.push_back(uint8_t(digit(f[i]) << 4 | digit(f[i + 1])));
            sum = uint8_t(sum + line.back());
        }
        if (line.size() < 5 || line.size() != size_t(line[0]) + 5 || sum != 0)
            damaged("wrong checksum or length");
        const uint32_t low = uint32_t(line[1]) << 8 | line[2];
        const auto value = [&] {
            if (line[0] != 2)
                damaged("wrong address record");
            return uint32_t(line[4]) << 8 | line[5];
        };
        switch (line[3]) {
        case 0: {
            const uint32_t at = upper + low;
            if (out.empty() || out.back().address + out.back().data.size() != at)
                out.push_back({at, {}});
            out.back().data.insert(out.back().data.end(), line.begin() + 4, line.end() - 1);
            break;
        }
        case 1:
            return out;
        case 2:
            upper = value() << 4;
            break;
        case 4:
            upper = value() << 16;
            break;
        case 3:
        case 5:
            break; // start address, the vector table has it too
        default:
            damaged("unknown record");
        }
    }
    damaged("the end is missing");
}

} // namespace

RamImage parseRamImage(const File &file)
{
    RamImage image;
    std::vector<Piece> pieces;
    if (file.size() >= 4 && file[0] == 0x7f && file[1] == 'E' && file[2] == 'L' && file[3] == 'F') {
        image.format = "ELF";
        pieces = readElf(file);
    } else if (!file.empty() && file[0] == ':') {
        image.format = "HEX";
        pieces = readHex(file);
    } else {
        image.format = "BIN";
        pieces = {{RamStart, file}};
    }
    pieces.erase(std::remove_if(pieces.begin(), pieces.end(), [](const Piece &p) { return p.data.empty(); }), pieces.end());
    if (pieces.empty())
        damaged("the file is empty");

    uint32_t first = 0xffffffff, last = 0;
    for (const Piece &p : pieces) {
        if (p.address >= 0x08000000 && p.address < 0x10000000)
            throw ImageError(ImageError::Flash, "built for flash");
        if (p.address < RamStart || p.address - RamStart >= RamLimit)
            throw ImageError(ImageError::Elsewhere, "needs memory outside the RAM");
        if (p.data.size() > RamLimit)
            throw ImageError(ImageError::TooLarge, "too large");
        first = std::min(first, p.address);
        last = std::max(last, uint32_t(p.address + p.data.size()));
    }
    if (first % 4)
        throw ImageError(ImageError::Vectors, "the program is not aligned");
    image.base = first;
    image.words.assign((last - first + 3) / 4, 0);
    for (const Piece &p : pieces)
        for (size_t i = 0; i < p.data.size(); ++i) {
            const size_t at = p.address - first + i;
            uint32_t &w = image.words[at / 4];
            w = (w & ~(0xffu << (at % 4 * 8))) | uint32_t(p.data[i]) << (at % 4 * 8);
        }

    if (image.words.size() < 2)
        throw ImageError(ImageError::Vectors, "no vector table");
    const uint32_t entry = image.entry(), stack = image.stack();
    if (entry >= 0x08000000 && entry < 0x10000000)
        throw ImageError(ImageError::Flash, "built for flash");
    // The table of an STM32F1 has to start at a multiple of 512.
    if (first % 512 || !(entry & 1) || entry < first + 8 || entry >= last || stack % 4 || stack <= first || stack > RamStart + RamLimit)
        throw ImageError(ImageError::Vectors, "no usable vector table");
    return image;
}

void checkFits(const RamImage &image, size_t ramBytes)
{
    const uint64_t end = uint64_t(RamStart) + ramBytes;
    if (image.base + uint64_t(image.size()) > end || image.stack() > end)
        throw ImageError(ImageError::TooLarge, "needs more RAM than the chip has");
}

} // namespace properprobe
