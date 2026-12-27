// Plays the phone on a PC: calls the page with src/CallLink and sends back what it hears.
// Keeps the tone of the page in a file, to send it itself when run with "back". See run.js.
// With "relay" as the last argument, a TURN server is used and only its candidate is offered:
//   phone.exe <stun> <seconds> <tone|back> <tone-file> [called] [relay <turn-server> <user> <password>]
#include "../../src/CallLink.hpp"
#include <winsock2.h>
#include <cstdio>
#include <fstream>
#include <sstream>

static std::string readFile(const char *name)
{
    std::ifstream file(name, std::ios::binary);
    std::ostringstream out;
    out << file.rdbuf();
    return out.str();
}

static void show(CallLink &link)
{
    std::vector<std::string> notes = link.takeNotes();
    for (size_t i = 0; i < notes.size(); i++) printf("phone: %s\n", notes[i].c_str());
    fflush(stdout);
}

// Only the lines about the relay stay, so that the other side has to use it
static std::string onlyRelay(const std::string &sdp)
{
    std::string out;
    size_t at = 0;
    while (at < sdp.size()) {
        size_t end = sdp.find("\n", at);
        if (end == std::string::npos) end = sdp.size();
        std::string line = sdp.substr(at, end - at);
        if (line.find("a=candidate:") != 0 || line.find("typ relay") != std::string::npos) out += line + "\n";
        at = end + 1;
    }
    return out;
}

// An H.264 file as single pictures, for CALL_VIDEO: each ends with its slice, as from the camera
static std::vector<std::string> pictures(const std::string &all)
{
    std::vector<std::string> units;
    const std::string START("\0\0\0\1", 4);
    size_t begin = 0;
    for (size_t at = all.find(START); at != std::string::npos; ) {
        size_t next = all.find(START, at + 4);
        int type = at + 4 < all.size() ? all[at + 4] & 31 : 0;
        if (type == 1 || type == 5) {
            size_t end = next == std::string::npos ? all.size() : next;
            units.push_back(all.substr(begin, end - begin));
            begin = end;
        }
        at = next;
    }
    return units;
}

static bool isKey(const std::string &unit)
{
    return unit.find(std::string("\0\0\1\x65", 4)) != std::string::npos || unit.find(std::string("\0\0\1\x25", 4)) != std::string::npos;
}

