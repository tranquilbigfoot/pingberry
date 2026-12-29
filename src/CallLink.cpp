#include "CallLink.hpp"

#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <ctype.h>
#include <sstream>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32 // only for trying it on a PC
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
static double seconds() { return GetTickCount64() / 1000.0; }
static void closeSocket(int s) { closesocket(s); }
static void dontWait(int s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); }
#else
#include <arpa/inet.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static double seconds()
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec + now.tv_nsec / 1e9;
}
static void closeSocket(int s) { ::close(s); }
static void dontWait(int s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK); }
#endif

typedef unsigned char Byte;

static const double PATIENCE = 30;      // for finding a way, and for the handshake
static const double SILENCE = 15;       // until the other side counts as gone
static const int VIDEO_MOST = 512000;     // bits of our video each second, and the least
static const int VIDEO_LEAST = 100000;
static const double THEIR_MOST = 700000; // of theirs, so that our decoder keeps up
static const char *VIDEO_LIMIT = "b=AS:700\r\n"; // the same in kbit/s
static const double LATE = 0.3;         // how long to wait for a packet of video that is missing
static const double FROZEN = 3;         // how long to wait for a whole picture
static const size_t MOST = 1200;        // bytes of the handshake in one packet

enum {
    BINDING = 0x0001, BINDING_OK = 0x0101,
    ALLOCATE = 0x0003, ALLOCATE_OK = 0x0103, ALLOCATE_ERR = 0x0113,
    REFRESH = 0x0004, REFRESH_OK = 0x0104,
    SEND = 0x0016, DATA = 0x0017,
    PERMISSION = 0x0008, PERMISSION_OK = 0x0108,
    CHANNEL_BIND = 0x0009, CHANNEL_BIND_OK = 0x0109,
    USERNAME = 0x0006, INTEGRITY = 0x0008, ERROR_CODE = 0x0009,
    CHANNEL_NUMBER = 0x000C, LIFETIME = 0x000D,
    PEER = 0x0012, DATA_ATTR = 0x0013, REALM = 0x0014, NONCE = 0x0015,
    RELAYED = 0x0016, REQUESTED_TRANSPORT = 0x0019,
    OUTSIDE = 0x0020, PRIORITY = 0x0024, USE_IT = 0x0025,
    FINGERPRINT = 0x8028, CONTROLLED = 0x8029, CONTROLLING = 0x802A
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static const Byte *bytes(const std::string &s) { return reinterpret_cast<const Byte *>(s.data()); }
static std::string text(const Byte *data, size_t size) { return std::string(reinterpret_cast<const char *>(data), size); }

static std::string number(unsigned int value, int size)
{
    std::string out;
    for (int i = size - 1; i >= 0; i--) out += (char)(value >> (8 * i));
    return out;
}

static unsigned int read(const std::string &data, size_t at, int size)
{
    unsigned int value = 0;
    for (int i = 0; i < size; i++) value = value << 8 | (Byte)data[at + i];
    return value;
}

template <class T> static std::string str(T value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

static std::string randomBytes(int size)
{
    std::string out(size, 0);
    if (RAND_bytes(reinterpret_cast<Byte *>(&out[0]), size) != 1) out.clear();
    return out;
}

static std::string randomWord(int size)
{
    static const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out = randomBytes(size);
    for (size_t i = 0; i < out.size(); i++) out[i] = LETTERS[(Byte)out[i] & 63];
    return out;
}

static std::string hmac(const std::string &key, const std::string &data)
{
    Byte mac[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    HMAC(EVP_sha1(), key.data(), key.size(), bytes(data), data.size(), mac, &size);
    return text(mac, size);
}

// The key for a relay's MESSAGE-INTEGRITY is MD5 of "user:realm:password", RFC 5766.
static std::string md5(const std::string &data)
{
    Byte digest[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    EVP_Digest(bytes(data), data.size(), digest, &size, EVP_md5(), 0);
    return text(digest, size);
}

static bool same(const std::string &a, const std::string &b)
{
    return a.size() == b.size() && CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

static unsigned int crc32(const std::string &data)
{
    unsigned int crc = 0xFFFFFFFF;
    for (size_t i = 0; i < data.size(); i++) {
        crc ^= (Byte)data[i];
        for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320 : 0);
    }
    return ~crc;
}

static sockaddr_in native(const CallLink::Address &a)
{
    sockaddr_in out;
    memset(&out, 0, sizeof out);
    out.sin_family = AF_INET;
    out.sin_addr.s_addr = a.ip;
    out.sin_port = a.port;
    return out;
}

static std::string ipText(unsigned int ip)
{
    const Byte *b = reinterpret_cast<const Byte *>(&ip);
    return str((int)b[0]) + "." + str((int)b[1]) + "." + str((int)b[2]) + "." + str((int)b[3]);
}

static std::string printOf(X509 *certificate)
{
    Byte hash[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    std::string out;
    if (!certificate || !X509_digest(certificate, EVP_sha256(), hash, &size)) return out;
    for (unsigned int i = 0; i < size; i++) {
        char part[4];
        sprintf(part, "%s%02X", i ? ":" : "", hash[i]);
        out += part;
    }
    return out;
}

// The rest of the first line of an SDP that starts with this
static std::string line(const std::string &sdp, const std::string &start)
{
    size_t at = sdp.compare(0, start.size(), start) == 0 ? 0 : sdp.find("\n" + start);
    if (at == std::string::npos) return std::string();
    if (sdp[at] == '\n') at++;
    at += start.size();
    return sdp.substr(at, sdp.find_first_of("\r\n", at) - at);
}

static std::string attribute(int type, const std::string &value)
{
    return number(type, 2) + number(value.size(), 2) + value + std::string((4 - value.size() % 4) % 4, 0);
}

static const std::string COOKIE("\x21\x12\xA4\x42", 4);

// ---------------------------------------------------------------------------

CallLink::CallLink()
    : mState(Idle), mTrouble(None), mSocket(-1), mServerAsked(0), mWayKnown(false), mWayProven(false),
      mCalled(false), mHidden(0), mStarted(0),
      mChecked(0), mHeard(0), mContext(0), mSsl(0), mActive(false), mSecure(false), mSource(0),
      mTime(0), mRound(0), mNumber(0), mPayload(111), mRoom(false), mOffers(0), mSent(0), mReceived(0), mRefused(0),
      mVideoPayload(-1), mVideoSource(0), mVideoRound(0), mVideoNumber(-1), mVideoSeen(0),
      mVideoFragAt(0), mVideoFrag(false), mVideoPackets(0), mVideoFrames(0),
      mVideoWanted(false), mVideoComes(false), mVideoOutSource(0), mVideoOutRound(0), mVideoOutTime(0), mVideoOutNumber(0),
      mVideoSent(0), mLastReport(-1), mVideoPast(256), mSentAgain(0), mReportNumber(0),
      mVideoRate(VIDEO_MOST), mTheirLimit(0), mAgainLeft(0), mCame(0), mTheirMost(THEIR_MOST),
      mAdapted(0), mVideoBits(0), mSending(0), mVideoNext(-1), mVideoFirst(-1), mVideoHighest(-1),
      mVideoGot(0), mVideoLost(0), mAsked(0), mReportedGot(0), mReportedHighest(-1), mReported(0),
      mAskedAt(0), mAskKey(false), mVideoSkip(false), mVideoBroken(0), mVideoKey(false),
      mTheirClock(0), mTheirClockCame(0), mWish(false), mWishes(0)
{
}

CallLink::~CallLink()
{
    close();
}

void CallLink::close()
{
    if (mTurn.ready && mSocket >= 0) {
        // Give the place back, so that the relay does not keep it until the lifetime runs out
        std::string id = randomBytes(12);
        sendTo(mTurn.server, turnStun(REFRESH, id, attribute(LIFETIME, number(0, 4)), true));
    }
    if (mSsl) {
        if (mSecure && mState == Talking) {
            SSL_shutdown(mSsl); // so that the other side notices at once
            flushHandshake();
        }
        SSL_free(mSsl);
        mSsl = 0;
    }
    if (mContext) SSL_CTX_free(mContext);
    mContext = 0;
    if (mSocket >= 0) closeSocket(mSocket);
    mSocket = -1;
    if (mState != Failed) mState = Ended;
}

void CallLink::fail(Trouble trouble, const std::string &why)
{
    if (mState == Failed || mState == Ended) return;
    mAbout = why;
    mTrouble = trouble;
    note("Failed: " + why);
    mState = Failed;
}

std::vector<std::string> CallLink::takeNotes()
{
    std::vector<std::string> notes;
    notes.swap(mNotes);
    return notes;
}

std::vector<CallLink::Piece> CallLink::take()
{
    std::vector<Piece> pieces;
    pieces.swap(mPieces);
    return pieces;
}

std::vector<std::string> CallLink::takeVideo()
{
    std::vector<std::string> units;
    units.swap(mVideoUnits);
    return units;
}

void CallLink::sendTo(const Address &to, const std::string &data)
{
    if (to.relay && mTurn.ready) {
        sendThrough(to, data);
        return;
    }
    sockaddr_in address = native(to);
    sendto(mSocket, data.data(), data.size(), 0, reinterpret_cast<sockaddr *>(&address), sizeof address);
}

// Through the relay: as ChannelData if a channel is bound to this peer, or as a Send
// indication. A permission for the peer has to be there first, see turnPermission().
void CallLink::sendThrough(const Address &to, const std::string &data)
{
    Address peer = to;
    peer.relay = false; // the relay knows the peer without our flag
    std::map<Address, int>::const_iterator channel = mTurn.channelOf.find(peer);
    if (channel != mTurn.channelOf.end()) {
        // ChannelData: the channel number, the length, then the packet itself
        std::string out = number(channel->second, 2) + number(data.size(), 2) + data;
        sendTo(mTurn.server, out);
        return;
    }
    turnPermission(peer);
    std::string id = randomBytes(12);
    const std::string body = attribute(PEER, std::string("\0\1", 2) + number(ntohs(peer.port) ^ 0x2112, 2) +
                                                number(ntohl(peer.ip) ^ 0x2112A442, 4)) +
                             attribute(DATA_ATTR, data);
    sendTo(mTurn.server, number(SEND, 2) + number(body.size(), 2) + COOKIE + id + body);
}
bool CallLink::begin()
{
    SSL_library_init();
    SSL_load_error_strings();
    if (!prepareHandshake()) {
        fail(Inside, "the encryption could not be prepared");
        return false;
    }
    mUser     = randomWord(8);
    mPassword = randomWord(24);
    const std::string numbers = randomBytes(20);
    if (mUser.empty() || mPassword.empty() || numbers.empty()) {
        fail(Inside, "no random numbers");
        return false;
    }
    mSource = read(numbers, 0, 4);
    mTime   = read(numbers, 4, 4);
    mNumber = read(numbers, 8, 2) & 0x7FFF; // low, as the first change of round is easily missed
    mVideoOutNumber = read(numbers, 10, 2) & 0x7FFF;
    mVideoOutSource = read(numbers, 12, 4);
    mVideoOutTime   = read(numbers, 16, 4);
    if (mVideoOutSource == mSource) mVideoOutSource++; // the encryption needs them to differ
    return true;
}

bool CallLink::findServer(const std::string &server)
{
    size_t colon = server.rfind(':');
    addrinfo hints, *found = 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (colon == std::string::npos ||
        getaddrinfo(server.substr(0, colon).c_str(), server.substr(colon + 1).c_str(), &hints, &found) != 0 || !found) {
        fail(Network, "the server for addresses was not found. Is there a connection?");
        return false;
    }
    mServer.ip   = reinterpret_cast<sockaddr_in *>(found->ai_addr)->sin_addr.s_addr;
    mServer.port = reinterpret_cast<sockaddr_in *>(found->ai_addr)->sin_port;
    freeaddrinfo(found);
    return true;
}

bool CallLink::openSocket()
{
    // Which of our addresses is used for the internet. This doesn't send anything.
    int probe = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in address = native(mServer);
    socklen_t size = sizeof address;
    if (probe >= 0 && connect(probe, reinterpret_cast<sockaddr *>(&address), sizeof address) == 0 &&
        getsockname(probe, reinterpret_cast<sockaddr *>(&address), &size) == 0)
        mHost.ip = address.sin_addr.s_addr;
    if (probe >= 0) closeSocket(probe);

    mSocket = socket(AF_INET, SOCK_DGRAM, 0);
    address = native(Address());
    size = sizeof address;
    if (mSocket < 0 || !mHost.ip || bind(mSocket, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0 ||
        getsockname(mSocket, reinterpret_cast<sockaddr *>(&address), &size) != 0) {
        fail(Network, "no network");
        return false;
    }
    mHost.port = address.sin_port;
    dontWait(mSocket);

    mState = Waiting;
    return true;
}

bool CallLink::openRoom(const std::string &server)
{
    mRoom = true;
    return begin() && findServer(server) && openSocket();
}

bool CallLink::open(const std::string &server, const std::string &turnServer,
                    const std::string &turnUser, const std::string &turnPassword)
{
    if (!begin() || !findServer(server)) return false;

    // The relay, if there is one. Its address is taken like the one of the server above.
    // "turn:host:port?transport=udp" and "host:port" both work; turns: and TCP are not tried.
    if (!turnServer.empty() && !turnUser.empty()) {
        std::string host = turnServer;
        size_t scheme = host.find("://");
        if (scheme != std::string::npos) host = host.substr(scheme + 3);
        else if (host.compare(0, 5, "turn:") == 0) host = host.substr(5);
        size_t query = host.find('?');
        if (query != std::string::npos) host = host.substr(0, query);
        size_t colon = host.rfind(':');
        addrinfo hints, *found = 0;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (colon != std::string::npos &&
            getaddrinfo(host.substr(0, colon).c_str(), host.substr(colon + 1).c_str(), &hints, &found) == 0 && found) {
            mTurn.server.ip   = reinterpret_cast<sockaddr_in *>(found->ai_addr)->sin_addr.s_addr;
            mTurn.server.port = reinterpret_cast<sockaddr_in *>(found->ai_addr)->sin_port;
            freeaddrinfo(found);
            mTurn.user     = turnUser;
            mTurn.password = turnPassword;
        } else {
            if (found) freeaddrinfo(found);
            note("The relay's address was not found, trying without it");
        }
    }

    if (!openSocket()) return false;
    for (double start = seconds(); mOutside.ip == 0 && seconds() - start < 2; ) {
        if (seconds() - mServerAsked > 0.4) askServer();
        step(50);
    }
    note(mOutside.ip == 0 ? "Address from outside: not found out"
         : mOutside == mHost ? "Address from outside: the same, so there is no router"
         : "Address from outside: found, behind a router");

    // A place on the relay, if there is one. This takes a few answers back and forth.
    if (mTurn.server.ip) {
        turnAsk();
        for (double start = seconds(); !mTurn.ready && !mTurn.failed && seconds() - start < 3; )
            step(50);
        note(mTurn.ready ? "A place on the relay was taken"
             : mTurn.failed ? "The relay could not be used, trying without it"
             : "The relay did not answer, trying without it");
        if (!mTurn.ready) mTurn.failed = true;
    }
    return true;
}

// Our addresses, and what is needed for the checks and the handshake
std::string CallLink::ourWays() const
{
    std::string s =
        "a=candidate:1 1 udp 2130706431 " + ipText(mHost.ip) + " " + str(ntohs(mHost.port)) + " typ host\r\n";
    if (mOutside.ip && !(mOutside == mHost))
        s += "a=candidate:2 1 udp 1694498815 " + ipText(mOutside.ip) + " " + str(ntohs(mOutside.port)) +
             " typ srflx raddr " + ipText(mHost.ip) + " rport " + str(ntohs(mHost.port)) + "\r\n";
    if (mTurn.ready)
        s += "a=candidate:3 1 udp 1234567890 " + ipText(mTurn.relayed.ip) + " " + str(ntohs(mTurn.relayed.port)) +
             " typ relay raddr " + ipText(mHost.ip) + " rport " + str(ntohs(mHost.port)) + "\r\n";
    return s +
        "a=end-of-candidates\r\n"
        "a=ice-ufrag:" + mUser + "\r\na=ice-pwd:" + mPassword + "\r\n"
        "a=fingerprint:sha-256 " + mPrint + "\r\n";
}

// And the sound
std::string CallLink::ourPart() const
{
    const std::string opus = str(mPayload), source = str(mSource);
    return ourWays() +
        "a=sendrecv\r\na=msid:voice voice0\r\na=rtcp-mux\r\n"
        "a=rtpmap:" + opus + " opus/48000/2\r\na=fmtp:" + opus + " minptime=10;useinbandfec=1\r\n"
        "a=ssrc:" + source + " cname:voice\r\na=ssrc:" + source + " msid:voice voice0\r\n";
}

std::string CallLink::offer(bool video) const
{
    const Address &best = mOutside.ip ? mOutside : mHost;
    return "v=0\r\no=- " + str(mSource) + " 2 IN IP4 127.0.0.1\r\ns=-\r\nt=0 0\r\n"
           "a=group:BUNDLE 0" + (video ? " 1" : "") + "\r\na=msid-semantic: WMS voice\r\n"
           "m=audio " + str(ntohs(best.port)) + " UDP/TLS/RTP/SAVPF " + str(mPayload) + "\r\n"
           "c=IN IP4 " + ipText(best.ip) + "\r\na=rtcp:9 IN IP4 0.0.0.0\r\na=mid:0\r\na=setup:actpass\r\n" + ourPart() +
           (video ? offerVideo() : std::string());
}

// H.264 of the constrained baseline profile, which every browser has and the phone's camera
// makes. It shares the way of the sound, but that has to be said again here.
std::string CallLink::offerVideo() const
{
    const Address &best = mOutside.ip ? mOutside : mHost;
    const std::string source = str(mVideoOutSource);
    return "m=video " + str(ntohs(best.port)) + " UDP/TLS/RTP/SAVPF 102\r\n"
           "c=IN IP4 " + ipText(best.ip) + "\r\n" + VIDEO_LIMIT + "a=rtcp:9 IN IP4 0.0.0.0\r\na=mid:1\r\na=setup:actpass\r\n" + ourWays() +
           "a=sendrecv\r\na=msid:voice video0\r\na=rtcp-mux\r\n"
           "a=rtpmap:102 H264/90000\r\na=rtcp-fb:102 nack pli\r\na=rtcp-fb:102 ccm fir\r\n"
           "a=rtcp-fb:102 goog-remb\r\na=rtcp-fb:102 nack\r\n"
           "a=fmtp:102 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f\r\n"
           "a=ssrc:" + source + " cname:voice\r\na=ssrc:" + source + " msid:voice video0\r\n";
}

void CallLink::addWay(const std::string &candidate)
{
    std::istringstream words(candidate);
    std::string first, component, protocol, priority, ip, port;
    words >> first >> component >> protocol >> priority >> ip >> port;
    std::transform(protocol.begin(), protocol.end(), protocol.begin(), ::tolower);
    if (first.compare(0, 10, "candidate:") != 0 || component != "1" || protocol != "udp") return;
    in_addr parsed;
    if (ip.find_first_not_of("0123456789.") != std::string::npos || inet_pton(AF_INET, ip.c_str(), &parsed) != 1) {
        mHidden++; // IPv6, or a name that only means something in their own network
        return;
    }
    Address way;
    way.ip   = parsed.s_addr;
    way.port = htons(atoi(port.c_str()));
    if (mWays.size() < 20 && std::find(mWays.begin(), mWays.end(), way) == mWays.end()) mWays.push_back(way);
}

// What both kinds have
bool CallLink::readOther(const std::string &sdp)
{
    if (mState != Waiting) return false;
    mTheirUser     = line(sdp, "a=ice-ufrag:");
    mTheirPassword = line(sdp, "a=ice-pwd:");
    std::string print = line(sdp, "a=fingerprint:");
    std::transform(print.begin(), print.end(), print.begin(), ::toupper);
    if (print.compare(0, 8, "SHA-256 ") == 0) mTheirPrint = print.substr(8);
    std::istringstream lines(sdp);
    std::string one;
    bool opus = false;
    while (std::getline(lines, one)) {
        std::istringstream words(one);
        std::string first, second;
        words >> first >> second;
        std::transform(second.begin(), second.end(), second.begin(), ::tolower);
        // The number that stands for Opus, as "a=rtpmap:111 opus/48000/2"
        if (!opus && first.compare(0, 9, "a=rtpmap:") == 0 && second.compare(0, 11, "opus/48000/") == 0) {
            mPayload = atoi(first.c_str() + 9);
            opus = true;
        }
        if (first.compare(0, 12, "a=candidate:") == 0) addWay(one.substr(2));
    }
    if (mTheirUser.empty() || mTheirPassword.empty() || mTheirPrint.size() != 95 || !opus || mPayload < 0 || mPayload > 127) {
        fail(NotUnderstood, "what the other side sent can't be understood");
        return false;
    }
    readVideo(sdp);
    note("The other side named " + str(mWays.size()) + " addresses that can be tried, and " + str(mHidden) + " others");
    if (mVideoPayload >= 0)
        note("Video: H.264 with payload " + str(mVideoPayload) + ", mid " + mVideoMid);
    mStarted = seconds();
    mState = Connecting;
    return true;
}

// The video of what the other side sent: the first m=video section with H.264 in it
// that isn't refused, also if it only goes one way. Keeps the payload type and the fmtp line to
// echo in the answer. VP8 and the others are left alone; phase 1b is H.264 only.
void CallLink::readVideo(const std::string &sdp)
{
    mVideoPayload = -1;
    mVideoWanted = mVideoComes = false;
    mVideoMid.clear();
    mVideoFmtp.clear();
    for (size_t at = sdp.find("\nm="); at != std::string::npos; ) {
        size_t next = sdp.find("\nm=", at + 1);
        const std::string part = sdp.substr(at + 1, next == std::string::npos ? next : next - at);
        at = next;
        if (part.compare(0, 7, "m=video") != 0) continue;
        // Refused parts have the port 0. In an offer it can also mean "only together with the sound".
        if (part.find("a=inactive") != std::string::npos ||
            (part.compare(0, 10, "m=video 0 ") == 0 && part.find("a=bundle-only") == std::string::npos)) continue;
        std::vector<int> payloads;
        std::map<int, std::string> fmtps;
        std::istringstream lines(part);
        std::string one;
        while (std::getline(lines, one)) {
            if (!one.empty() && one[one.size() - 1] == '\r') one.erase(one.size() - 1);
            if (one.compare(0, 9, "a=rtpmap:") == 0) {
                std::istringstream words(one.substr(9));
                std::string pt, codec;
                words >> pt >> codec;
                std::string lower = codec;
                std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
                if (lower.compare(0, 5, "h264/") == 0) payloads.push_back(atoi(pt.c_str()));
            } else if (one.compare(0, 7, "a=fmtp:") == 0) {
                std::istringstream words(one.substr(7));
                std::string pt;
                words >> pt;
                const std::string rest = one.substr(7 + pt.size());
                const size_t space = rest.find_first_not_of(' ');
                fmtps[atoi(pt.c_str())] = space == std::string::npos ? "" : rest.substr(space);
            }
        }
        int chosen = -1, best = -1;
        for (size_t i = 0; i < payloads.size(); i++) {
            // Fragmented NAL units (FU-A) need packetization-mode 1. And only the baseline
            // profile (42....) is what the phone's camera makes and our decoder reads.
            const std::string &fmtp = fmtps[payloads[i]];
            const int good = (fmtp.find("packetization-mode=1") != std::string::npos ? 2 : 0) +
                             (fmtp.find("profile-level-id=42") != std::string::npos ? 1 : 0);
            if (good > best) {
                best = good;
                chosen = payloads[i];
            }
        }
        if (chosen >= 0) {
            mVideoPayload = chosen;
            mVideoMid = line(part, "a=mid:");
            mVideoFmtp = fmtps[chosen];
            mVideoWanted = part.find("a=sendonly") == std::string::npos && best >= 2;
            mVideoComes = part.find("a=recvonly") == std::string::npos;
            return;
        }
    }
}

bool CallLink::offersVideo(const std::string &sdp)
{
    CallLink link; // only reads it, and opens nothing
    link.readVideo(sdp);
    return link.mVideoPayload >= 0;
}

bool CallLink::setAnswer(const std::string &sdp)
{
    if (!readOther(sdp)) return false;
    mActive = line(sdp, "a=setup:") == "passive";
    if (mActive) SSL_set_connect_state(mSsl);
    else SSL_set_accept_state(mSsl);
    return true;
}

// What the phone's camera makes and our decoder reads
static const char *H264 =
    "a=rtpmap:102 H264/90000\r\na=rtcp-fb:102 nack pli\r\na=rtcp-fb:102 ccm fir\r\n"
    "a=rtcp-fb:102 goog-remb\r\na=rtcp-fb:102 nack\r\n"
    "a=fmtp:102 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f\r\n";
// Only to be received. Element's own apps send it. Still it is also offered for our camera: the
// server takes the formats of the first video it sees for all that come later.
static const int VP8_PAYLOAD = 96;
static const char *VP8 =
    "a=rtpmap:96 VP8/90000\r\na=rtcp-fb:96 nack pli\r\na=rtcp-fb:96 ccm fir\r\n"
    "a=rtcp-fb:96 goog-remb\r\na=rtcp-fb:96 nack\r\n";

std::string CallLink::roomOffer(int others, int videos, bool camera)
{
    // Each keeps its place for ever, so more are only added at the end
    while (std::count(mPlaces.begin(), mPlaces.end(), 'a') < others) mPlaces += 'a';
    while (std::count(mPlaces.begin(), mPlaces.end(), 'v') < videos) mPlaces += 'v';
    if (camera && mPlaces.find('c') == std::string::npos) mPlaces += 'c';

    std::string ours = ourPart();
    ours.replace(ours.find("a=sendrecv"), 10, "a=sendonly");
    const std::string opus = str(mPayload), source = str(mVideoOutSource);
    std::string bundle = "0", places;
    for (size_t i = 0; i < mPlaces.size(); i++) {
        const bool sound = mPlaces[i] == 'a';
        bundle += " " + str((int)i + 1);
        places += "m=" + (sound ? "audio 9 UDP/TLS/RTP/SAVPF " + opus : std::string("video 9 UDP/TLS/RTP/SAVPF 102 96")) +
                  "\r\nc=IN IP4 0.0.0.0\r\na=mid:" + str((int)i + 1) + "\r\na=setup:actpass\r\n"
                  "a=ice-ufrag:" + mUser + "\r\na=ice-pwd:" + mPassword + "\r\na=fingerprint:sha-256 " + mPrint + "\r\n"
                  "a=rtcp-mux\r\n";
        if (sound) places += "a=recvonly\r\na=rtpmap:" + opus + " opus/48000/2\r\na=fmtp:" + opus + " minptime=10;useinbandfec=1\r\n";
        else if (mPlaces[i] == 'v') places += std::string("a=recvonly\r\n") + H264 + VP8;
        else places += std::string("a=sendonly\r\na=msid:voice video0\r\n") + H264 + VP8 +
                       "a=ssrc:" + source + " cname:voice\r\na=ssrc:" + source + " msid:voice video0\r\n";
    }
    return "v=0\r\no=- " + str(mSource) + " " + str(++mOffers + 1) + " IN IP4 127.0.0.1\r\ns=-\r\nt=0 0\r\n"
           "a=group:BUNDLE " + bundle + "\r\na=msid-semantic: WMS voice\r\n"
           "m=audio " + str(ntohs(mHost.port)) + " UDP/TLS/RTP/SAVPF " + opus + "\r\n"
           "c=IN IP4 " + ipText(mHost.ip) + "\r\na=rtcp:9 IN IP4 0.0.0.0\r\na=mid:0\r\na=setup:actpass\r\n" + ours + places;
}

bool CallLink::setRoomAnswer(const std::string &sdp)
{
    // The connection stays the same when it is offered again
    if (mState == Waiting && !setAnswer(sdp)) return false;
    mTracks.clear();
    const size_t ours = mPlaces.find('c');
    const std::string camera = ours == std::string::npos ? std::string() : str((int)ours + 1);
    mVideoPayload = mPlaces.find_first_of("vc") == std::string::npos ? -1 : 102; // the server keeps our number
    mVideoWanted = false;
    for (size_t at = sdp.find("\nm="); at != std::string::npos; ) {
        size_t next = sdp.find("\nm=", at + 1);
        const std::string part = sdp.substr(at + 1, next == std::string::npos ? next : next - at);
        // "a=msid:<stream> <track>", and "a=ssrc:<source> cname:..."
        std::istringstream msid(line(part, "a=msid:"));
        std::string stream, track;
        msid >> stream >> track;
        const std::string source = line(part, "a=ssrc:");
        if (!track.empty() && !source.empty()) mTracks[strtoul(source.c_str(), 0, 10)] = track;
        if (!camera.empty() && line(part, "a=mid:") == camera)
            mVideoWanted = part.compare(0, 10, "m=video 0 ") != 0 && part.find("a=rtpmap:102 ") != std::string::npos;
        at = next;
    }
    return true;
}

std::string CallLink::trackOf(unsigned int source) const
{
    std::map<unsigned int, std::string>::const_iterator track = mTracks.find(source);
    return track == mTracks.end() ? std::string() : track->second;
}

void CallLink::forgetVideo()
{
    if (mVideoNumber >= 0) mVideoBefore[mVideoSource] = std::make_pair(mVideoNumber, mVideoRound);
    mVideoNumber = -1;
    mVideoHeld.clear();
    mMissing.clear();
    mVideoNext = -1;        // so no reports about it
    mVideoUnit.clear();
    mVideoUnits.clear();
    mVideoFrag = mVideoKey = mVideoSkip = mAskKey = false;
    mTheirClock = 0;
}

void CallLink::setVideoFrom(const std::string &track)
{
    if (track == mVideoTrack) return;
    mVideoTrack = track;
    forgetVideo();
}

bool CallLink::setOffer(const std::string &sdp)
{
    if (!readOther(sdp)) return false;
    mCalled = true;
    mActive = line(sdp, "a=setup:") != "active"; // we begin the handshake if we may
    if (mActive) SSL_set_connect_state(mSsl);
    else SSL_set_accept_state(mSsl);

    // Every part of the offer needs an answer in its place. We take the first with sound,
    // and the first with H.264 video, in both directions if they take ours. That only
    // says that we may send: nothing goes out until the camera is turned on. The others,
    // such as data, are refused.
    const Address &best = mOutside.ip ? mOutside : mHost;
    std::string parts, sound, video;
    bool taken = false, videoTaken = false;
    for (size_t at = sdp.find("\nm="); at != std::string::npos; ) {
        size_t next = sdp.find("\nm=", at + 1);
        const std::string part = sdp.substr(at + 1, next == std::string::npos ? next : next - at);
        const std::string mid = line(part, "a=mid:"), middle = mid.empty() ? mid : "a=mid:" + mid + "\r\n";
        std::istringstream words(part);
        std::string kind, port, protocol, format;
        words >> kind >> port >> protocol >> format;
        if (!taken && kind == "m=audio") {
            taken = true;
            sound = mid;
            parts += "m=audio " + str(ntohs(best.port)) + " " + protocol + " " + str(mPayload) + "\r\n"
                     "c=IN IP4 " + ipText(best.ip) + "\r\na=rtcp:9 IN IP4 0.0.0.0\r\n" + middle +
                     "a=setup:" + (mActive ? "active" : "passive") + "\r\n" + ourPart();
        } else if (!videoTaken && kind == "m=video" && mVideoPayload >= 0) {
            // No transport of its own: it is bundled with the sound. "nack pli" and "ccm fir"
            // are how they may ask for a whole picture, see handleReport().
            const std::string number = str(mVideoPayload), source = str(mVideoOutSource);
            videoTaken = true;
            video = mid;
            parts += "m=video " + str(ntohs(best.port)) + " " + protocol + " " + str(mVideoPayload) + "\r\n"
                     "c=IN IP4 " + ipText(best.ip) + "\r\n" + VIDEO_LIMIT + "a=rtcp:9 IN IP4 0.0.0.0\r\n" + middle +
                     (mVideoWanted ? std::string(mVideoComes ? "a=sendrecv" : "a=sendonly") + "\r\na=msid:voice video0\r\n" : std::string("a=recvonly\r\n")) +
                     "a=rtcp-mux\r\na=rtpmap:" + number + " H264/90000\r\n"
                     "a=rtcp-fb:" + number + " nack pli\r\na=rtcp-fb:" + number + " ccm fir\r\na=rtcp-fb:" + number + " goog-remb\r\na=rtcp-fb:" + number + " nack\r\n" +
                     (mVideoFmtp.empty() ? std::string() : "a=fmtp:" + number + " " + mVideoFmtp + "\r\n") +
                     (mVideoWanted ? "a=ssrc:" + source + " cname:voice\r\na=ssrc:" + source + " msid:voice video0\r\n"
                                   : std::string());
        } else {
            parts += kind + " 0 " + protocol + " " + format + "\r\nc=IN IP4 0.0.0.0\r\n" + middle + "a=inactive\r\n";
        }
        at = next;
    }
    if (!taken) {
        fail(NotUnderstood, "the call has no sound");
        return false;
    }
    const std::string bundle = sound + (video.empty() ? "" : (sound.empty() ? "" : " ") + video);
    mAnswer = "v=0\r\no=- " + str(mSource) + " 2 IN IP4 127.0.0.1\r\ns=-\r\nt=0 0\r\n" +
              (bundle.empty() ? "" : "a=group:BUNDLE " + bundle + "\r\n") + "a=msid-semantic: WMS voice\r\n" + parts;
    return true;
}

void CallLink::step(int ms)
{
    if (mSocket < 0) return;
    fd_set set;
    FD_ZERO(&set);
    FD_SET(mSocket, &set);
    timeval wait;
    wait.tv_sec  = ms / 1000;
    wait.tv_usec = ms % 1000 * 1000;
    if (select(mSocket + 1, &set, 0, 0, &wait) > 0) {
        char buffer[2048];
        for (int i = 0; i < 50 && mSocket >= 0; i++) {
            sockaddr_in from;
            socklen_t size = sizeof from;
            int got = recvfrom(mSocket, buffer, sizeof buffer, 0, reinterpret_cast<sockaddr *>(&from), &size);
            if (got <= 0) break;
            Address address;
            address.ip   = from.sin_addr.s_addr;
            address.port = from.sin_port;
            handle(address, std::string(buffer, got));
        }
    }

    double now = seconds();
    if (mState == Waiting && mOutside.ip && now - mServerAsked > 10) askServer(); // keeps the router's door open
    // The relay: ask again if an answer is missing, and keep the place alive
    if (mTurn.server.ip && !mTurn.ready && !mTurn.failed && now - mTurn.asked > 0.5) turnAsk();
    if (mTurn.ready && mState != Idle && mState != Ended && mState != Failed) turnRefresh();
    if (mState == Connecting || mState == Securing) {
        if (now - mStarted > PATIENCE) {
            if (mState == Connecting) fail(NoWay, "no way to the other side was found");
            else fail(NotFinished, "the handshake was not finished");
            return;
        }
    }
    if (mState == Connecting && now - mChecked > 0.1) {
        mChecked = now;
        for (size_t i = 0; i < mWays.size(); i++) {
            sendCheck(mWays[i]);
            if (mTurn.ready && !mWays[i].relay) {
                Address viaRelay = mWays[i];
                viaRelay.relay = true;
                sendCheck(viaRelay); // the same check through the relay, as a fallback
            }
        }
    }
    if ((mState == Securing || mState == Talking) && now - mChecked > (mWayProven ? 2 : 0.1)) {
        mChecked = now;
        sendCheck(mWay);
    }
    if (mState == Securing) {
        DTLSv1_handle_timeout(mSsl);
        flushHandshake();
    }
    if (mState == Talking && mVideoNext >= 0) {
        sortVideo(); // for a packet that was waited for long enough
        const bool ask = mAskKey && now - mAskedAt > 0.5; // time for the last one to be answered
        const bool full = now - mReported > 1;
        const std::string missing = missingVideo();
        if (ask || full || !missing.empty()) sendReport(full, ask, missing);
    }
    if (mState == Talking && now - mHeard > SILENCE) {
        note("Nothing was heard for " + str((int)SILENCE) + " s");
        mAbout = "the connection was lost";
        mTrouble = Lost;
        mState = Ended;
    }
    while (mCheckTimes.size() > 200) { // answers that never came
        std::map<std::string, double>::iterator oldest = mCheckTimes.begin(), it = oldest;
        for (; it != mCheckTimes.end(); ++it)
            if (it->second < oldest->second) oldest = it;
        mChecks.erase(oldest->first);
        mCheckTimes.erase(oldest);
    }
}

void CallLink::handle(const Address &from, const std::string &data)
{
    // From the relay: a Data indication or ChannelData, with the peer's address inside
    if (mTurn.ready && from == mTurn.server && data.size() >= 4) {
        Byte first = data[0];
        if (first >= 0x40 && first < 0x80) {
            // ChannelData: the channel number, the length, then the packet
            int channelNumber = read(data, 0, 2);
            size_t size = read(data, 2, 2);
            std::map<int, Address>::const_iterator peer = mTurn.channels.find(channelNumber);
            if (peer != mTurn.channels.end() && data.size() >= 4 + size) {
                Address real = peer->second;
                real.relay = true;
                handle(real, data.substr(4, size));
            }
            return;
        }
        if (first < 4 && data.size() >= 20) {
            int type = read(data, 0, 2);
            if (type == DATA) {
                // A Data indication: the peer's address and the packet are in attributes
                size_t length = read(data, 2, 2);
                if (data.size() != 20 + length) return;
                Address peer;
                std::string payload;
                for (size_t at = 20; at + 4 <= data.size(); ) {
                    int kind = read(data, at, 2);
                    size_t size = read(data, at + 2, 2);
                    if (at + 4 + size > data.size()) return;
                    if (kind == PEER && size == 8 && data[at + 4 + 1] == 1) {
                        peer.port = htons(read(data, at + 4 + 2, 2) ^ 0x2112);
                        peer.ip   = htonl(read(data, at + 4 + 4, 4) ^ 0x2112A442);
                    } else if (kind == DATA_ATTR) {
                        payload = data.substr(at + 4, size);
                    }
                    at += 4 + size + (4 - size % 4) % 4;
                }
                if (peer.ip && !payload.empty()) {
                    peer.relay = true;
                    handle(peer, payload);
                }
                return;
            }
        }
    }
    Byte first = data[0];
    if (first < 4) {
        handleStun(from, data);
        return;
    }
    // Everything else only counts from where someone knew the password
    if (!mWayKnown || !(from == mWay || std::find(mWays.begin(), mWays.end(), from) != mWays.end())) return;
    if (first >= 20 && first < 64) {
        if (mState != Securing && mState != Talking) return;
        BIO_write(SSL_get_rbio(mSsl), data.data(), data.size());
        handshake();
    } else if (first >= 128 && first < 192 && data.size() >= 12) {
        int kind = (Byte)data[1];
        if (kind < 192 || kind > 223) {
            // Bundled, so the payload type says which part it is
            if (mVideoPayload >= 0 && ((kind & 127) == mVideoPayload || (mRoom && (kind & 127) == VP8_PAYLOAD))) {
                if (!mRoom || (!mVideoTrack.empty() && trackOf(read(data, 8, 4)) == mVideoTrack)) handleVideo(data);
            }
            else handleSound(data);
        } else {
            handleReport(data);
        }
    }
}

// ---------------------------------------------------------------------------
// STUN and ICE: RFC 5389 and RFC 8445. The other side is found by sending it something from
// here while it does the same, which opens the way through both routers.
// ---------------------------------------------------------------------------

std::string CallLink::stun(int type, const std::string &id, const std::string &attributes, const std::string &password) const
{
    std::string body = attributes;
    if (!password.empty()) {
        // Each of the two is made as if it was the last, so the length changes
        body += attribute(INTEGRITY, hmac(password, number(type, 2) + number(body.size() + 24, 2) + COOKIE + id + body));
        unsigned int crc = crc32(number(type, 2) + number(body.size() + 8, 2) + COOKIE + id + body) ^ 0x5354554E;
        body += attribute(FINGERPRINT, number(crc, 4));
    }
    return number(type, 2) + number(body.size(), 2) + COOKIE + id + body;
}

// A request to the relay, RFC 5766. withLogin: with USERNAME, REALM, NONCE and the
// signature, whose key is MD5 of "user:realm:password" (the long-term mechanism).
std::string CallLink::turnStun(int type, const std::string &id, const std::string &attributes, bool withLogin) const
{
    std::string body = attributes;
    if (withLogin) {
        body += attribute(USERNAME, mTurn.user) + attribute(REALM, mTurn.realm) + attribute(NONCE, mTurn.nonce);
        body += attribute(INTEGRITY, hmac(mTurn.key, number(type, 2) + number(body.size() + 24, 2) + COOKIE + id + body));
        unsigned int crc = crc32(number(type, 2) + number(body.size() + 8, 2) + COOKIE + id + body) ^ 0x5354554E;
        body += attribute(FINGERPRINT, number(crc, 4));
    }
    return number(type, 2) + number(body.size(), 2) + COOKIE + id + body;
}

// Begin or continue taking a place on the relay. The first ask is without a login; the
// answer is an error 401 with the realm and the nonce. Error 438 means a new nonce.
void CallLink::turnAsk()
{
    mTurn.asked = seconds();
    mTurn.pending = randomBytes(12);
    // REQUESTED-TRANSPORT: UDP (17) in the first byte, the rest is free
    const std::string attributes = attribute(REQUESTED_TRANSPORT, std::string("\x11\0\0\0", 4)) +
                                   attribute(LIFETIME, number(600, 4));
    sendTo(mTurn.server, turnStun(ALLOCATE, mTurn.pending, attributes, mTurn.tries > 0));
}

// Allow the relay to send from and to this peer. Lasts five minutes and is refreshed.
void CallLink::turnPermission(const Address &peer)
{
    Address plain = peer;
    plain.relay = false;
    double now = seconds();
    std::map<Address, double>::iterator known = mTurn.permissions.find(plain);
    if (known != mTurn.permissions.end() && now < known->second - 60) return; // still fresh
    if (!mTurn.ready) return;
    mTurn.permissions[plain] = now + 300;
    std::string id = randomBytes(12);
    const std::string at = attribute(PEER, std::string("\0\1", 2) + number(ntohs(plain.port) ^ 0x2112, 2) +
                                              number(ntohl(plain.ip) ^ 0x2112A442, 4));
    sendTo(mTurn.server, turnStun(PERMISSION, id, at, true));
}

// Bind a channel to the peer, so that packets are smaller than with Send indications.
void CallLink::turnChannel(const Address &peer)
{
    Address plain = peer;
    plain.relay = false;
    if (mTurn.channelOf.count(plain) || !mTurn.ready) return;
    int channelNumber = 0x4000 + (int)mTurn.channels.size();
    while (mTurn.channels.count(channelNumber)) channelNumber++;
    if (channelNumber > 0x7FFF) return;
    std::string id = randomBytes(12);
    const std::string at = attribute(CHANNEL_NUMBER, ::number(channelNumber, 2) + std::string("\0\0", 2)) +
                           attribute(PEER, std::string("\0\1", 2) + number(ntohs(plain.port) ^ 0x2112, 2) +
                                              number(ntohl(plain.ip) ^ 0x2112A442, 4));
    sendTo(mTurn.server, turnStun(CHANNEL_BIND, id, at, true));
    mTurn.channels[channelNumber] = plain; // provisionally, until the answer comes
    mTurn.channelOf[plain] = channelNumber;
}

// Keep the place and the permissions alive.
void CallLink::turnRefresh()
{
    if (!mTurn.ready) return;
    double now = seconds();
    if (now > mTurn.lifetime - 60) {
        std::string id = randomBytes(12);
        sendTo(mTurn.server, turnStun(REFRESH, id, attribute(LIFETIME, number(600, 4)), true));
        mTurn.lifetime = now + 600;
    }
    if (now - mTurn.refreshed > 240) { // permissions last 5 minutes
        mTurn.refreshed = now;
        for (std::map<Address, double>::iterator it = mTurn.permissions.begin(); it != mTurn.permissions.end(); ++it) {
            std::string id = randomBytes(12);
            const std::string at = attribute(PEER, std::string("\0\1", 2) + number(ntohs(it->first.port) ^ 0x2112, 2) +
                                                      number(ntohl(it->first.ip) ^ 0x2112A442, 4));
            sendTo(mTurn.server, turnStun(PERMISSION, id, at, true));
            it->second = now + 300;
        }
    }
}

void CallLink::askServer()
{
    mServerAsked = seconds();
    mServerId = randomBytes(12);
    sendTo(mServer, stun(BINDING, mServerId, std::string(), std::string()));
}

void CallLink::sendCheck(const Address &to)
{
    std::string id = randomBytes(12);
    mChecks[id] = to;
    mCheckTimes[id] = seconds();
    // Who called decides which way is used. We take the first that works.
    const std::string lot = mUser.substr(0, 8); // only has to differ from theirs
    sendTo(to, stun(BINDING, id, attribute(USERNAME, mTheirUser + ":" + mUser) + attribute(PRIORITY, number(1845501695, 4)) +
                                 attribute(mCalled ? CONTROLLED : CONTROLLING, lot) +
                                 (mCalled ? std::string() : attribute(USE_IT, std::string())),
                    mTheirPassword));
}

void CallLink::handleStun(const Address &from, const std::string &data)
{
    if (data.size() < 20 || data.compare(4, 4, COOKIE) != 0) return;
    size_t length = read(data, 2, 2);
    if (data.size() != 20 + length) return;
    int type = read(data, 0, 2);
    const std::string id = data.substr(8, 12);

    std::map<int, std::string> attributes;
    size_t signedTo = 0;
    for (size_t at = 20; at + 4 <= data.size(); ) {
        int kind = read(data, at, 2);
        size_t size = read(data, at + 2, 2);
        if (at + 4 + size > data.size()) return;
        if (kind == INTEGRITY && !signedTo) signedTo = at;
        else if (signedTo && kind != FINGERPRINT) break; // not covered by the signature
        attributes[kind] = data.substr(at + 4, size);
        at += 4 + size + (4 - size % 4) % 4;
    }

    // Answers of the relay. Their signature is made with the relay's key, not the one of the call.
    if (mTurn.server.ip && from == mTurn.server) {
        if (type == ALLOCATE_ERR && id == mTurn.pending) {
            // ERROR-CODE: two bytes free, then the class and the number, each in one byte
            int error = attributes.count(ERROR_CODE) && attributes[ERROR_CODE].size() >= 4
                      ? (Byte)attributes[ERROR_CODE][2] * 100 + (Byte)attributes[ERROR_CODE][3] : 0;
            if (error == 401 && mTurn.tries == 0) {
                // The first answer names the realm and the nonce, and asks for a login
                mTurn.realm = attributes[REALM];
                mTurn.nonce = attributes[NONCE];
                mTurn.key   = md5(mTurn.user + ":" + mTurn.realm + ":" + mTurn.password);
                mTurn.tries = 1;
                turnAsk();
            } else if (error == 438 && mTurn.tries > 0) {
                // The nonce is stale; take the new one and ask again
                mTurn.nonce = attributes[NONCE];
                mTurn.key   = md5(mTurn.user + ":" + mTurn.realm + ":" + mTurn.password);
                if (mTurn.tries < 2) { mTurn.tries = 2; turnAsk(); }
                else mTurn.failed = true;
            } else {
                mTurn.failed = true;
            }
            return;
        }
        if (type == ALLOCATE_OK && id == mTurn.pending) {
            const std::string &value = attributes[RELAYED];
            if (value.size() == 8 && value[1] == 1) {
                mTurn.relayed.port = htons(read(value, 2, 2) ^ 0x2112);
                mTurn.relayed.ip   = htonl(read(value, 4, 4) ^ 0x2112A442);
                mTurn.lifetime = seconds() + (attributes.count(LIFETIME) && attributes[LIFETIME].size() == 4
                                ? read(attributes[LIFETIME], 0, 4) : 600);
                mTurn.ready = true;
                mTurn.refreshed = seconds();
            } else {
                mTurn.failed = true;
            }
            return;
        }
        if (type == REFRESH_OK) {
            if (attributes.count(LIFETIME) && attributes[LIFETIME].size() == 4)
                mTurn.lifetime = seconds() + read(attributes[LIFETIME], 0, 4);
            return;
        }
        // PERMISSION_OK and CHANNEL_BIND_OK need nothing; the maps were set when asking
        if (type == PERMISSION_OK || type == CHANNEL_BIND_OK) return;
    }

    if (type == BINDING_OK && !mServerId.empty() && id == mServerId && from == mServer) {
        const std::string &value = attributes[OUTSIDE];
        if (value.size() == 8 && value[1] == 1) {
            mOutside.port = htons(read(value, 2, 2) ^ 0x2112);
            mOutside.ip   = htonl(read(value, 4, 4) ^ 0x2112A442);
        }
        return;
    }
    if (mTheirPassword.empty() || !signedTo) return;
    const std::string &password = type == BINDING ? mPassword : mTheirPassword;
    if (!same(attributes[INTEGRITY], hmac(password, data.substr(0, 2) + number(signedTo + 4, 2) + data.substr(4, signedTo - 4)))) {
        mRefused++;
        return;
    }

    if (type == BINDING) {
        if (attributes[USERNAME] != mUser + ":" + mTheirUser) return;
        sendTo(from, stun(BINDING_OK, id, attribute(OUTSIDE, std::string("\0\1", 2) + number(ntohs(from.port) ^ 0x2112, 2) +
                                                             number(ntohl(from.ip) ^ 0x2112A442, 4)), mPassword));
        mHeard = seconds();
        if (std::find(mWays.begin(), mWays.end(), from) == mWays.end() && mWays.size() < 30) {
            mWays.push_back(from); // their router uses another port for us
            if (mState == Connecting) sendCheck(from);
        }
        if (!mWayKnown) {
            mWay = from;
            mWayKnown = true;
        }
        if (mCalled && attributes.count(USE_IT)) {
            mWished = from;
            if (std::find(mWorking.begin(), mWorking.end(), from) != mWorking.end()) useWay(from);
        }
        return;
    }
    if (type != BINDING_OK || !mChecks.count(id) || !(mChecks[id] == from)) return;
    mChecks.erase(id);
    mCheckTimes.erase(id);
    mHeard = seconds();
    if (std::find(mWorking.begin(), mWorking.end(), from) == mWorking.end()) mWorking.push_back(from);
    if (mCalled ? mWished == from : !mWayProven) useWay(from);
}

void CallLink::useWay(const Address &from)
{
    mWay = from; // it can change during the call, if they wish
    mWayKnown = mWayProven = true;
    if (mState == Connecting) {
        note("A way was found after " + str((int)((seconds() - mStarted) * 1000)) + " ms, " +
             (from.relay ? "through the relay" :
              from.ip == mOutside.ip ? "in the same network" : "over the internet"));
        mStarted = seconds();
        mState = Securing;
        handshake();
    }
}

// ---------------------------------------------------------------------------
// DTLS: the keys for the sound. Who the other side is follows from the fingerprint of its
// certificate, which came with the answer.
// ---------------------------------------------------------------------------

static int acceptAny(int, X509_STORE_CTX *) { return 1; } // see finishHandshake()

// The phone's OpenSSL is newer than the SDK's, which only knows DTLS 1.0. Browsers want 1.2.
static const SSL_METHOD *newestDtls()
{
#ifdef _WIN32
    return DTLS_method();
#elif OPENSSL_VERSION_NUMBER >= 0x10100000L // for the tests on Linux
    return DTLS_method();
#else
    typedef const SSL_METHOD *(*Method)();
    Method newest = reinterpret_cast<Method>(dlsym(RTLD_DEFAULT, "DTLS_method"));
    return newest ? newest() : DTLSv1_method();
#endif
}

// With Trellis, the phone's OpenSSL is 1.1.1. What the SDK's headers do themselves by looking into
// a certificate would crash there, and the options have a function.
static ASN1_TIME *validity(X509 *cert, bool end)
{
#if !defined(_WIN32) && OPENSSL_VERSION_NUMBER < 0x10100000L
    typedef ASN1_TIME *(*Get)(const X509 *);
    Get get = reinterpret_cast<Get>(dlsym(RTLD_DEFAULT, end ? "X509_getm_notAfter" : "X509_getm_notBefore"));
    if (get) return get(cert);
#endif
    return end ? X509_get_notAfter(cert) : X509_get_notBefore(cert);
}

static void setOptions(SSL_CTX *context, unsigned long options)
{
#if !defined(_WIN32) && OPENSSL_VERSION_NUMBER < 0x10100000L
    typedef unsigned long (*Set)(SSL_CTX *, unsigned long);
    Set set = reinterpret_cast<Set>(dlsym(RTLD_DEFAULT, "SSL_CTX_set_options"));
    if (set) { set(context, options); return; }
#endif
    SSL_CTX_set_options(context, options);
}

bool CallLink::prepareHandshake()
{
    mContext = SSL_CTX_new(newestDtls());
    if (!mContext) return false;
    EC_KEY *ec = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    EVP_PKEY *key = EVP_PKEY_new();
    X509 *cert = X509_new();
    bool ok = ec && key && cert;
    if (ok) {
        EC_KEY_set_asn1_flag(ec, OPENSSL_EC_NAMED_CURVE);
        ok = EC_KEY_generate_key(ec) == 1 && EVP_PKEY_set1_EC_KEY(key, ec) == 1;
    }
    if (ok) {
        X509_set_version(cert, 2);
        ASN1_INTEGER_set(X509_get_serialNumber(cert), 1);
        X509_gmtime_adj(validity(cert, false), -86400);
        X509_gmtime_adj(validity(cert, true), 30 * 86400);
        X509_set_pubkey(cert, key);
        X509_NAME *name = const_cast<X509_NAME *>(X509_get_subject_name(cert)); // newer ones say const
        X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const Byte *>("call"), -1, -1, 0);
        X509_set_issuer_name(cert, name);
        ok = X509_sign(cert, key, EVP_sha256()) > 0 && SSL_CTX_use_certificate(mContext, cert) == 1 &&
             SSL_CTX_use_PrivateKey(mContext, key) == 1;
        mPrint = printOf(cert);
    }
    if (ok) {
        SSL_CTX_set_tmp_ecdh(mContext, ec);
        setOptions(mContext, SSL_OP_SINGLE_ECDH_USE | SSL_OP_NO_QUERY_MTU | SSL_OP_NO_TICKET);
        SSL_CTX_set_read_ahead(mContext, 1);
        SSL_CTX_set_verify(mContext, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, acceptAny);
        ok = SSL_CTX_set_cipher_list(mContext, "ECDHE+AESGCM:ECDHE+AES:!aNULL:!eNULL") == 1 &&
             SSL_CTX_set_tlsext_use_srtp(mContext, "SRTP_AES128_CM_SHA1_80") == 0; // 0 is success here
    }
    X509_free(cert);
    EVP_PKEY_free(key);
    EC_KEY_free(ec);
    if (!ok || !(mSsl = SSL_new(mContext))) return false;
    BIO *in = BIO_new(BIO_s_mem()), *out = BIO_new(BIO_s_mem());
    BIO_set_mem_eof_return(in, -1); // empty means wait, not the end
    BIO_set_mem_eof_return(out, -1);
    SSL_set_bio(mSsl, in, out);
    SSL_set_mtu(mSsl, MOST);
    return true;
}

void CallLink::handshake()
{
    ERR_clear_error();
    if (mSecure) {
        // The last part again, or the other side hangs up
        char rest[2048];
        int got = SSL_read(mSsl, rest, sizeof rest);
        if (got <= 0 && SSL_get_error(mSsl, got) == SSL_ERROR_ZERO_RETURN && mState == Talking) {
            mAbout = "the other side hung up";
            mState = Ended;
        }
        flushHandshake();
        return;
    }
    int result = SSL_do_handshake(mSsl);
    int why = SSL_get_error(mSsl, result);
    flushHandshake();
    if (result == 1) {
        if (!finishHandshake()) return;
        mSecure = true;
        mHeard = seconds();
        mState = Talking;
    } else if (why != SSL_ERROR_WANT_READ && why != SSL_ERROR_WANT_WRITE) {
        char reason[200] = "no reason given";
        unsigned long error = ERR_get_error();
        if (error) ERR_error_string_n(error, reason, sizeof reason);
        fail(NotSecure, std::string("handshake: ") + reason);
    }
}

// OpenSSL leaves several parts behind each other, and each packet has to have whole ones
void CallLink::flushHandshake()
{
    std::string all, packet;
    char buffer[4096];
    for (int got; (got = BIO_read(SSL_get_wbio(mSsl), buffer, sizeof buffer)) > 0; ) all.append(buffer, got);
    for (size_t at = 0; at + 13 <= all.size(); ) {
        size_t size = 13 + read(all, at + 11, 2);
        if (!packet.empty() && packet.size() + size > MOST) {
            sendTo(mWay, packet);
            packet.clear();
        }
        packet += all.substr(at, size);
        at += size;
    }
    if (!packet.empty()) sendTo(mWay, packet);
}

bool CallLink::finishHandshake()
{
    X509 *certificate = SSL_get_peer_certificate(mSsl);
    std::string print = printOf(certificate);
    X509_free(certificate);
    if (print.empty() || !same(print, mTheirPrint)) {
        fail(NotSecure, "the other side is not who answered");
        return false;
    }
    const char *label = "EXTRACTOR-dtls_srtp";
    Byte keys[60];
    SRTP_PROTECTION_PROFILE *profile = SSL_get_selected_srtp_profile(mSsl);
    if (!profile || SSL_export_keying_material(mSsl, keys, sizeof keys, label, strlen(label), 0, 0, 0) != 1) {
        fail(NotSecure, "no keys for the sound");
        return false;
    }
    // Both keys, then both salts, first those of who began
    (mActive ? mOurs : mTheirs).derive(keys, keys + 32, 0);
    (mActive ? mTheirs : mOurs).derive(keys + 16, keys + 46, 0);
    mOurReports.derive(mActive ? keys : keys + 16, mActive ? keys + 32 : keys + 46, 3);
    mTheirReports.derive(mActive ? keys + 16 : keys, mActive ? keys + 46 : keys + 32, 3);
    OPENSSL_cleanse(keys, sizeof keys);
    mAbout = std::string(SSL_get_version(mSsl)) + ", " + SSL_get_cipher_name(mSsl);
    note("Secure after " + str((int)((seconds() - mStarted) * 1000)) + " ms: " + mAbout);
    return true;
}

// ---------------------------------------------------------------------------
// SRTP: RFC 3711, with AES_CM_128_HMAC_SHA1_80
// ---------------------------------------------------------------------------

static void aesCtr(const Byte *key, const Byte *iv, Byte *data, int size)
{
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int length = 0;
    EVP_EncryptInit_ex(ctx, EVP_aes_128_ctr(), 0, key, iv);
    EVP_EncryptUpdate(ctx, data, &length, data, size);
    EVP_CIPHER_CTX_free(ctx);
}

void CallLink::SrtpKeys::derive(const Byte *key, const Byte *masterSalt, int first)
{
    Byte *out[] = { cipher, auth, salt };
    const int sizes[] = { sizeof cipher, sizeof auth, sizeof salt };
    for (int label = 0; label < 3; label++) {
        Byte iv[16] = { 0 };
        memcpy(iv, masterSalt, 14);
        iv[7] ^= first + label;
        memset(out[label], 0, sizes[label]);
        aesCtr(key, iv, out[label], sizes[label]);
    }
}

// The same in both directions. round: how often the number of the packet began again.
void CallLink::crypt(const SrtpKeys &keys, std::string &packet, size_t header, unsigned int round)
{
    Byte iv[16] = { 0 };
    memcpy(iv, keys.salt, 14);
    for (int i = 0; i < 4; i++) {
        iv[4 + i] ^= (Byte)packet[8 + i];
        iv[8 + i] ^= (Byte)(round >> (24 - 8 * i));
    }
    iv[12] ^= (Byte)packet[2];
    iv[13] ^= (Byte)packet[3];
    aesCtr(keys.cipher, iv, reinterpret_cast<Byte *>(&packet[0]) + header, packet.size() - header);
}

std::string CallLink::tag(const SrtpKeys &keys, const std::string &packet, unsigned int round)
{
    return hmac(text(keys.auth, sizeof keys.auth), packet + number(round, 4)).substr(0, 10);
}

void CallLink::send(const std::string &opus)
{
    mTime += 960; // in 48000ths of a second, whatever the microphone does
    if (mState != Talking || opus.empty()) return;
    std::string packet = number(0x80, 1) + number(mPayload, 1) + number(mNumber, 2) + number(mTime, 4) + number(mSource, 4) + opus;
    crypt(mOurs, packet, 12, mRound);
    packet += tag(mOurs, packet, mRound);
    sendTo(mWay, packet);
    mSent++;
    if (++mNumber > 0xFFFF) {
        mNumber = 0;
        mRound++;
    }
}

void CallLink::handleSound(const std::string &data)
{
    if (!mSecure || data.size() < 12 + 10) return;
    std::string packet = data.substr(0, data.size() - 10);
    int value = read(packet, 2, 2);
    unsigned int source = read(packet, 8, 4);

    // Which round the number is from: the one that makes it closest to the last
    std::map<unsigned int, Heard>::const_iterator known = mHeardFrom.find(source);
    bool fresh = known == mHeardFrom.end();
    Heard heard = { value, 0, 1 };
    if (!fresh) heard = known->second;
    unsigned int round = heard.round;
    int ahead = 1;
    if (!fresh) {
        if (heard.number < 0x8000 && value - heard.number > 0x8000) {
            if (round == 0) return;
            round--;
        } else if (heard.number >= 0x8000 && heard.number - 0x8000 > value) {
            round++;
        }
        ahead = (int)(round - heard.round) * 0x10000 + value - heard.number;
        if (ahead <= 0 && (ahead <= -64 || (heard.seen >> -ahead & 1))) return; // too old, or had it already
    }
    if (!same(tag(mTheirs, packet, round), data.substr(data.size() - 10))) {
        mRefused++;
        return;
    }
    if (fresh) {
        if (!mRoom) mHeardFrom.clear(); // a new source replaces the one before
        if (mHeardFrom.size() >= 200) return;
    } else if (ahead > 0) {
        heard.seen = ahead >= 64 ? 1 : heard.seen << ahead | 1;
    } else {
        heard.seen |= 1ULL << -ahead;
    }
    if (fresh || ahead > 0) {
        heard.number = value;
        heard.round  = round;
    }
    mHeardFrom[source] = heard;
    mHeard = seconds();

    // Behind the fixed part there can be others that spoke, and additions
    size_t header = 12 + ((Byte)packet[0] & 15) * 4;
    if ((Byte)packet[0] & 16) {
        if (packet.size() < header + 4) return;
        header += 4 + read(packet, header + 2, 2) * 4;
    }
    if (packet.size() <= header || ((Byte)packet[1] & 127) != mPayload) return;
    crypt(mTheirs, packet, header, round);
    size_t end = packet.size();
    if ((Byte)packet[0] & 32) { // filled up; the last byte says how far
        size_t filled = (Byte)packet[end - 1];
        if (filled == 0 || filled > end - header) return;
        end -= filled;
    }
    mReceived++;
    if (mPieces.size() >= 500) return; // nobody takes them
    Piece piece;
    piece.number = (int)(round * 0x10000 + value);
    piece.source = source;
    piece.opus   = packet.substr(header, end - header);
    if (!piece.opus.empty()) mPieces.push_back(piece);
}

// One picture, cut into packets as RFC 6184 says: a NAL unit that fits goes as it is, a larger
// one in pieces (FU-A). The marker bit is on the last packet of the picture.
void CallLink::sendVideo(const std::string &unit, double ms, bool whole)
{
    if (mState != Talking || !mVideoWanted) return;
    static const size_t ROOM = 1100; // with the encryption, and perhaps a relay, below what every network takes
    const unsigned int time = mVideoOutTime + (unsigned int)(unsigned long long)(ms * 90);

    // Where the NAL units are, without their start codes and the zeros before those
    std::vector<std::pair<size_t, size_t> > units;
    const size_t none = std::string::npos;
    static const std::string START("\x00\x00\x01", 3);
    for (size_t at = unit.find(START); at != none; ) {
        const size_t begin = at + 3;
        at = unit.find(START, begin);
        size_t end = at == none ? unit.size() : at;
        while (end > begin && unit[end - 1] == 0 && !(whole && at == none)) end--;
        if (end > begin) units.push_back(std::make_pair(begin, end - begin));
    }
    for (size_t i = 0; i < units.size(); i++) {
        const bool lastUnit = i + 1 == units.size();
        const size_t begin = units[i].first, size = units[i].second;
        if (size <= ROOM) {
            sendVideoPacket(unit.substr(begin, size), time, lastUnit);
            continue;
        }
        // The first byte is split up: its upper bits go before each piece, and the type after
        const Byte head = unit[begin];
        for (size_t at = 1; at < size; at += ROOM - 2) {
            const size_t part = std::min(ROOM - 2, size - at);
            const bool last = at + part == size;
            sendVideoPacket(number((head & 0xE0) | 28, 1) + number((at == 1 ? 128 : 0) | (last ? 64 : 0) | (head & 31), 1) +
                            unit.substr(begin + at, part), time, last && lastUnit);
        }
    }
}

void CallLink::sendVideoPacket(const std::string &payload, unsigned int time, bool last)
{
    std::string packet = number(0x80, 1) + number((last ? 128 : 0) | mVideoPayload, 1) + number(mVideoOutNumber, 2) +
                         number(time, 4) + number(mVideoOutSource, 4) + payload;
    crypt(mOurs, packet, 12, mVideoOutRound);
    packet += tag(mOurs, packet, mVideoOutRound);
    sendTo(mWay, packet);
    mVideoSent++;
    mVideoBits += packet.size() * 8;
    mAgainLeft = std::min(mAgainLeft + packet.size() * 2.0, mVideoRate / 4.0);
    SentPacket &past = mVideoPast[mVideoOutNumber % mVideoPast.size()];
    past.number = mVideoOutNumber;
    past.data   = packet;
    past.again  = 0;
    if (++mVideoOutNumber > 0xFFFF) {
        mVideoOutNumber = 0;
        mVideoOutRound++;
    }
}

// The very same packet, which is what the other side expects without a stream of its own for it
void CallLink::sendAgain(int number)
{
    SentPacket &past = mVideoPast[number % mVideoPast.size()];
    const double now = seconds();
    if (past.number != number || now - past.again < 0.15) return;
    // If the way is full, more of the same only makes it worse. A quarter of the rate at most.
    if (mAgainLeft < past.data.size() * 8) return;
    mAgainLeft -= past.data.size() * 8;
    past.again = now;
    sendTo(mWay, past.data);
    mSentAgain++;
    mVideoBits += past.data.size() * 8;
}

bool CallLink::takeKeyFrameWish()
{
    const bool wish = mWish;
    mWish = false;
    return wish;
}

// A report of the other side (SRTCP, RFC 3711 section 3.4). The only thing we look for is the
// wish for a whole picture: PLI (RFC 4585) or FIR (RFC 5104).
void CallLink::handleReport(const std::string &data)
{
    if (!mSecure || data.size() < 8 + 4 + 10) return;
    std::string packet = data.substr(0, data.size() - 10);
    if (!same(hmac(text(mTheirReports.auth, sizeof mTheirReports.auth), packet).substr(0, 10), data.substr(data.size() - 10))) {
        mRefused++;
        return;
    }
    // Its own number is at the end; the highest bit says whether it is encrypted
    const unsigned int index = read(packet, packet.size() - 4, 4);
    packet.erase(packet.size() - 4);
    if ((index & 0x7FFFFFFF) <= mLastReport) return; // had it already
    mLastReport = index & 0x7FFFFFFF;
    if ((index >> 31) && packet.size() > 8) {
        Byte iv[16] = { 0 };
        memcpy(iv, mTheirReports.salt, 14);
        for (int i = 0; i < 4; i++) {
            iv[4 + i]  ^= (Byte)packet[4 + i];
            iv[10 + i] ^= (Byte)((index & 0x7FFFFFFF) >> (24 - 8 * i));
        }
        aesCtr(mTheirReports.cipher, iv, reinterpret_cast<Byte *>(&packet[0]) + 8, packet.size() - 8);
    }
    // Several can come together
    for (size_t at = 0; at + 4 <= packet.size(); ) {
        const int form = (Byte)packet[at] & 31, kind = (Byte)packet[at + 1];
        const size_t size = 4 + read(packet, at + 2, 2) * 4;
        if (at + size > packet.size()) return;
        // How much of our video arrived there, in the reports of a sender or a receiver
        if (kind == 200 || kind == 201) {
            if (kind == 200 && size >= 28 && (unsigned int)read(packet, at + 4, 4) == mVideoSource) {
                mTheirClock = read(packet, at + 10, 4);
                mTheirClockCame = seconds();
            }
            size_t block = at + (kind == 200 ? 28 : 8);
            for (int i = 0; i < form && block + 24 <= at + size; i++, block += 24)
                if ((unsigned int)read(packet, block, 4) == mVideoOutSource) adaptRate((Byte)packet[block + 4] / 256.0);
        }
        // Packets that they miss (NACK, RFC 4585): one number, and 16 bits for those after it
        if (kind == 205 && form == 1 && size >= 16 && (unsigned int)read(packet, at + 8, 4) == mVideoOutSource) {
            for (size_t one = at + 12; one + 4 <= at + size; one += 4) {
                const int number = read(packet, one, 2), more = read(packet, one + 2, 2);
                sendAgain(number);
                for (int i = 0; i < 16; i++) if (more >> i & 1) sendAgain((number + 1 + i) & 0xFFFF);
            }
        }
        // What they think that the way to them can take: 6 bits say how often to double the other 18
        if (kind == 206 && form == 15 && size >= 20 && packet.compare(at + 12, 4, "REMB") == 0) {
            const unsigned int value = read(packet, at + 16, 4) & 0xFFFFFF;
            mTheirLimit = (double)(value & 0x3FFFF) * (double)(1ULL << std::min(value >> 18, 40u));
            adaptRate(0);
        }
        if (kind == 206 && ((form == 1 && size >= 12 && (unsigned int)read(packet, at + 8, 4) == mVideoOutSource) ||
                            (form == 4 && size >= 20 && (unsigned int)read(packet, at + 12, 4) == mVideoOutSource))) {
            mWish = true;
            mWishes++;
        }
        at += size;
    }
}

// Video, phase 1b. The same SRTP as the sound, but the numbers are tracked for the
// video's own source, and what comes out is H.264, not Opus.
void CallLink::handleVideo(const std::string &data)
{
    if (!mSecure || data.size() < 12 + 10) return;
    std::string packet = data.substr(0, data.size() - 10);
    int value = read(packet, 2, 2);
    unsigned int source = read(packet, 8, 4);

    bool fresh = mVideoNumber < 0 || source != mVideoSource;
    unsigned int round = fresh ? 0 : mVideoRound;
    int ahead = 1;
    if (fresh && mVideoBefore.count(source)) { // it went on counting, or stopped, while we had another one
        const std::pair<int, unsigned int> before = mVideoBefore[source];
        round = before.second + (before.first >= 0x8000 && before.first - 0x8000 > value ? 1 : 0);
    }
    if (!fresh) {
        if (mVideoNumber < 0x8000 && value - mVideoNumber > 0x8000) {
            if (round == 0) return;
            round--;
        } else if (mVideoNumber >= 0x8000 && mVideoNumber - 0x8000 > value) {
            round++;
        }
        ahead = (int)(round - mVideoRound) * 0x10000 + value - mVideoNumber;
        if (ahead <= 0 && (ahead <= -64 || (mVideoSeen >> -ahead & 1))) return; // too old, or had it already
    }
    if (!same(tag(mTheirs, packet, round), data.substr(data.size() - 10))) {
        mRefused++;
        return;
    }
    if (fresh) {
        mVideoSource = source;
        mVideoHeld.clear();
        mMissing.clear();
        mVideoNext = mVideoFirst = mVideoHighest = mReportedHighest = -1;
        mVideoGot = mReportedGot = 0;
        mVideoBroken = seconds(); // nothing can be shown before the first whole picture
        mVideoSeen = 1;
    } else if (ahead > 0) {
        mVideoSeen = ahead >= 64 ? 1 : mVideoSeen << ahead | 1;
    } else {
        mVideoSeen |= 1ULL << -ahead;
    }
    if (fresh || ahead > 0) {
        mVideoNumber = value;
        mVideoRound  = round;
    }
    mHeard = seconds();

    size_t header = 12 + ((Byte)packet[0] & 15) * 4;
    if ((Byte)packet[0] & 16) {
        if (packet.size() < header + 4) return;
        header += 4 + read(packet, header + 2, 2) * 4;
    }
    if (packet.size() <= header) return;
    crypt(mTheirs, packet, header, round);
    size_t end = packet.size();
    if ((Byte)packet[0] & 32) { // filled up; the last byte says how far
        size_t filled = (Byte)packet[end - 1];
        if (filled == 0 || filled > end - header) return;
        end -= filled;
    }
    mVideoPackets++;
    mVideoGot++;
    mCame += data.size() * 8;
    const long long place = (long long)round * 0x10000 + value;
    if (mVideoNext < 0) {
        mVideoNext = mVideoFirst = place;
        mReportedHighest = place - 1;
    }
    mVideoHighest = std::max(mVideoHighest, place);
    if (place < mVideoNext) return; // it was given up
    VideoPacket &held = mVideoHeld[place];
    held.payload = packet.substr(header, end - header);
    held.marker  = ((Byte)packet[1] & 128) != 0;
    held.vp8     = mRoom && ((Byte)packet[1] & 127) == VP8_PAYLOAD;
    held.came    = seconds();
    sortVideo();
}

// Uses the packets in their order. One that is missing is waited for a little: it may only have
// been overtaken, and missingVideo() asks for it. Then it counts as lost, and a whole picture is
// needed.
void CallLink::sortVideo()
{
    while (!mVideoHeld.empty()) {
        std::map<long long, VideoPacket>::iterator first = mVideoHeld.begin();
        if (first->first != mVideoNext) {
            if (seconds() - first->second.came < LATE && mVideoHeld.size() < 100) return;
            mVideoLost += (int)(first->first - mVideoNext);
            mVideoNext = first->first;
            mVideoUnit.clear();
            mVideoFrag = mVideoKey = false;
            mVideoSkip = mAskKey = true;
            if (mVideoBroken == 0) mVideoBroken = seconds();
        }
        const VideoPacket packet = first->second;
        mVideoHeld.erase(first);
        mVideoNext++;
        videoPacket(packet);
    }
}

void CallLink::videoPacket(const VideoPacket &packet)
{
    if (mVideoSkip) {
        // The rest of a picture is of no use. A new one certainly begins at its settings (SPS).
        const std::string &nal = packet.payload;
        const int type = nal.empty() ? 0 : (Byte)nal[0] & 31;
        const bool begins = packet.vp8 ? type == 16 : type == 7 || (type == 24 && nal.size() > 3 && ((Byte)nal[3] & 31) == 7);
        if (!begins) {
            if (packet.marker) mVideoSkip = false;
            return;
        }
        mVideoSkip = false;
    }
    if (packet.vp8) depacketizeVp8(packet.payload);
    depacketize(packet.vp8 ? std::string() : packet.payload, packet.marker);
}

// RFC 7741. Before each piece there are some bytes about it, of which only the first matters:
// whether there are more of them, and whether a picture begins here.
void CallLink::depacketizeVp8(const std::string &payload)
{
    size_t at = 1;
    if (payload.empty()) return;
    if ((Byte)payload[0] & 128) {
        if (payload.size() < 2) return;
        const Byte more = payload[at++];
        if (more & 128) at += payload.size() > at && ((Byte)payload[at] & 128) ? 2 : 1;
        if (more & 64) at++;
        if (more & 48) at++;
    }
    if (payload.size() <= at) return;
    if (((Byte)payload[0] & 31) == 16) { // the start of the first part
        mVideoUnit.clear();
        mVideoKey = !((Byte)payload[at] & 1);
    } else if (mVideoUnit.empty()) {
        return; // without its beginning it is of no use
    }
    mVideoUnit += payload.substr(at);
}

void CallLink::askKeyFrame()
{
    if (seconds() - mAskedAt > 2) mAskKey = true; // not all the time, if the decoder never likes it
}

// The numbers of missing packets, to be asked for now, in the form for a NACK. Up to three times
// each, as the question or the answer can get lost too.
std::string CallLink::missingVideo()
{
    std::string list;
    const double now = seconds();
    mMissing.erase(mMissing.begin(), mMissing.lower_bound(mVideoNext));
    if (mVideoHeld.empty() || mVideoHighest - mVideoNext > 200) return list; // too many: a whole picture is better
    for (long long place = mVideoNext; place < mVideoHighest; place++) {
        if (mVideoHeld.count(place)) continue;
        std::pair<int, double> &asked = mMissing[place];
        if (asked.first >= 3 || now - asked.second < 0.12) continue;
        asked.first++;
        asked.second = now;
        list += number((unsigned int)place & 0xFFFF, 2) + number(0, 2);
    }
    return list;
}

// Tells the other side what we need. full: how much of its video arrived (RFC 3550), so that it
// can send less or more. keyFrame: asks for a whole picture (PLI). missing: for single packets
// (NACK, both RFC 4585).
void CallLink::sendReport(bool full, bool keyFrame, const std::string &missing)
{
    const double now = seconds();
    std::string packet = number(0x80, 1) + number(201, 1) + number(1, 2) + number(mSource, 4);
    if (full) {
        const int expected = (int)(mVideoHighest - mReportedHighest), got = mVideoGot - mReportedGot;
        const int lost = std::max(0, expected - got);
        const int all = std::max(0, (int)(mVideoHighest - mVideoFirst + 1) - mVideoGot);
        const unsigned int since = mTheirClock ? (unsigned int)((now - mTheirClockCame) * 65536) : 0;
        packet = number(0x81, 1) + number(201, 1) + number(7, 2) + number(mSource, 4) +
             number(mVideoSource, 4) + number(expected > 0 ? std::min(255, lost * 256 / expected) : 0, 1) +
             number(std::min(all, 0x7FFFFF), 3) + number((unsigned int)mVideoHighest, 4) + number(0, 4) +
             number(mTheirClock, 4) + number(since, 4);
        // And how much they may send (REMB): less than what arrived if the way is full, or
        // slowly more again. Without it a browser needs long to notice.
        const double share = expected > 0 ? (double)lost / expected : 0;
        if (share > 0.1 && mReported > 0) mTheirMost = std::max((double)VIDEO_LEAST, std::min(mTheirMost, mCame / (now - mReported) * 0.85));
        else if (share < 0.02) mTheirMost = std::min(THEIR_MOST, mTheirMost * 1.08);
        unsigned int most = (unsigned int)mTheirMost, doubled = 0;
        for (; most > 0x3FFFF; most >>= 1) doubled++;
        packet += number(0x8F, 1) + number(206, 1) + number(5, 2) + number(mSource, 4) + number(0, 4) + "REMB" +
                  number(1, 1) + number(doubled << 18 | most, 3) + number(mVideoSource, 4);
        mCame = 0;
        mReported = now;
        mReportedHighest = mVideoHighest;
        mReportedGot = mVideoGot;
    }
    if (!missing.empty())
        packet += number(0x81, 1) + number(205, 1) + number(2 + missing.size() / 4, 2) + number(mSource, 4) + number(mVideoSource, 4) + missing;
    if (keyFrame) {
        packet += number(0x81, 1) + number(206, 1) + number(2, 2) + number(mSource, 4) + number(mVideoSource, 4);
        mAskedAt = now;
        mAsked++;
        mAskKey = false;
    }

    Byte iv[16] = { 0 };
    memcpy(iv, mOurReports.salt, 14);
    const std::string index = number(++mReportNumber, 4);
    for (int i = 0; i < 4; i++) {
        iv[4 + i]  ^= (Byte)packet[4 + i];
        iv[10 + i] ^= (Byte)index[i];
    }
    aesCtr(mOurReports.cipher, iv, reinterpret_cast<Byte *>(&packet[0]) + 8, packet.size() - 8);
    packet += number(mReportNumber | 0x80000000u, 4);
    sendTo(mWay, packet + hmac(text(mOurReports.auth, sizeof mOurReports.auth), packet).substr(0, 10));
}

// lost: which part of our video did not arrive since the last report. What they say about the
// way to them is never much above what arrives there, so it isn't a goal. But if it is less than
// what we send, something is piling up. Otherwise we try a little more, up to the most.
void CallLink::adaptRate(double lost)
{
    const double now = seconds(), passed = std::min(now - mAdapted, 2.0);
    if (passed < 0.2) return;
    const double sending = passed > 0 && mAdapted > 0 ? mVideoBits / (now - mAdapted) : 0;
    mAdapted   = now;
    mVideoBits = 0;
    // One key frame more or less makes much of a difference, so over some seconds
    const double part = std::min(1.0, passed / 3);
    mSending   = mSending * (1 - part) + sending * part;
    double rate = mVideoRate;
    if (mTheirLimit > 0 && mTheirLimit < mSending * 0.9) rate = std::min(rate, mTheirLimit * 0.9);
    else if (lost < 0.05) rate *= 1 + 0.1 * passed;
    if (lost > 0.1) rate = std::min(rate, mVideoRate * (1 - lost / 2));
    mVideoRate = (int)std::max((double)VIDEO_LEAST, std::min((double)VIDEO_MOST, rate));
}

// H.264 in RTP packets, RFC 6184: single NAL units, STAP-A and FU-A are put back
// together with Annex-B start codes. The marker bit says that the access unit (one
// picture, with its SPS/PPS when they come) is complete.
void CallLink::depacketize(const std::string &nal, bool marker)
{
    static const std::string START("\x00\x00\x00\x01", 4);
    if (!nal.empty()) {
        const Byte type = (Byte)nal[0] & 31;
        if (type >= 1 && type <= 23) {
            if (mVideoFrag) { mVideoUnit.erase(mVideoFragAt); mVideoFrag = false; } // an incomplete NAL is dropped
            mVideoUnit += START + nal;
            if (type == 5) mVideoKey = true;
        } else if (type == 24 && nal.size() > 2) {
            if (mVideoFrag) { mVideoUnit.erase(mVideoFragAt); mVideoFrag = false; }
            for (size_t at = 1; at + 2 <= nal.size(); ) {
                const size_t size = read(nal, at, 2);
                if (at + 2 + size > nal.size()) break;
                mVideoUnit += START + nal.substr(at + 2, size);
                if (size && ((Byte)nal[at + 2] & 31) == 5) mVideoKey = true;
                at += 2 + size;
            }
        } else if (type == 28 && nal.size() >= 3) {
            const bool start = ((Byte)nal[1] & 128) != 0, end = ((Byte)nal[1] & 64) != 0;
            if (start) {
                if (mVideoFrag) mVideoUnit.erase(mVideoFragAt);
                mVideoFragAt = mVideoUnit.size();
                // The NAL header is rebuilt from the indicator and the FU header
                mVideoUnit += START + std::string(1, (char)(((Byte)nal[0] & 0xE0) | ((Byte)nal[1] & 31))) + nal.substr(2);
                mVideoFrag = !end;
                if (((Byte)nal[1] & 31) == 5) mVideoKey = true;
            } else if (mVideoFrag) {
                mVideoUnit += nal.substr(2);
                if (end) mVideoFrag = false;
            }
        }
        // The aggregation and fragmentation types WebRTC does not use are ignored
    }
    if (marker) {
        // After a loss the next pictures build on one that isn't there. They would only show
        // smears, so the last good one stays until a whole one comes, but not for ever.
        bool good = true;
        if (mVideoBroken > 0) {
            good = mVideoKey || seconds() - mVideoBroken > FROZEN;
            if (good) mVideoBroken = 0;
            mAskKey = !good;
        }
        mVideoKey = false;
        if (good && !mVideoUnit.empty() && mVideoUnits.size() < 300) { // nobody takes them
            mVideoUnits.push_back(mVideoUnit);
            mVideoFrames++;
        }
        mVideoUnit.clear();
        mVideoFrag = false;
    }
    if (mVideoUnit.size() > 262144) { // garbage must not grow without end
        mVideoUnit.clear();
        mVideoFrag = false;
    }
}
