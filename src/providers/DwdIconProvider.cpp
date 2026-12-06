/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "DwdIconProvider.h"
#include "GribCropper.h"
#include "Util.h"
#include <bzlib.h>
#include <cstdio>
#include <QDebug>
#include <QRegularExpression>
#include <QRegularExpressionMatch>

DwdIconProvider::DwdIconProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      currentStepIndex(0),
      currentParamIndex(0),
      currentReply(nullptr),
      probeReply(nullptr),
      gridIndex(0)
{
}

DwdIconProvider::~DwdIconProvider()
{
    if (currentReply) {
        currentReply->deleteLater();
        currentReply = nullptr;
    }
    if (probeReply) {
        probeReply->deleteLater();
        probeReply = nullptr;
    }
}

void DwdIconProvider::stop()
{
    AbstractGribProvider::stop();
    if (currentReply) {
        currentReply->abort();
    }
    if (probeReply) {
        probeReply->abort();
    }
}

void DwdIconProvider::abort()
{
    stop();
}

QStringList DwdIconProvider::buildParamList()
{
    QStringList params;
    if (requestParams.pressure) params.append("pmsl");
    if (requestParams.wind) {
        params.append("u_10m");
        params.append("v_10m");
    }
    if (requestParams.temp) params.append("t_2m");
    if (requestParams.humid) params.append("relhum_2m");
    if (requestParams.rain) params.append("tot_prec");
    if (requestParams.cloud) params.append("clct");
    if (requestParams.GUSTsfc) params.append("vmax_10m");
    if (requestParams.snowDepth) params.append("h_snow");

    if (params.isEmpty()) {
        params.append("pmsl");
        params.append("u_10m");
        params.append("v_10m");
    }
    return params;
}

void DwdIconProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    accumulatedGribData.clear();
    currentStepIndex = 0;
    currentParamIndex = 0;
    gridIndex = 0;
    gridData[0].clear();
    gridData[1].clear();
    regrid.reset();

    // ICON Global uses an icosahedral unstructured grid that XyGrib cannot
    // display. ICON-EU is also published on its native icosahedral grid;
    // each field is converted here to the regular lat-lon grid XyGrib reads.
    if (requestParams.atmModel == "ICON") {
        emit signalGribLoadError(tr(
            "DWD ICON Global uses an icosahedral unstructured grid and CCSDS "
            "compression (DRS Template 5.42) which cannot be displayed by XyGrib.\n\n"
            "Please select 'ICON-EU' instead for European coverage on a regular "
            "lat-lon grid."));
        return;
    }

    // Cycle and hours fixed by DwdComboProvider: no probing.
    if (!params.cycleDate.isEmpty()) {
        cycleDate = params.cycleDate;
        cycleHour = QString("%1").arg(params.cycle.toInt(), 2, 10, QChar('0'));
        buildForecastHoursAndStart();
        return;
    }

    // ICON-EU runs every 3 hours: 00, 03, 06, 09, 12, 15, 18, 21 UTC
    // Files become available approximately 2-2.5 hours after the run time.
    if (params.cycle != "" && params.cycle.toLower() != "last") {
        cycleHour = params.cycle;
        if (cycleHour.length() == 1) cycleHour = "0" + cycleHour;
        // Determine date based on requested cycle
        QDateTime now = QDateTime::currentDateTimeUtc();
        cycleDate = now.toString("yyyyMMdd");
        // If cycle hour > current hour, use previous day
        if (cycleHour.toInt() > now.time().hour()) {
            cycleDate = now.addDays(-1).toString("yyyyMMdd");
        }
        buildForecastHoursAndStart();
    } else {
        // Auto-detect: probe the server for the latest available run
        emit signalGribSendMessage(tr("Detecting latest DWD ICON-EU cycle..."));
        probeForLatestCycle();
    }
}

