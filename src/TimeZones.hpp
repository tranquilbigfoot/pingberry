#ifndef TIMEZONES_HPP
#define TIMEZONES_HPP

#include <QString>
#include <QtGlobal>

// The UTC offset of an IANA time zone at a moment, from a table generated out
// of the IANA database (tools/make-timezones.js, covering 2025-2045). BB10's
// Qt 4 has no time zone database of its own. Returns -1 when the zone is not
// in the table, so the caller can show the name without a time.
class TimeZones {
public:
    static int offsetMinutes(const QString &ianaName, qint64 utcMs);

private:
    struct Transition { quint32 at; qint16 offset; }; // at: unix seconds
    struct Zone { const char *name; qint16 initial; quint32 first, count; };
    static const Transition transitions[];
    static const int transitionCount;
    static const Zone zones[]; // sorted by name
    static const int zoneCount;
};

#endif
