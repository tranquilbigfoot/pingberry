#ifndef CALLLINK_HPP
#define CALLLINK_HPP

#include <map>
#include <string>
#include <vector>

struct ssl_st;
struct ssl_ctx_st;

// The connection of a voice call, as WebRTC wants it: a direct way through routers (ICE), a
// handshake for the keys (DTLS) and encrypted sound (SRTP). It sends and receives pieces of
// Opus, and knows nothing about microphones or Matrix. Free of Qt and BB10, so that it can be
// tried on a PC against a browser, see tools/call-test.
//
// Everything has to be called from one thread.
class CallLink
{
public:
    enum State { Idle, Waiting, Connecting, Securing, Talking, Failed, Ended };
    // What went wrong, for words that people understand. about() has the details.
    enum Trouble { None, Network, NoWay, NotFinished, NotUnderstood, NotSecure, Lost, Inside };

    struct Address {
        unsigned int ip;        // both in the order of the network
        unsigned short port;
        bool relay;             // reached through the TURN relay, not directly
        Address() : ip(0), port(0), relay(false) {}
        bool operator==(const Address &o) const { return ip == o.ip && port == o.port && relay == o.relay; }
        bool operator<(const Address &o) const
        {
            if (ip != o.ip) return ip < o.ip;
            if (port != o.port) return port < o.port;
            return relay < o.relay;
        }
    };
    struct Piece {
        int number;             // goes on after 65535
        unsigned int source;    // who it is from, see trackOf()
        std::string opus;
    };

    CallLink();
    ~CallLink();

    // Find out our own addresses, which takes up to two seconds. server tells the one from
    // outside, as "host:port". turnServer, turnUser and turnPassword are for a relay (TURN,
    // RFC 5766); empty means none. The login is never written to the log.
    bool open(const std::string &server, const std::string &turnServer = "",
              const std::string &turnUser = "", const std::string &turnPassword = "");
    // To call: what to send to the other side (SDP). video: also offer that, both ways
    std::string offer(bool video = false) const;
    // What it answered
    bool setAnswer(const std::string &sdp);
    // The other way around, when we are called: what it sent, and our answer to that
    bool setOffer(const std::string &sdp);
    std::string answer() const { return mAnswer; }
    // A call through a server (LiveKit) instead, which passes on the sound of several people.
    // server is only for finding out our own address: nothing is sent to it. We always offer:
    // our sound, and places for the sound and the video of that many others. With more it is
    // offered again. camera: our video too, from then on.
    bool openRoom(const std::string &server);
    std::string roomOffer(int others, int videos = 0, bool camera = false);
    bool setRoomAnswer(const std::string &sdp);
    // The server's name for the sound with this source, or empty
    std::string trackOf(unsigned int source) const;
    // Whose video is taken, by that name. The server may still send the last one for a while.
    void setVideoFrom(const std::string &track);
    // Another address of the other side, as "candidate:...". They may come later than the rest.
    void addWay(const std::string &candidate);
    // Do what there is to do, and wait up to ms for packets
    void step(int ms);
    // 20 ms of sound. Ignored unless the state is Talking.
    void send(const std::string &opus);
    // What arrived since the last time, in no certain order
    std::vector<Piece> take();
    // Video (phase 1b): complete H.264 access units, each with Annex-B start codes,
    // since the last call. Empty when no video was negotiated. Decrypted and
    // depacketized, ready for a decoder. No picture is made here. In calls through a server it
    // can also be VP8, see LockedPicture::vp8().
    std::vector<std::string> takeVideo();
    int videoPayload() const { return mVideoPayload; } // their H.264 payload type, -1 = none
    int videoPackets() const { return mVideoPackets; }
    int videoFrames() const { return mVideoFrames; }
    // Video to the other side: whether it takes any, and one picture as an H.264 access
    // unit with start codes. ms: when it was taken, by any clock that goes on evenly.
    bool videoWanted() const { return mVideoWanted; }
    // whole: also the zeros at its end, which mean something if it is locked
    void sendVideo(const std::string &unit, double ms, bool whole = false);
    // Whether an offer has video that we can show, to tell before answering
    static bool offersVideo(const std::string &sdp);
    // Whether the other side asked for a whole picture (a key frame) since the last time,
    // because it has just begun or something was lost
    bool takeKeyFrameWish();
    // What our video may take, in bits each second, after what the other side reports
    int videoRate() const { return mVideoRate; }
    // Ask the other side for a whole picture, as the decoder can't go on. Lost packets are
    // noticed here, and need no call.
    void askKeyFrame();
    int theirLimit() const { return (int)mTheirLimit; } // for the log
    int theirMost() const { return (int)mTheirMost; }
    int videoLost() const { return mVideoLost; }        // packets that never came
    int keyFramesAsked() const { return mAsked; }
    int videoSentAgain() const { return mSentAgain; }
    int videoSent() const { return mVideoSent; }        // packets
    int keyFrameWishes() const { return mWishes; }
    void close();

