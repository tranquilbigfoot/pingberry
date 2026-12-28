#include "FrameKeys.hpp"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <string.h>

typedef unsigned char Byte;

static const size_t NUMBER = 12, TAG = 16;

static const Byte *bytes(const std::string &s) { return reinterpret_cast<const Byte *>(s.data()); }

static std::string hmac256(const std::string &key, const std::string &data)
{
    Byte mac[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    if (!HMAC(EVP_sha256(), key.data(), (int)key.size(), bytes(data), data.size(), mac, &size)) return std::string();
    return std::string(reinterpret_cast<char *>(mac), size);
}

FrameKeys::FrameKeys() : mStart(NUMBER - 8, 0), mCount(0)
{
    if (RAND_bytes(reinterpret_cast<Byte *>(&mStart[0]), (int)mStart.size()) != 1) mStart.clear();
}

bool FrameKeys::set(int index, const std::string &raw)
{
    if (index < 0 || index > 255 || raw.size() < 16 || raw.size() > 64) return false;
    // HKDF (RFC 5869) with the salt and the 128 empty bytes that LiveKit has
    const std::string made = hmac256(hmac256("LKFrameEncryptionKey", raw), std::string(128, 0) + '\1');
    if (made.size() != 32) return false;
    mKeys[index] = made.substr(0, 16);
    return true;
}

std::string FrameKeys::lock(const std::string &plain, int index, size_t readable)
{
    std::map<int, std::string>::const_iterator key = mKeys.find(index);
    if (key == mKeys.end() || mStart.empty() || plain.size() < readable) return std::string();
    // Without zeros. In a picture they would have to be changed (see LockedPicture), and
    // LiveKit's apps for phones read the number before they change it back.
    std::string number = mStart;
    unsigned long long count = ++mCount;
    for (int i = 0; i < 8; i++, count /= 255) number += (char)(count % 255 + 1);
    for (size_t i = 0; i < number.size(); i++) if (!number[i]) number[i] = 1;

    std::string out = plain.substr(0, readable) + std::string(plain.size() - readable + TAG, 0);
    Byte *to = reinterpret_cast<Byte *>(&out[0]) + readable;
    int size = 0, rest = 0;
    EVP_CIPHER_CTX *context = EVP_CIPHER_CTX_new();
    bool ok = context && EVP_EncryptInit_ex(context, EVP_aes_128_gcm(), 0, bytes(key->second), bytes(number)) == 1 &&
              EVP_EncryptUpdate(context, 0, &size, bytes(plain), (int)readable) == 1 &&
              EVP_EncryptUpdate(context, to, &size, bytes(plain) + readable, (int)(plain.size() - readable)) == 1 &&
              EVP_EncryptFinal_ex(context, to + size, &rest) == 1 &&
              EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_GET_TAG, TAG, to + plain.size() - readable) == 1;
    EVP_CIPHER_CTX_free(context);
    return ok ? out + number + (char)NUMBER + (char)index : std::string();
}

std::string FrameKeys::open(const std::string &locked, size_t readable) const
{
    const size_t end = locked.size();
    if (end < readable + TAG + NUMBER + 2 || (Byte)locked[end - 2] != NUMBER) return std::string();
    std::map<int, std::string>::const_iterator key = mKeys.find((Byte)locked[end - 1]);
    if (key == mKeys.end()) return std::string();
    const std::string number = locked.substr(end - 2 - NUMBER, NUMBER);
    const size_t inside = end - 2 - NUMBER - TAG - readable;
    std::string tag = locked.substr(readable + inside, TAG);

    std::string out = locked.substr(0, readable) + std::string(inside + 1, 0); // never of no size
    Byte *to = reinterpret_cast<Byte *>(&out[0]) + readable;
    int size = 0, rest = 0;
    EVP_CIPHER_CTX *context = EVP_CIPHER_CTX_new();
    bool ok = context && EVP_DecryptInit_ex(context, EVP_aes_128_gcm(), 0, bytes(key->second), bytes(number)) == 1 &&
              EVP_DecryptUpdate(context, 0, &size, bytes(locked), (int)readable) == 1 &&
              EVP_DecryptUpdate(context, to, &size, bytes(locked) + readable, (int)inside) == 1 &&
              EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_SET_TAG, TAG, &tag[0]) == 1 &&
              EVP_DecryptFinal_ex(context, to + size, &rest) == 1;
    EVP_CIPHER_CTX_free(context);
    return ok ? out.substr(0, readable + inside) : std::string();
}