int main(int count, char **args)
{
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    // Arguments: <stun> <seconds> <tone|back> <tone-file> [called] [relay <turn-server> <user> <password>]
    bool called = false, relay = false;
    std::string turnServer, turnUser, turnPassword;
    for (int i = 5; i < count; i++) {
        std::string arg = args[i];
        if (arg == "called") called = true;
        else if (arg == "relay") {
            relay = true;
            if (i + 3 < count) { turnServer = args[i + 1]; turnUser = args[i + 2]; turnPassword = args[i + 3]; }
            break;
        }
    }
    CallLink link;
    bool open = link.open(count > 1 ? args[1] : "turn.matrix.org:3478", turnServer, turnUser, turnPassword);
    show(link);
    if (!open) return 1;
    if (!called) {
        std::string offer = link.offer(getenv("CALL_VIDEO") != 0);
        if (relay) offer = onlyRelay(offer);
        { std::ofstream("offer.tmp", std::ios::binary) << offer; }
        rename("offer.tmp", "offer.sdp");
    }
    int seconds = count > 2 ? atoi(args[2]) : 10;
    DWORD start = GetTickCount(), talking = 0;
    int highest = 0, late = 0;
    bool back = count > 3 && std::string(args[3]) == "back";
    std::vector<std::string> tone;
    if (back) {
        std::string all = readFile(args[4]);
        for (size_t at = 0; at + 2 <= all.size(); ) {
            size_t size = (unsigned char)all[at] << 8 | (unsigned char)all[at + 1];
            tone.push_back(all.substr(at + 2, size));
            at += 2 + size;
        }
        printf("phone: has %d pieces of the tone\n", (int)tone.size());
        if (tone.empty()) return 1;
    }
    size_t bytes = 0;
    DWORD next = 0;
    std::ofstream video("video.h264", std::ios::binary);
    size_t videoBytes = 0;
    // CALL_VIDEO is a file to send as the camera's pictures. It begins in the middle, so that
    // the page has to ask for a key frame before it can show anything.
    std::vector<std::string> camera;
    if (getenv("CALL_VIDEO")) {
        camera = pictures(readFile(getenv("CALL_VIDEO")));
        printf("phone: has %d pictures to send\n", (int)camera.size());
        if (camera.size() < 10) return 1;
    }
    size_t shown = 0, picture = 5;
    bool asked = false;
    int sinceKey = 0;
    DWORD told = 0;
    while (GetTickCount() - start < 40000) {
        link.step(5);
        if (link.state() == CallLink::Waiting) {
            std::string answer = readFile("answer.sdp");
            std::string offer = called ? readFile("offer.sdp") : std::string();
            if (!answer.empty() && !called) link.setAnswer(answer);
            if (!offer.empty() && link.setOffer(offer)) {
                std::string answer = link.answer();
                if (relay) answer = onlyRelay(answer);
                { std::ofstream("answer.tmp", std::ios::binary) << answer; }
                rename("answer.tmp", "answer.sdp");
            }
        }
        show(link);
        if (!camera.empty() && talking && GetTickCount() - told > 2000) {
            told = GetTickCount();
            printf("phone: %2d s: may send %d kbit/s; of theirs %d pictures, %d packets lost, asked %d times for a whole one; sent %d again; they say %d, we say %d\n",
                   (int)(told - talking) / 1000, link.videoRate() / 1000, link.videoFrames(), link.videoLost(), link.keyFramesAsked(), link.videoSentAgain(),
                   link.theirLimit() / 1000, link.theirMost() / 1000);
        }
        if (link.state() == CallLink::Failed || link.state() == CallLink::Ended) break;
        if (link.state() != CallLink::Talking) continue;
        if (!talking) talking = GetTickCount();
        std::vector<CallLink::Piece> pieces = link.take();
        for (size_t i = 0; i < pieces.size(); i++) {
            if (pieces[i].number < highest) late++;
            highest = pieces[i].number;
            bytes += pieces[i].opus.size();
            if (!back) {
                tone.push_back(pieces[i].opus);
                link.send(pieces[i].opus);
            }
        }
        // Phase 1b: the H.264 access units go to a file, to be decoded and checked
        std::vector<std::string> units = link.takeVideo();
        for (size_t i = 0; i < units.size(); i++) {
            video << units[i];
            videoBytes += units[i].size();
        }
        // The camera, 15 times a second. No key frame goes out until one was asked for.
        if (link.takeKeyFrameWish()) {
            printf("phone: a key frame is wanted\n");
            asked = true;
            while (!camera.empty() && !isKey(camera[picture % camera.size()])) picture++;
        }
        for (; !camera.empty() && shown * 1000 / 15 < GetTickCount() - talking; shown++, picture++) {
            const std::string &unit = camera[picture % camera.size()];
            // As an encoder that follows videoRate() would: the clip has 512 kbit/s, and a second
            // of it is a key frame and 14 others, of which the last ones can be left out
            if (isKey(unit)) sinceKey = 0;
            else sinceKey++;
            if ((asked || !isKey(unit)) && sinceKey < 15.0 * link.videoRate() / 512000) link.sendVideo(unit, shown * 1000.0 / 15);
        }
        // A tone for one second, then silence for one, to hear the delay of the page
        for (; back && next * 20 < GetTickCount() - talking; next++)
            link.send(next / 50 % 2 ? std::string("\xF8\xFF\xFE", 3) : tone[next % tone.size()]);
        if (GetTickCount() - talking > (DWORD)seconds * 1000) break;
    }
    printf("phone: state %d, sent %d, received %d, out of order %d, refused %d, %s\n", (int)link.state(), link.sent(),
           link.received(), late, link.refused(), link.about().c_str());
    printf("phone: video payload %d, packets %d, units %d, %d bytes\n", link.videoPayload(), link.videoPackets(),
           link.videoFrames(), (int)videoBytes);
    printf("phone: video wanted %d, sent %d packets, %d wishes for a key frame\n", (int)link.videoWanted(), link.videoSent(), link.keyFrameWishes());
    printf("phone: on average %d bytes in each piece\n", link.received() ? (int)(bytes / link.received()) : 0);
    if (!back && count > 4) {
        std::ofstream out(args[4], std::ios::binary);
        for (size_t i = 50; i < tone.size(); i++) out << (char)(tone[i].size() >> 8) << (char)tone[i].size() << tone[i];
    }
    bool good = link.state() == CallLink::Talking && link.received() > seconds * 45 && link.refused() == 0;
    link.close();
    printf("phone: %s\n", good ? "GOOD" : "BAD");
    return good ? 0 : 1;
}