void DwdIconProvider::probeForLatestCycle()
{
    // ICON-EU is published approximately 2.5 hours after the run time.
    // Build a list of candidate (date, cycleHour) pairs, most recent first,
    // going back up to 2 days to cover all likely scenarios.
    QDateTime now = QDateTime::currentDateTimeUtc();

    // Runs at 03, 09, 15 and 21 UTC only reach +51 h: for longer requests
    // probe the 6-hourly runs only.
    const QVector<int> wanted = requestParams.forecastHours.isEmpty()
                                 ? forecastHoursFor(requestParams.days, requestParams.interval)
                                 : requestParams.forecastHours;
    int maxNeeded = 0;
    for (int h : wanted)
        maxNeeded = qMax(maxNeeded, h);
    const bool longRun = maxNeeded > 51;

    probeCandidates.clear();
    for (int i = 0; i < 20; i++) {
        // Step back i * 3 hours from now
        QDateTime t = now.addSecs((qint64)(-i) * 3 * 3600);
        // Round down to nearest 3h boundary
        int ch = (t.time().hour() / 3) * 3;
        if (longRun && ch % 6 != 0)
            continue;
        QDateTime cycleTime = QDateTime(t.date(), QTime(ch, 0, 0), Qt::UTC);
        QString cDate = cycleTime.toString("yyyyMMdd");
        QString cHour = QString("%1").arg(ch, 2, 10, QChar('0'));
        QPair<QString,QString> candidate(cDate, cHour);
        if (!probeCandidates.contains(candidate)) {
            probeCandidates.append(candidate);
        }
    }

    probeNextCandidate();
}

void DwdIconProvider::probeNextCandidate()
{
    if (isAborted) return;
    if (probeCandidates.isEmpty()) {
        emit signalGribLoadError(tr("Could not determine latest DWD ICON-EU cycle. "
                                    "The DWD server may be updating. Please try again in a few minutes."));
        return;
    }

    auto candidate = probeCandidates.first();
    probeCandidates.removeFirst();

    QString probeDate = candidate.first;
    QString probeHour = candidate.second;

    // Probe for PMSL hour 000 of this cycle
    QString probeUrl = urlFor(probeDate, probeHour, "PMSL", 0);

    emit signalGribSendMessage(tr("Probing DWD ICON-EU %1z %2...").arg(probeHour).arg(probeDate));

    QNetworkRequest request = Util::makeNetworkRequest(probeUrl);
    request.setAttribute(QNetworkRequest::User, QVariant::fromValue(QPair<QString,QString>(probeDate, probeHour)));
    // Use HEAD request to avoid downloading the full file
    if (probeReply) probeReply->deleteLater();
    probeReply = networkManager->head(request);
    connect(probeReply, SIGNAL(finished()), this, SLOT(slotProbeFinished()));
}

void DwdIconProvider::slotProbeFinished()
{
    if (isAborted) return;

    if (!probeReply) return;

    bool found = (probeReply->error() == QNetworkReply::NoError);
    // Extract the candidate info from the request URL
    QString urlStr = probeReply->url().toString();
    // Parse date and hour from URL
    QRegularExpression re("/r/(\\d{4})-(\\d{2})-(\\d{2})T(\\d{2})");
    QRegularExpressionMatch m = re.match(urlStr);

    probeReply->deleteLater();
    probeReply = nullptr;

    if (found && m.hasMatch()) {
        cycleDate = m.captured(1) + m.captured(2) + m.captured(3);
        cycleHour = m.captured(4);
        buildForecastHoursAndStart();
    } else {
        probeNextCandidate();
    }
}

void DwdIconProvider::buildForecastHoursAndStart()
{
    forecastHours = requestParams.forecastHours.isEmpty()
                    ? forecastHoursFor(requestParams.days, requestParams.interval)
                    : requestParams.forecastHours;

    // Runs at 03, 09, 15 and 21 UTC only reach +51 h
    if (cycleHour.toInt() % 6 != 0) {
        QVector<int> reachable;
        for (int h : forecastHours) {
            if (h <= 51)
                reachable.append(h);
        }
        forecastHours = reachable;
    }

    requestedParams = buildParamList();

    emit signalGribSendMessage(tr("Starting DWD ICON-EU download (%1z cycle, %2)...")
                                   .arg(cycleHour).arg(cycleDate));
    emit signalGribStartLoadData();

    processNextFile();
}

