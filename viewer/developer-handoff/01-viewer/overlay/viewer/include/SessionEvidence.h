#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QByteArray>
#include <QJsonArray>
#include <QString>
#include <QtGlobal>
#include <autopilot-timetable.h>
#include <EvidenceControlIntent.h>
#include <array>

class SessionEvidence final
{
public:
    SessionEvidence();
    bool enabled() const { return !path.isEmpty()||!statsPath.isEmpty(); }
    bool ratingEnabled() const { return !path.isEmpty(); }
    void sample(bool connected, int control, quint64 positions, double speedMps,
                const QString& train, const QString& model,EvidenceDrivingMode mode=EvidenceDrivingMode::Unknown);
    bool takeTimetableSample() const { return sampleTimetable; }
    void timetable(const autopilot_timetable_t& data);
    void epk(int cab,int state);
    void finish(bool complete);
private:
    void save(bool complete);
    bool stopRequested();
    void writeSummary(bool complete);
    bool writeJson(const QString& target,const QByteArray& bytes);
    void appendModeCounters(QJsonObject& json) const;
    QElapsedTimer clock;
    QString directory, path, statsPath, session, server, route, gameMode;
    QJsonArray trainList, observations; QByteArray lastSummaryBytes;
    QHash<QString,QString> baseline;
    bool baselined=false, sampleTimetable=false, previousConnected=false, epkAvailable=false;
    double previousSpeed=-1.0,distanceM=0.0;
    qint64 nextConsentCheck=0;
    int previousControl=-1, previousEpkCab=-1, previousEpkState=-1;
    qint64 previousTime=-1, positionTime=-1, nextSnapshot=0, nextTimetable=0;
    qint64 connectedMs=0, controlledMs=0, movingMs=0, epkCount=0;
    quint64 posSequence=0;
    EvidenceDrivingMode previousMode=EvidenceDrivingMode::Unknown;
    std::array<qint64,3> modeControlledMs{},modeMovingMs{},pendingMovingMs{};
    QString currentTrain, previousTrain;
};