    State state() const { return mState; }
    Trouble trouble() const { return mTrouble; }
    // Why it failed, or how it is connected. Has no addresses.
    std::string about() const { return mAbout; }
    // For the log, since the last time
    std::vector<std::string> takeNotes();
    int sent() const { return mSent; }
    int received() const { return mReceived; }
    int refused() const { return mRefused; }

private:
    struct SrtpKeys {
        unsigned char cipher[16], auth[20], salt[14];
        // first: 0 for sound and video, 3 for the reports (RTCP)
        void derive(const unsigned char *key, const unsigned char *masterSalt, int first);
    };

    CallLink(const CallLink &);
    CallLink &operator=(const CallLink &);

    void note(const std::string &text) { mNotes.push_back(text); }
    void fail(Trouble trouble, const std::string &why);
    void sendTo(const Address &to, const std::string &data);
    void handle(const Address &from, const std::string &data);

    void askServer();
    void sendCheck(const Address &to);
    void useWay(const Address &way);
    bool readOther(const std::string &sdp);
    bool begin();
    bool findServer(const std::string &server);
    bool openSocket();
    std::string ourWays() const;
    std::string offerVideo() const;
    std::string ourPart() const;
    void handleStun(const Address &from, const std::string &data);
    std::string stun(int type, const std::string &id, const std::string &attributes, const std::string &password) const;

    // TURN relay, RFC 5766. A place on the relay (Allocate) gives an address that always works,
    // also when both routers block the other side. Sound goes through it as ChannelData, or as
    // Send indications until a channel is bound.
    struct Turn {
        Address server;                     // the relay itself
        std::string user, password, realm, nonce, key; // key: MD5 of user:realm:password
        Address relayed;                    // our address on the relay
        double lifetime;                    // when the place runs out, in seconds()
        double asked;                       // when a request was last sent
        std::string pending;                // ID of the Allocate still being answered
        int tries;                          // 0: without login, 1: with, 2: after 438
        bool ready;                         // the place is there
        bool failed;                        // the relay could not be used
        std::map<Address, double> permissions; // per peer address, until when
        std::map<int, Address> channels;    // channel number -> peer address
        std::map<Address, int> channelOf;   // peer address -> channel number
        double refreshed;                   // when permissions and channels were last refreshed
        Turn() : lifetime(0), asked(0), tries(0), ready(false), failed(false), refreshed(0) {}
    };
    Turn mTurn;
    bool hasTurn() const { return mTurn.ready; }
    void turnAsk();                         // begin or continue the Allocate
    std::string turnStun(int type, const std::string &id, const std::string &attributes, bool withLogin) const;
    void turnPermission(const Address &peer);
    void turnChannel(const Address &peer);
    void turnRefresh();
    void sendThrough(const Address &to, const std::string &data);

    bool prepareHandshake();
    void handshake();
    void flushHandshake();
    bool finishHandshake();

    void handleSound(const std::string &data);
    void readVideo(const std::string &sdp);
    void forgetVideo();
    void handleVideo(const std::string &data);
    void depacketizeVp8(const std::string &payload);
    void depacketize(const std::string &nal, bool marker);
    void handleReport(const std::string &data);
    void sendReport(bool full, bool keyFrame, const std::string &missing);
    std::string missingVideo();
    void sendAgain(int number);
    void adaptRate(double lost);
    struct VideoPacket {
        std::string payload;
        bool marker, vp8;
        double came;
    };
    void sortVideo();
    void videoPacket(const VideoPacket &packet);
    void sendVideoPacket(const std::string &payload, unsigned int time, bool last);
    static void crypt(const SrtpKeys &keys, std::string &packet, size_t header, unsigned int round);
    static std::string tag(const SrtpKeys &keys, const std::string &packet, unsigned int round);

    State mState;
    Trouble mTrouble;
    std::string mAbout;
    std::vector<std::string> mNotes;
    int mSocket;