void DwdIconProvider::processNextFile()
{
    if (isAborted) return;

    if (gridIndex < 2) {
        // First the coordinates of the native grid: CLAT, then CLON
        const QString gridParam = (gridIndex == 0) ? "CLAT" : "CLON";
        emit signalGribSendMessage(tr("Fetching DWD ICON-EU grid %1...").arg(gridParam));
        QNetworkRequest gridRequest = Util::makeNetworkRequest(
            urlFor(cycleDate, cycleHour, gridParam, 0));
        if (currentReply) {
            currentReply->deleteLater();
        }
        currentReply = networkManager->get(gridRequest);
        connect(currentReply, SIGNAL(finished()), this, SLOT(slotFileFinished()));
        return;
    }

    if (currentStepIndex >= forecastHours.size()) {
        if (accumulatedGribData.isEmpty()) {
            emit signalGribLoadError(tr("No DWD ICON-EU data could be downloaded. "
                                        "Check selected cycle/date or try again later."));
            return;
        }

        QString outFileName = QString("icon-eu_%1_%2z.grb2").arg(cycleDate).arg(cycleHour);
        emit signalGribSendMessage(tr("ICON-EU download complete: %1 KB").arg(accumulatedGribData.size() / 1024));
        accumulatedGribData = GribCropper::cropToArea(accumulatedGribData,
                requestParams.x0, requestParams.x1, requestParams.y0, requestParams.y1);
        emit signalGribDataReceived(&accumulatedGribData, outFileName);
        return;
    }

    if (currentParamIndex >= requestedParams.size()) {
        currentParamIndex = 0;
        currentStepIndex++;
        processNextFile();
        return;
    }

    int hour = forecastHours[currentStepIndex];
    QString param = requestedParams[currentParamIndex];

    // ICON-EU native grid files; each field is converted on arrival
    QString paramUpper = param.toUpper();
    QString urlStr = urlFor(cycleDate, cycleHour, param, hour);

    int totalFiles = forecastHours.size() * requestedParams.size();
    int currentFileNum = currentStepIndex * requestedParams.size() + currentParamIndex + 1;
    emit signalGribSendMessage(tr("Fetching DWD ICON-EU [%1/%2] +%3h %4...")
                                   .arg(currentFileNum)
                                   .arg(totalFiles)
                                   .arg(hour)
                                   .arg(paramUpper));
    emit signalGribReadProgress(1, currentFileNum, totalFiles);

    QNetworkRequest request = Util::makeNetworkRequest(urlStr);
    if (currentReply) {
        currentReply->deleteLater();
    }
    currentReply = networkManager->get(request);
    connect(currentReply, SIGNAL(finished()), this, SLOT(slotFileFinished()));
}

void DwdIconProvider::slotFileFinished()
{
    if (isAborted) return;

    if (currentReply) {
        if (currentReply->error() == QNetworkReply::NoError) {
            QByteArray body = currentReply->readAll();
            QString convError;
            currentReply->deleteLater();
            currentReply = nullptr;

            if (gridIndex < 2) {
                // CLAT, then CLON: coordinates of the native grid
                if (!body.startsWith("GRIB")) {
                    emit signalGribLoadError(tr("Could not read the DWD ICON-EU grid files."));
                    return;
                }
                gridData[gridIndex++] = body;
                if (gridIndex == 2) {
                    if (!regrid.setGrid(gridData[0], gridData[1], &convError)) {
                        emit signalGribLoadError(tr("DWD ICON-EU grid: %1").arg(convError));
                        return;
                    }
                    gridData[0].clear();
                    gridData[1].clear();
                }
                processNextFile();
                return;
            }

            if (body.startsWith("GRIB")) {
                QByteArray regular = regrid.toRegular(body, &convError);
                if (regular.isEmpty()) {
                    emit signalGribLoadError(tr("DWD ICON-EU field: %1").arg(convError));
                    return;
                }
                accumulatedGribData.append(regular);
                emit signalGribReadProgress(2, accumulatedGribData.size(), accumulatedGribData.size() + 1024);
            }
            currentParamIndex++;
            processNextFile();
            return;
        } else {
            if (gridIndex < 2) {
                emit signalGribLoadError(tr("Could not download the DWD ICON-EU grid files (%1).")
                                             .arg(currentReply->errorString()));
                currentReply->deleteLater();
                currentReply = nullptr;
                return;
            }
            int httpCode = currentReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // 404 at hour=0 is unusual; for later hours it can mean the step doesn't exist
            if (httpCode != 404) {
                fprintf(stderr, "[DWD ICON-EU Warning] %s returned HTTP %d (%s)\n",
                        qPrintable(currentReply->url().toString()),
                        httpCode,
                        qPrintable(currentReply->errorString()));
            }
        }
        currentReply->deleteLater();
        currentReply = nullptr;
    }

    currentParamIndex++;
    processNextFile();
}

