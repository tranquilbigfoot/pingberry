#include "TimeZones.hpp"

#include <QByteArray>

int TimeZones::offsetMinutes(const QString &ianaName, qint64 utcMs)
{
    const QByteArray name = ianaName.toLatin1();
    int lo = 0, hi = zoneCount - 1;
    while (lo <= hi) { // the zones are sorted by name
        const int mid = (lo + hi) / 2;
        const QByteArray zoneName(zones[mid].name);
        if (name == zoneName) {
            const quint32 now = (quint32)(utcMs / 1000);
            const int first = zones[mid].first, count = zones[mid].count;
            int a = first, b = first + count; // [a, b): last transition at or before now
            while (a < b) {
                const int m = (a + b) / 2;
                if (transitions[m].at <= now) a = m + 1; else b = m;
            }
            return a > first ? transitions[a - 1].offset : zones[mid].initial;
        }
        if (name < zoneName) hi = mid - 1; else lo = mid + 1;
    }
    return -1;
}
