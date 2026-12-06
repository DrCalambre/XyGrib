#include "IconRegrid.h"
#include "GribBytes.h"

#include <libaec.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

using namespace GribBytes;

namespace {

//---------------------------------------------------------------------
// Target grid: the regular ICON-EU grid published by DWD until 2026-12
//---------------------------------------------------------------------
const int NI = 1377;
const int NJ = 657;
const double LA1_DEG = 29.5;     // first row, scanning mode 64 (south to north)
const double LO1_DEG = -23.5;
const double STEP_DEG = 0.0625;

// Native grid message: section 3 (template 3.101) is 35 bytes long and ends
// with the 16-byte uuid of the horizontal grid.
const size_t NATIVE_S3_LEN = 35;
const size_t NATIVE_S3_UUID = 19;

// Plane used to find neighbours: Lambert azimuthal equal-area (km)
const double PI = 3.14159265358979323846;
const double EARTH_RADIUS_KM = 6371.229;
const double CENTER_LAT = 48.0;
const double CENTER_LON = 20.0;
const double CELL_KM = 16.0;     // bucket size of the neighbour search
const int NEIGHBOURS = 8;

void setError(QString *error, const char *msg)
{
    if (error)
        *error = QString::fromLatin1(msg);
}

// Section 3 of the regular grid, as DWD wrote it (72 bytes)
Bytes regularSection3()
{
    Bytes s(72, 0);
    putU32(&s[0], 72);
    s[4] = 3;
    putU32(&s[6], uint32_t(NI) * uint32_t(NJ));
    s[14] = 6;                              // sphere of radius 6371229 m
    for (int k = 15; k < 30; k++)
        s[k] = 0xFF;                        // radius and axes: missing
    putU32(&s[30], uint32_t(NI));
    putU32(&s[34], uint32_t(NJ));
    putU32(&s[38], 0);                      // basic angle
    putU32(&s[42], 0xFFFFFFFFu);            // subdivisions: missing
    putS32(&s[46], 29500000);               // La1
    putS32(&s[50], 336500000);              // Lo1 (23.5 W)
    s[54] = 0x30;                           // resolution and component flags
    putS32(&s[55], 70500000);               // La2
    putS32(&s[59], 62500000);               // Lo2
    putU32(&s[63], 62500);                  // Di
    putU32(&s[67], 62500);                  // Dj
    s[71] = 64;                             // scanning mode
    return s;
}

bool parseMessage(const QByteArray &data, Section sec[8])
{
    const unsigned char *msg =
        reinterpret_cast<const unsigned char *>(data.constData());
    const size_t len = size_t(data.size());
    if (len < 20 || memcmp(msg, "GRIB", 4) != 0 || msg[7] != 2)
        return false;
    if (getU64(msg + 8) != len)
        return false;
    return splitSections(msg, len, sec);
}

//---------------------------------------------------------------------
// CCSDS (5.42) packing
//---------------------------------------------------------------------
struct Packing {
    uint32_t n;
    int nbits;
    double ref;
    int e, d;
    unsigned int flags, block, rsi;
    int bps;                // bytes per sample handed to libaec
};

double readFloat(const unsigned char *p)
{
    uint32_t v = getU32(p);
    float f;
    memcpy(&f, &v, 4);
    return double(f);
}

int readSignMagnitude16(const unsigned char *p)
{
    int v = int(getU16(p));
    return (v & 0x8000) ? -(v & 0x7FFF) : v;
}

// Section 5 (template 5.42) and section 6 (no bitmap)
bool readPacking(const Section &s5, const Section &s6, Packing &pk)
{
    if (!s5.p || !s6.p || s5.len < 25 || s6.len < 6)
        return false;
    if (getU16(s5.p + 9) != 42 || s6.p[5] != 255)
        return false;
    pk.n = getU32(s5.p + 5);
    pk.ref = readFloat(s5.p + 11);
    pk.e = readSignMagnitude16(s5.p + 15);
    pk.d = readSignMagnitude16(s5.p + 17);
    pk.nbits = s5.p[19];
    pk.flags = s5.p[21];
    pk.block = s5.p[22];
    pk.rsi = getU16(s5.p + 23);
    if (pk.nbits > 32 || (pk.flags & AEC_DATA_SIGNED))
        return false;
    pk.bps = pk.nbits <= 8 ? 1 : pk.nbits <= 16 ? 2
           : pk.nbits <= 24 ? ((pk.flags & AEC_DATA_3BYTE) ? 3 : 4) : 4;
    return true;
}

uint32_t readSample(const unsigned char *p, int bps, bool msb)
{
    uint32_t v = 0;
    if (msb) {
        for (int k = 0; k < bps; k++)
            v = (v << 8) | p[k];
    } else {
        for (int k = bps - 1; k >= 0; k--)
            v = (v << 8) | p[k];
    }
    return v;
}

void writeSample(unsigned char *p, int bps, bool msb, uint32_t v)
{
    if (msb) {
        for (int k = bps - 1; k >= 0; k--) {
            p[k] = v & 0xFF;
            v >>= 8;
        }
    } else {
        for (int k = 0; k < bps; k++) {
            p[k] = v & 0xFF;
            v >>= 8;
        }
    }
}

bool decodeSamples(const Section &s7, const Packing &pk, std::vector<uint32_t> &x)
{
    x.assign(pk.n, 0);
    if (pk.nbits == 0)
        return true;
    if (!s7.p || s7.len < 5)
        return false;
    const bool msb = (pk.flags & AEC_DATA_MSB) != 0;
    Bytes samples(size_t(pk.n) * pk.bps);
    struct aec_stream strm;
    memset(&strm, 0, sizeof(strm));
    strm.flags = pk.flags;
    strm.bits_per_sample = pk.nbits;
    strm.block_size = pk.block;
    strm.rsi = pk.rsi;
    strm.next_in = s7.p + 5;
    strm.avail_in = s7.len - 5;
    strm.next_out = samples.data();
    strm.avail_out = samples.size();
    if (aec_buffer_decode(&strm) != AEC_OK || strm.total_out != samples.size())
        return false;
    for (uint32_t k = 0; k < pk.n; k++)
        x[k] = readSample(&samples[size_t(k) * pk.bps], pk.bps, msb);
    return true;
}

// Appends the packed samples to s7 (which already holds its 5-byte header)
bool encodeSamples(const std::vector<uint32_t> &x, const Packing &pk, Bytes &s7)
{
    if (pk.nbits == 0)
        return true;
    const bool msb = (pk.flags & AEC_DATA_MSB) != 0;
    Bytes samples(x.size() * pk.bps);
    for (size_t k = 0; k < x.size(); k++)
        writeSample(&samples[k * pk.bps], pk.bps, msb, x[k]);
    Bytes packed(samples.size() + samples.size() / 2 + 1024);
    struct aec_stream strm;
    memset(&strm, 0, sizeof(strm));
    strm.flags = pk.flags;
    strm.bits_per_sample = pk.nbits;
    strm.block_size = pk.block;
    strm.rsi = pk.rsi;
    strm.next_in = samples.data();
    strm.avail_in = samples.size();
    strm.next_out = packed.data();
    strm.avail_out = packed.size();
    if (aec_buffer_encode(&strm) != AEC_OK)
        return false;
    s7.insert(s7.end(), packed.begin(), packed.begin() + strm.total_out);
    return true;
}

// CLAT or CLON: decoded values (degrees) and the grid uuid
bool decodeGridField(const QByteArray &g, std::vector<double> &values,
                     unsigned char uuid[16], QString *error)
{
    Section sec[8];
    if (!parseMessage(g, sec)) {
        setError(error, "invalid GRIB2 message");
        return false;
    }
    const unsigned char *s3 = sec[3].p;
    if (sec[3].len != NATIVE_S3_LEN || getU16(s3 + 12) != 101) {
        setError(error, "not a native (unstructured) grid message");
        return false;
    }
    const uint32_t n = getU32(s3 + 6);
    memcpy(uuid, s3 + NATIVE_S3_UUID, 16);
    Packing pk;
    if (!readPacking(sec[5], sec[6], pk) || pk.n != n) {
        setError(error, "unsupported packing in the grid message");
        return false;
    }
    std::vector<uint32_t> x;
    if (!decodeSamples(sec[7], pk, x)) {
        setError(error, "cannot decode the grid message");
        return false;
    }
    const double scale = std::pow(2.0, pk.e);
    const double dec = std::pow(10.0, -pk.d);
    values.resize(n);
    for (uint32_t k = 0; k < n; k++)
        values[k] = (pk.ref + double(x[k]) * scale) * dec;
    return true;
}

struct Projection {
    double sin0, cos0, lon0;
    Projection()
    {
        const double rad = PI / 180.0;
        sin0 = std::sin(CENTER_LAT * rad);
        cos0 = std::cos(CENTER_LAT * rad);
        lon0 = CENTER_LON * rad;
    }
    void forward(double latDeg, double lonDeg, double &x, double &y) const
    {
        const double rad = PI / 180.0;
        const double phi = latDeg * rad;
        const double dl = lonDeg * rad - lon0;
        const double sp = std::sin(phi), cp = std::cos(phi), cdl = std::cos(dl);
        const double k = std::sqrt(2.0 / (1.0 + sin0 * sp + cos0 * cp * cdl));
        x = EARTH_RADIUS_KM * k * cp * std::sin(dl);
        y = EARTH_RADIUS_KM * k * (cos0 * sp - sin0 * cp * cdl);
    }
};

bool barycentric(double tx, double ty, double ax, double ay, double bx, double by,
                 double cx, double cy, double &wa, double &wb, double &wc)
{
    const double det = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
    if (std::fabs(det) < 1e-9)
        return false;
    wa = ((by - cy) * (tx - cx) + (cx - bx) * (ty - cy)) / det;
    wb = ((cy - ay) * (tx - cx) + (ax - cx) * (ty - cy)) / det;
    wc = 1.0 - wa - wb;
    return wa >= -1e-9 && wb >= -1e-9 && wc >= -1e-9;
}

double sqDist(double ax, double ay, double bx, double by)
{
    return (ax - bx) * (ax - bx) + (ay - by) * (ay - by);
}

}  // namespace

