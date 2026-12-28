#ifndef NETWORKWATCH_HPP
#define NETWORKWATCH_HPP

#include <QObject>
#include <QString>
#include <QTimer>
#include <bb/AbstractBpsEventHandler>

struct netstatus_info_t;

// Tells when the phone gets or loses its connection, or goes from one network to another
class NetworkWatch : public QObject, public bb::AbstractBpsEventHandler
{
    Q_OBJECT

public:
    explicit NetworkWatch(QObject *parent = 0);
    virtual ~NetworkWatch();

    bool online() const { return mOnline; }

    virtual void event(bps_event_t *event);
    using QObject::event;

signals:
    // Also with online as it was: then it is another network, or the same one again
    void changed(bool online);
    void message(const QString &text);

private slots:
    void onSettled();

private:
    void read(netstatus_info_t *info);

    bool mOnline;           // as last reported
    QString mNetwork;
    bool mOnlineNow;        // as the phone says
    QString mNetworkNow;
    bool mWasLost;          // meanwhile
    QTimer mSettle;         // several events come for one change
};

#endif
