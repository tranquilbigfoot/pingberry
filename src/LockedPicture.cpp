#include "LockedPicture.hpp"

#include <utility>
#include <vector>

typedef unsigned char Byte;
static const std::string START("\x00\x00\x00\x01", 4);

// Where the parts are, without their start codes and the zeros before those. The last one goes
// up to the end, as a locked picture can end with zeros.
static std::vector<std::pair<size_t, size_t> > parts(const std::string &unit)
{
    std::vector<std::pair<size_t, size_t> > found;
    const std::string start = START.substr(1);
    for (size_t at = unit.find(start); at != std::string::npos; ) {
        const size_t begin = at + 3;
        at = unit.find(start, begin);
        size_t end = at == std::string::npos ? unit.size() : at;
        while (at != std::string::npos && end > begin && unit[end - 1] == 0) end--;
        if (end > begin) found.push_back(std::make_pair(begin, end - begin));
    }
    return found;
}

// How much stays readable, or 0 if there is no picture
static size_t readable(const std::string &unit, bool *whole = 0)
{
    const std::vector<std::pair<size_t, size_t> > all = parts(unit);
    for (size_t i = 0; i < all.size(); i++) {
        const int type = (Byte)unit[all[i].first] & 31;
        if (type != 1 && type != 5) continue;
        if (whole) *whole = type == 5;
        return all[i].second > 2 ? all[i].first + 2 : 0;
    }
    return 0;
}

// Two zeros and a small byte would look like a start code, so a 3 goes in between
static std::string escape(const std::string &data)
{
    std::string out;
    out.reserve(data.size() + 16);
    int zeros = 0;
    for (size_t i = 0; i < data.size(); i++) {
        const Byte byte = data[i];
        if (zeros >= 2 && byte <= 3) {
            out += '\3';
            zeros = 0;
        }
        out += (char)byte;
        zeros = byte ? 0 : zeros + 1;
    }
    return out;
}