//---------------------------------------------------------------------
IconRegrid::IconRegrid()
    : ready(false), nativeCount(0), nearestOnly(0)
{
    memset(uuid, 0, sizeof(uuid));
}

void IconRegrid::reset()
{
    ready = false;
    nativeCount = 0;
    nearestOnly = 0;
    memset(uuid, 0, sizeof(uuid));
    std::vector<int32_t>().swap(idx);
    std::vector<float>().swap(wgt);
}

bool IconRegrid::setGrid(const QByteArray &clat, const QByteArray &clon,
                         QString *error)
{
    reset();

    std::vector<double> lat, lon;
    unsigned char uuidLat[16], uuidLon[16];
    if (!decodeGridField(clat, lat, uuidLat, error)
            || !decodeGridField(clon, lon, uuidLon, error))
        return false;
    if (lat.size() != lon.size() || memcmp(uuidLat, uuidLon, 16) != 0) {
        setError(error, "CLAT and CLON do not describe the same grid");
        return false;
    }
    const size_t n = lat.size();

    // Native points on the plane, in buckets of CELL_KM
    const Projection proj;
    std::vector<double> px(n), py(n);
    double minx = 1e30, miny = 1e30, maxx = -1e30, maxy = -1e30;
    for (size_t k = 0; k < n; k++) {
        proj.forward(lat[k], lon[k], px[k], py[k]);
        minx = std::min(minx, px[k]);
        maxx = std::max(maxx, px[k]);
        miny = std::min(miny, py[k]);
        maxy = std::max(maxy, py[k]);
    }
    const int nx = int((maxx - minx) / CELL_KM) + 1;
    const int ny = int((maxy - miny) / CELL_KM) + 1;
    std::vector<uint32_t> start(size_t(nx) * size_t(ny) + 1, 0);
    std::vector<uint32_t> order(n);
    std::vector<uint32_t> cellOf(n);
    for (size_t k = 0; k < n; k++) {
        const int cx = int((px[k] - minx) / CELL_KM);
        const int cy = int((py[k] - miny) / CELL_KM);
        cellOf[k] = uint32_t(size_t(cy) * nx + cx);
        start[cellOf[k] + 1]++;
    }
    for (size_t c = 0; c + 1 < start.size(); c++)
        start[c + 1] += start[c];
    std::vector<uint32_t> fillPos(start.begin(), start.end() - 1);
    for (size_t k = 0; k < n; k++)
        order[fillPos[cellOf[k]]++] = uint32_t(k);

    // Interpolation table of every target node
    const size_t targets = size_t(NI) * size_t(NJ);
    idx.assign(targets * 3, 0);
    wgt.assign(targets * 3, 0.0f);
    nearestOnly = 0;
    std::vector<std::pair<double, uint32_t> > cand;
    cand.reserve(512);
    for (int j = 0; j < NJ; j++) {
        const double tlat = LA1_DEG + j * STEP_DEG;
        for (int i = 0; i < NI; i++) {
            const double tlon = LO1_DEG + i * STEP_DEG;
            double tx, ty;
            proj.forward(tlat, tlon, tx, ty);
            const int cx = int(std::floor((tx - minx) / CELL_KM));
            const int cy = int(std::floor((ty - miny) / CELL_KM));

            for (int ring = 1; ring <= 4; ring++) {
                cand.clear();
                const int y0 = std::max(cy - ring, 0);
                const int y1 = std::min(cy + ring, ny - 1);
                const int x0 = std::max(cx - ring, 0);
                const int x1 = std::min(cx + ring, nx - 1);
                for (int yy = y0; yy <= y1; yy++) {
                    for (int xx = x0; xx <= x1; xx++) {
                        const size_t cell = size_t(yy) * nx + xx;
                        for (uint32_t q = start[cell]; q < start[cell + 1]; q++) {
                            const uint32_t id = order[q];
                            cand.push_back(std::make_pair(
                                sqDist(px[id], py[id], tx, ty), id));
                        }
                    }
                }
                if (int(cand.size()) >= NEIGHBOURS)
                    break;
            }
            if (cand.size() < 3) {
                setError(error, "the regular grid is not covered by the native grid");
                reset();
                return false;
            }
            const size_t m = std::min(cand.size(), size_t(NEIGHBOURS));
            std::partial_sort(cand.begin(), cand.begin() + m, cand.end());

            // Most compact triangle among the nearest points that contains
            // the node
            const size_t t3 = (size_t(j) * NI + i) * 3;
            double bestScore = 1e300;
            bool found = false;
            for (size_t a = 0; a + 2 < m; a++) {
                for (size_t b = a + 1; b + 1 < m; b++) {
                    for (size_t c = b + 1; c < m; c++) {
                        const uint32_t ia = cand[a].second;
                        const uint32_t ib = cand[b].second;
                        const uint32_t ic = cand[c].second;
                        double wa, wb, wc;
                        if (!barycentric(tx, ty, px[ia], py[ia], px[ib], py[ib],
                                         px[ic], py[ic], wa, wb, wc))
                            continue;
                        const double score = std::max(
                            sqDist(px[ia], py[ia], px[ib], py[ib]),
                            std::max(sqDist(px[ib], py[ib], px[ic], py[ic]),
                                     sqDist(px[ia], py[ia], px[ic], py[ic])));
                        if (score < bestScore) {
                            bestScore = score;
                            found = true;
                            idx[t3] = int32_t(ia);
                            idx[t3 + 1] = int32_t(ib);
                            idx[t3 + 2] = int32_t(ic);
                            wgt[t3] = float(wa);
                            wgt[t3 + 1] = float(wb);
                            wgt[t3 + 2] = float(wc);
                        }
                    }
                }
            }
            if (!found) {
                const int32_t id = int32_t(cand[0].second);
                idx[t3] = idx[t3 + 1] = idx[t3 + 2] = id;
                wgt[t3] = 1.0f;
                nearestOnly++;
            }
        }
    }

    nativeCount = uint32_t(n);
    memcpy(uuid, uuidLat, 16);
    ready = true;
    return true;
}