QVector<int> DwdIconProvider::forecastHoursFor(int days, int interval)
{
    QVector<int> hours;
    int maxHours = days * 24;
    // ICON-EU provides hourly steps up to +78h, 3-hourly beyond
    int stepInt = interval > 0 ? interval : 1;
    for (int h = 0; h <= maxHours && h <= 78; h += stepInt) {
        hours.append(h);
    }
    // If interval allows and we want beyond 78h, ICON-EU only goes to 120h at 3h steps
    if (maxHours > 78 && stepInt <= 3) {
        for (int h = 81; h <= qMin(maxHours, 120); h += 3) {
            if (!hours.contains(h)) hours.append(h);
        }
    }
    return hours;
}

QString DwdIconProvider::urlFor(const QString &cycleDate, const QString &cycleHour,
                                const QString &param, int hour)
{
    // Run directory AAAA-MM-DDTHH:00 with the colon percent-encoded, as DWD
    // documents it. Built by concatenation: "%3A" would read as an arg() mark.
    QString run = cycleDate.left(4) + "-" + cycleDate.mid(4, 2) + "-" + cycleDate.mid(6, 2)
                  + "T" + cycleHour + "%3A00";
    return "https://opendata.dwd.de/weather/nwp/v1/m/icon-eu/p/" + param.toUpper()
           + "/r/" + run + "/s/PT" + QString("%1").arg(hour, 3, 10, QChar('0')) + "H00M.grib2";
}

qint64 DwdIconProvider::bytesPerStep(bool pressure, bool wind, bool temp, bool humid,
                                     bool rain, bool cloud, bool gust, bool snowDepth,
                                     qint64 npts)
{
    // Bytes per grid point of one message of the saved file (regular 0.0625 deg
    // grid, CCSDS packing, header included), measured on real downloads of
    // 2026-12-06 (cropped grids of 41239..41565 points). TOT_PREC and H_SNOW are
    // above the measured values (0.186 and 0.022) because they grow with rain
    // and snow.
    const double PMSL = 0.974, U_10M = 1.241, V_10M = 1.226, T_2M = 1.253,
                 RELHUM_2M = 1.455, TOT_PREC = 0.25, CLCT = 1.596,
                 VMAX_10M = 1.322, H_SNOW = 0.05;
    if (!(pressure || wind || temp || humid || rain || cloud || gust || snowDepth))
        return (qint64) ((PMSL + U_10M + V_10M) * npts);    // default set of buildParamList()
    double n = 0;
    if (pressure)  n += PMSL;
    if (wind)      n += U_10M + V_10M;
    if (temp)      n += T_2M;
    if (humid)     n += RELHUM_2M;
    if (rain)      n += TOT_PREC;
    if (cloud)     n += CLCT;
    if (gust)      n += VMAX_10M;
    if (snowDepth) n += H_SNOW;
    return (qint64) (n * npts);
}

QByteArray DwdIconProvider::decompressBz2(const QByteArray &compressedData)
{
    if (compressedData.isEmpty()) return QByteArray();

    unsigned int uncompressedLen = compressedData.size() * 15 + 100000;
    QByteArray uncompressed;
    uncompressed.resize(uncompressedLen);

    int ret = BZ2_bzBuffToBuffDecompress(uncompressed.data(), &uncompressedLen,
                                         const_cast<char*>(compressedData.constData()),
                                         compressedData.size(), 0, 0);

    if (ret == BZ_OUTBUFF_FULL) {
        uncompressedLen = compressedData.size() * 50 + 500000;
        uncompressed.resize(uncompressedLen);
        ret = BZ2_bzBuffToBuffDecompress(uncompressed.data(), &uncompressedLen,
                                         const_cast<char*>(compressedData.constData()),
                                         compressedData.size(), 0, 0);
    }

    if (ret == BZ_OK) {
        uncompressed.resize(uncompressedLen);
        return uncompressed;
    }

    fprintf(stderr, "[DWD ICON-EU Error] bzip2 decompression failed, error code %d\n", ret);
    return QByteArray();
}