static std::string unescape(const std::string &data)
{
    std::string out;
    out.reserve(data.size());
    for (size_t i = 0; i < data.size(); i++) {
        if (i + 2 < data.size() && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 3) {
            out.append(2, 0);
            i += 2;
        } else {
            out += data[i];
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// The settings are written in single bits
// ---------------------------------------------------------------------------

struct Bits
{
    const std::string &data;
    size_t at;
    bool good;
    explicit Bits(const std::string &from) : data(from), at(0), good(true) {}
    unsigned int read(int count)
    {
        unsigned int value = 0;
        for (; count > 0; count--, at++) {
            if (at / 8 >= data.size()) { good = false; return 0; }
            value = value << 1 | ((Byte)data[at / 8] >> (7 - at % 8) & 1);
        }
        return value;
    }
    // Exp-Golomb: as many zeros as there are bits after the first 1
    unsigned int number()
    {
        int zeros = 0;
        while (good && zeros < 32 && !read(1)) zeros++;
        if (zeros >= 32) good = false;
        return good ? (1u << zeros) - 1 + read(zeros) : 0;
    }
};

struct Written
{
    std::string data;
    int left;
    Written() : left(0) {}
    void bit(int value)
    {
        if (!left) { data += '\0'; left = 8; }
        left--;
        if (value) data[data.size() - 1] = (char)((Byte)data[data.size() - 1] | 1 << left);
    }
    void number(unsigned int value)
    {
        int size = 0;
        while ((value + 1) >> (size + 1)) size++;
        for (int i = 0; i < size; i++) bit(0);
        for (int i = size; i >= 0; i--) bit((value + 1) >> i & 1);
    }
};

static void skipTimes(Bits &bits)
{
    const unsigned int count = bits.number() + 1;
    bits.read(8);
    for (unsigned int i = 0; i < count && bits.good; i++) { bits.number(); bits.number(); bits.read(1); }
    bits.read(20);
}

std::string LockedPicture::promise(const std::string &sps)
{
    const std::string plain = unescape(sps);
    if (plain.size() < 5) return sps;
    Bits bits(plain);
    bits.read(8);
    const unsigned int profile = bits.read(8);
    if (profile != 66 && profile != 77 && profile != 88) return sps; // the others say more, and we make none
    bits.read(16);
    bits.number();
    bits.number();
    const unsigned int order = bits.number();
    if (order == 0) {
        bits.number();
    } else if (order == 1) {
        bits.read(1);
        bits.number();
        bits.number();
        const unsigned int count = bits.number();
        for (unsigned int i = 0; i < count && bits.good; i++) bits.number();
    }
    const unsigned int kept = bits.number(); // pictures that later ones build on
    bits.read(1);
    bits.number();
    bits.number();
    if (!bits.read(1)) bits.read(1);
    bits.read(1);
    if (bits.read(1)) for (int i = 0; i < 4; i++) bits.number();

    size_t same = bits.at;      // up to here nothing changes
    std::string more;           // single bits, as text
    if (!bits.read(1)) {
        more = "100000000";     // there is more, but none of the first eight things
    } else {
        if (bits.read(1) && bits.read(8) == 255) bits.read(32);
        if (bits.read(1)) bits.read(1);
        if (bits.read(1)) { bits.read(4); if (bits.read(1)) bits.read(24); }
        if (bits.read(1)) { bits.number(); bits.number(); }
        if (bits.read(1)) { bits.read(32); bits.read(32); bits.read(1); }
        const bool first = bits.read(1);
        if (first) skipTimes(bits);
        const bool second = bits.read(1);
        if (second) skipTimes(bits);
        if (first || second) bits.read(1);
        bits.read(1);
        same = bits.at;
        if (bits.read(1)) {
            bits.read(1);
            for (int i = 0; i < 4; i++) bits.number();
            const unsigned int turned = bits.number(), held = bits.number();
            if (turned == 0 && held <= kept) return sps; // it is there already
        }
    }
    if (!bits.good) return sps;

    Written out;
    Bits copy(plain);
    for (size_t i = 0; i < same; i++) out.bit(copy.read(1));
    for (size_t i = 0; i < more.size(); i++) out.bit(more[i] == '1');
    out.bit(1);                 // the promise follows
    out.bit(1);
    out.number(2);              // these four are the usual limits
    out.number(1);
    out.number(16);
    out.number(16);
    out.number(0);              // none has to wait for a later one
    out.number(kept);
    out.bit(1);                 // the end
    return escape(out.data);
}

std::string LockedPicture::tidy(const std::string &unit)
{
    std::string out;
    const std::vector<std::pair<size_t, size_t> > all = parts(unit);
    for (size_t i = 0; i < all.size(); i++) {
        std::string part = unit.substr(all[i].first, all[i].second);
        while (part.size() > 1 && part[part.size() - 1] == 0) part.erase(part.size() - 1);
        const int type = (Byte)part[0] & 31;
        if (type == 9 || type == 12) continue; // only say that a picture begins, or fill up
        out += START + (type == 7 ? promise(part) : part);
    }
    return out;
}

// Where H.264 has the zeros of its start code, a whole picture in VP8 has 9d, and the others
// begin with an odd byte
bool LockedPicture::vp8(const std::string &unit)
{
    return !unit.empty() && unit.compare(0, START.size(), START) != 0;
}

bool LockedPicture::whole(const std::string &unit)
{
    if (vp8(unit)) return !((Byte)unit[0] & 1);
    bool found = false;
    return readable(unit, &found) > 0 && found;
}

// Which settings a picture is for comes after two other numbers, and can be in the locked part
static unsigned int settingsOf(const std::string &slice)
{
    const std::string plain = unescape(slice.substr(1, 24));
    Bits bits(plain);
    bits.number();
    bits.number();
    const unsigned int id = bits.number();
    return bits.good ? id : ~0u;
}

std::string LockedPicture::lock(FrameKeys &keys, const std::string &unit, int index)
{
    bool first = false;
    const size_t clear = readable(unit, &first);
    if (!clear) return std::string();
    const unsigned int id = settingsOf(unit.substr(clear - 2, 32));
    std::string out;
    // Chrome reads that number before it opens the picture, and leaves out a whole one if it
    // makes no sense. So try again until it reads as the right one by chance.
    for (int i = 0; i < 100; i++) {
        const std::string locked = keys.lock(unit, index, clear);
        if (locked.empty()) return locked;
        out = locked.substr(0, clear) + escape(locked.substr(clear));
        if (!first || settingsOf(out.substr(clear - 2, 32)) == id) break;
    }
    return out;
}

std::string LockedPicture::open(const FrameKeys &keys, const std::string &unit)
{
    if (vp8(unit)) return keys.open(unit, whole(unit) ? 10 : 3);
    const size_t clear = readable(unit);
    if (!clear) return std::string();
    return keys.open(unit.substr(0, clear) + unescape(unit.substr(clear)), clear);
}
