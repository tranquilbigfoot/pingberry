#ifndef FRAMEKEYS_HPP
#define FRAMEKEYS_HPP

#include <map>
#include <string>

// In a call through a server (LiveKit), each piece of sound is locked once more, so that the
// server can only pass it on. This has the keys of one person, and does what LiveKit's apps
// do: AES-128-GCM with a key made from the shared one (HKDF), where the first bytes stay
// readable: one of sound, more of a picture (see LockedPicture). Free of Qt, like CallLink.
class FrameKeys
{
public:
    FrameKeys();
    // raw is as it came through Matrix. A new key gets a new index, and the ones before stay
    // for what is still on its way. An index comes again after 256.
    bool set(int index, const std::string &raw);
    bool empty() const { return mKeys.empty(); }
    // With the key of that index. Empty if there is none, or it failed.
    std::string lock(const std::string &plain, int index, size_t readable = 1);
    // Empty if there is no key for it yet, or it was changed on the way
    std::string open(const std::string &locked, size_t readable = 1) const;

private:
    std::map<int, std::string> mKeys;
    std::string mStart;             // makes the numbers differ from those of other calls
    unsigned long long mCount;      // a number must never be used twice with the same key
};

#endif
