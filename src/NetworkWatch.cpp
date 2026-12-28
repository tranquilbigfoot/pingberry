#include "NetworkWatch.hpp"

#include <bps/bps.h>
#include <bps/netstatus.h>

NetworkWatch::NetworkWatch(QObject *parent)
    : QObject(parent)
    , mOnline(true) // unless the phone says otherwise
    , mOnlineNow(true)
    , mWasLost(false)
{
    mSettle.setSingleShot(true);
    mSettle.setInterval(1000);
    connect(&mSettle, SIGNAL(timeout()), this, SLOT(onSettled()));

    netstatus_info_t *info = 0;
    if (netstatus_get_info(&info) == BPS_SUCCESS && info) {
        read(info);
        netstatus_free_info(&info);
    }
    mOnline  = mOnlineNow;
    mNetwork = mNetworkNow;
    mWasLost = false;
    subscribe(netstatus_get_domain());
    netstatus_request_events(0);
}

NetworkWatch::~NetworkWatch()
{
    netstatus_stop_events(0);
    unsubscribe(netstatus_get_domain());
}

void NetworkWatch::read(netstatus_info_t *info)
{
    mOnlineNow = netstatus_info_get_availability(info);
    if (!mOnlineNow) {
        mWasLost = true;
        return; // the network stays as it was, to compare the next one with
    }
    // The router too: from one Wi-Fi network to another the interface is the same
    const char *interface = netstatus_info_get_default_interface(info);
    const char *router = netstatus_info_get_num_default_gateways(info) > 0
                         ? netstatus_info_get_default_gateway(info, 0) : 0;
    mNetworkNow = QString::fromLatin1(interface ? interface : "") + " " + QString::fromLatin1(router ? router : "");
}

void NetworkWatch::event(bps_event_t *event)
{
    if (bps_event_get_domain(event) != netstatus_get_domain() || bps_event_get_code(event) != NETSTATUS_INFO) return;
    netstatus_info_t *info = netstatus_event_get_info(event); // belongs to the event
    if (!info) return;
    read(info);
    mSettle.start();
}

void NetworkWatch::onSettled()
{
    bool lost = mWasLost;
    mWasLost = false;
    if (mOnlineNow == mOnline && (!mOnlineNow || (mNetworkNow == mNetwork && !lost))) return;
    mOnline  = mOnlineNow;
    mNetwork = mNetworkNow;
    emit message(mOnline ? "Network: connected through " + mNetwork.section(' ', 0, 0) : QString("Network: no connection"));
    emit changed(mOnline);
}