QByteArray IconRegrid::toRegular(const QByteArray &field, QString *error) const
{
    if (!ready) {
        setError(error, "the native grid has not been loaded");
        return QByteArray();
    }
    Section sec[8];
    if (!parseMessage(field, sec)) {
        setError(error, "invalid GRIB2 message");
        return QByteArray();
    }
    const unsigned char *msg =
        reinterpret_cast<const unsigned char *>(field.constData());

    const unsigned char *s3 = sec[3].p;
    if (sec[3].len != NATIVE_S3_LEN || getU16(s3 + 12) != 101
            || getU32(s3 + 6) != nativeCount) {
        setError(error, "not a field of the native ICON-EU grid");
        return QByteArray();
    }
    if (memcmp(s3 + NATIVE_S3_UUID, uuid, 16) != 0) {
        setError(error, "the field belongs to a different grid than CLAT/CLON");
        return QByteArray();
    }
    Packing pk;
    if (!readPacking(sec[5], sec[6], pk) || pk.n != nativeCount) {
        setError(error, "unsupported packing (CCSDS without bitmap expected)");
        return QByteArray();
    }
    std::vector<uint32_t> x;
    if (!decodeSamples(sec[7], pk, x)) {
        setError(error, "cannot decode the field");
        return QByteArray();
    }

    // Interpolate the packed integers (value = (R + X * 2^E) / 10^D is
    // affine in X and the weights add up to 1)
    const double maxv = pk.nbits >= 32 ? 4294967295.0
                                       : double((uint64_t(1) << pk.nbits) - 1);
    std::vector<uint32_t> y(size_t(NI) * size_t(NJ));
    for (size_t t = 0; t < y.size(); t++) {
        const int32_t *ix = &idx[t * 3];
        const float *w = &wgt[t * 3];
        double v = double(w[0]) * x[ix[0]] + double(w[1]) * x[ix[1]]
                 + double(w[2]) * x[ix[2]];
        v = std::floor(v + 0.5);
        if (v < 0.0)
            v = 0.0;
        if (v > maxv)
            v = maxv;
        y[t] = uint32_t(v);
    }

    Bytes s7(sec[7].p, sec[7].p + 5);
    if (!encodeSamples(y, pk, s7)) {
        setError(error, "cannot pack the regular field");
        return QByteArray();
    }
    setSectionLength(s7);

    Bytes s5(sec[5].p, sec[5].p + sec[5].len);
    putU32(&s5[5], uint32_t(y.size()));

    Bytes out;
    appendSection(out, msg, 16);
    appendSection(out, sec[1].p, sec[1].len);
    if (sec[2].p)
        appendSection(out, sec[2].p, sec[2].len);
    appendSection(out, regularSection3());
    appendSection(out, sec[4].p, sec[4].len);
    appendSection(out, s5);
    appendSection(out, sec[6].p, sec[6].len);
    appendSection(out, s7);
    appendSection(out, reinterpret_cast<const unsigned char *>("7777"), 4);
    putU64(&out[8], out.size());
    return QByteArray(reinterpret_cast<const char *>(out.data()), int(out.size()));
}
