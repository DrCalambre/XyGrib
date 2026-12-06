#ifndef ICONREGRID_H
#define ICONREGRID_H

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <vector>

// Converts ICON-EU fields from DWD's native icosahedral grid (GRIB2 template
// 3.101, one value per triangle) to the regular lat/lon grid XyGrib reads:
// 1377 x 657 nodes, 0.0625 degrees, 29.5N..70.5N, 23.5W..62.5E, scanning mode
// 64, which is the grid DWD published before it moved to the native grid.
//
// The coordinates of the native grid come from the CLAT and CLON messages of
// the same run (setGrid). Each target node is interpolated linearly inside
// the most compact triangle of native points that contains it. The packed
// integers are interpolated, so reference value, scale factors, bits per
// value and CCSDS parameters of the original field are kept.
class IconRegrid
{
public:
    IconRegrid();

    void reset();
    bool setGrid(const QByteArray &clat, const QByteArray &clon, QString *error);
    bool isReady() const { return ready; }

    // One native-grid field (a complete GRIB2 message) to a regular-grid
    // message. Returns an empty array and sets error on failure.
    QByteArray toRegular(const QByteArray &field, QString *error) const;

    // Target nodes without a containing triangle (nearest point used).
    int nearestFallbacks() const { return nearestOnly; }

private:
    bool ready;
    uint32_t nativeCount;
    unsigned char uuid[16];
    int nearestOnly;
    std::vector<int32_t> idx;   // 3 native points per target node
    std::vector<float> wgt;     // 3 weights per target node
};

#endif
