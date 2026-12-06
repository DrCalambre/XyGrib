#ifndef GRIBBYTES_H
#define GRIBBYTES_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

// Byte-level helpers shared by the code that rewrites GRIB2 messages
// (GribCropper, IconRegrid). GRIB2 signed integers use sign and magnitude.
namespace GribBytes {

typedef std::vector<unsigned char> Bytes;

inline uint32_t getU16(const unsigned char *p)
{
    return (uint32_t(p[0]) << 8) | p[1];
}

inline uint32_t getU32(const unsigned char *p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16)
         | (uint32_t(p[2]) << 8) | p[3];
}

inline uint64_t getU64(const unsigned char *p)
{
    return (uint64_t(getU32(p)) << 32) | getU32(p + 4);
}

inline void putU32(unsigned char *p, uint32_t v)
{
    p[0] = (v >> 24) & 0xFF;
    p[1] = (v >> 16) & 0xFF;
    p[2] = (v >> 8) & 0xFF;
    p[3] = v & 0xFF;
}

inline void putU64(unsigned char *p, uint64_t v)
{
    putU32(p, uint32_t(v >> 32));
    putU32(p + 4, uint32_t(v & 0xFFFFFFFFu));
}

inline int64_t getS32(const unsigned char *p)
{
    uint32_t v = getU32(p);
    int64_t m = v & 0x7FFFFFFFu;
    return (v & 0x80000000u) ? -m : m;
}

inline void putS32(unsigned char *p, int64_t v)
{
    uint32_t m = uint32_t(v < 0 ? -v : v) & 0x7FFFFFFFu;
    if (v < 0)
        m |= 0x80000000u;
    putU32(p, m);
}

struct Section {
    const unsigned char *p;
    size_t len;
};

inline void appendSection(Bytes &out, const unsigned char *p, size_t len)
{
    out.insert(out.end(), p, p + len);
}

inline void appendSection(Bytes &out, const Bytes &s)
{
    out.insert(out.end(), s.begin(), s.end());
}

// Sets the 4-byte section length at the start of s.
inline void setSectionLength(Bytes &s)
{
    putU32(s.data(), uint32_t(s.size()));
}

// Splits one GRIB2 message into its sections 1 to 7 (section 2 is optional,
// each section appears at most once). Returns false for any other layout.
inline bool splitSections(const unsigned char *msg, size_t msgLen, Section sec[8])
{
    for (int k = 0; k < 8; k++) {
        sec[k].p = nullptr;
        sec[k].len = 0;
    }
    size_t pos = 16;
    while (pos + 4 <= msgLen) {
        if (memcmp(msg + pos, "7777", 4) == 0)
            break;
        if (pos + 5 > msgLen)
            return false;
        size_t len = getU32(msg + pos);
        int num = msg[pos + 4];
        if (len < 5 || pos + len > msgLen || num < 1 || num > 7
                || sec[num].p != nullptr)
            return false;
        sec[num].p = msg + pos;
        sec[num].len = len;
        pos += len;
    }
    if (pos + 4 != msgLen || memcmp(msg + pos, "7777", 4) != 0)
        return false;
    for (int k = 1; k <= 7; k++) {
        if (k != 2 && sec[k].p == nullptr)
            return false;
    }
    return true;
}

}  // namespace GribBytes

#endif