    // ICE
    Address mServer, mHost, mOutside;
    std::string mServerId;                      // of the question to the server
    double mServerAsked;
    std::string mUser, mPassword, mTheirUser, mTheirPassword;
    std::vector<Address> mWays;                 // where the other side may be
    std::map<std::string, Address> mChecks;     // what was sent, by ID
    std::map<std::string, double> mCheckTimes;
    Address mWay;                               // the one in use
    bool mWayKnown, mWayProven;
    bool mCalled;                               // they decide which way is used
    Address mWished;                            // what they decided
    std::vector<Address> mWorking;              // ways that gave an answer
    int mHidden;                                // addresses that we can't try
    std::string mAnswer;
    double mStarted, mChecked, mHeard;

    // DTLS
    ssl_ctx_st *mContext;
    ssl_st *mSsl;
    std::string mPrint, mTheirPrint;            // fingerprints of the certificates
    bool mActive;                               // we begin the handshake
    bool mSecure;

    // SRTP
    SrtpKeys mOurs, mTheirs;
    unsigned int mSource, mTime, mRound;
    int mNumber, mPayload;
    struct Heard {
        int number;                             // the highest we have seen
        unsigned int round;
        unsigned long long seen;                // which of the last 64 have arrived
    };
    std::map<unsigned int, Heard> mHeardFrom;   // by source; only one, unless it is a room
    bool mRoom;
    int mOffers;
    std::map<unsigned int, std::string> mTracks;
    std::string mPlaces;                        // what is offered after our sound: a, v, or c for our camera
    std::string mVideoTrack;
    std::map<unsigned int, std::pair<int, unsigned int> > mVideoBefore; // number and round of videos we left
    std::vector<Piece> mPieces;
    int mSent, mReceived, mRefused;

    // Video, phase 1b: H.264 in, complete access units out
    int mVideoPayload;              // their H.264 payload type, -1 = no video
    std::string mVideoMid, mVideoFmtp; // their mid, and the fmtp to echo in the answer
    unsigned int mVideoSource, mVideoRound;
    int mVideoNumber;               // the highest number seen, or -1
    unsigned long long mVideoSeen;  // which of the last 64 have arrived
    std::string mVideoUnit;         // the access unit being built, with start codes
    size_t mVideoFragAt;            // where the fragmented NAL began in mVideoUnit
    bool mVideoFrag;                // inside a FU-A fragmented NAL
    std::vector<std::string> mVideoUnits;
    int mVideoPackets, mVideoFrames;

    // Video to the other side
    bool mVideoWanted, mVideoComes; // they take ours, and they send theirs
    unsigned int mVideoOutSource, mVideoOutRound, mVideoOutTime;
    int mVideoOutNumber, mVideoSent;
    SrtpKeys mTheirReports;         // for RTCP, which has keys of its own
    double mLastReport;             // the highest number of a report, or -1
    SrtpKeys mOurReports;
    struct SentPacket {
        int number;
        std::string data;           // as it went out
        double again;               // when it was last sent again
        SentPacket() : number(-1), again(0) {}
    };
    std::vector<SentPacket> mVideoPast; // the last ones, by the end of their number
    int mSentAgain;
    unsigned int mReportNumber;
    int mVideoRate;
    double mTheirLimit;             // what they say the way to them can take (REMB), or 0
    double mAgainLeft;              // bits that may still be sent again now
    double mCame, mTheirMost;       // bits of their video since the last report, and what we allow each second
    double mAdapted, mVideoBits, mSending; // when the rate was last looked at, what went out since, and each second

    // Their video, put in order. Numbers go on after 65535.
    std::map<long long, VideoPacket> mVideoHeld;
    long long mVideoNext, mVideoFirst, mVideoHighest; // the next to be used, or -1
    std::map<long long, std::pair<int, double> > mMissing; // how often they were asked for, and when
    int mVideoGot, mVideoLost, mAsked;
    int mReportedGot;               // of the last report
    long long mReportedHighest;
    double mReported, mAskedAt;
    bool mAskKey;                   // a whole picture is needed
    bool mVideoSkip;                // the rest of a picture that lacks something
    double mVideoBroken;            // since when pictures are left out, or 0
    bool mVideoKey;                 // the picture being put together is a whole one
    unsigned int mTheirClock;       // of their last sender report, and when that came
    double mTheirClockCame;
    bool mWish;
    int mWishes;
};

#endif
