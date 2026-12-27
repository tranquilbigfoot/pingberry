#include "BackupCrypto.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

#include <olm/olm.h>
#include <olm/pk.h>
#include <olm/crypto.h>
#include <olm/base64.h>
#include <olm/pickle_encoding.h>

namespace
{

const char BASE58_ALPHABET[] =
    "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

const unsigned char RECOVERY_KEY_PREFIX[2] = { 0x8B, 0x01 };

const size_t MAC_LENGTH = 8;

const uint8_t *bytes(const std::string &s)
{
    return reinterpret_cast<const uint8_t *>(s.data());
}

std::string encodeBase58(const std::string &input)
{
    // digits is little-endian base 58
    std::vector<int> digits;
    size_t leadingZeros = 0;
    while (leadingZeros < input.size() && input[leadingZeros] == 0)
        leadingZeros++;

    for (size_t i = leadingZeros; i < input.size(); i++) {
        int carry = (unsigned char)input[i];
        for (size_t j = 0; j < digits.size(); j++) {
            carry += digits[j] * 256;
            digits[j] = carry % 58;
            carry /= 58;
        }
        while (carry > 0) {
            digits.push_back(carry % 58);
            carry /= 58;
        }
    }

    std::string out(leadingZeros, '1');
    for (size_t i = digits.size(); i > 0; i--)
        out += BASE58_ALPHABET[digits[i - 1]];
    return out;
}

bool decodeBase58(const std::string &input, std::string &out)
{
    // decoded is little-endian base 256
    std::vector<int> decoded;
    size_t leadingOnes = 0;
    while (leadingOnes < input.size() && input[leadingOnes] == '1')
        leadingOnes++;

    for (size_t i = leadingOnes; i < input.size(); i++) {
        const char *p = input[i] ? strchr(BASE58_ALPHABET, input[i]) : NULL;
        if (!p) return false;
        int carry = (int)(p - BASE58_ALPHABET);
        for (size_t j = 0; j < decoded.size(); j++) {
            carry += decoded[j] * 58;
            decoded[j] = carry & 0xFF;
            carry >>= 8;
        }
        while (carry > 0) {
            decoded.push_back(carry & 0xFF);
            carry >>= 8;
        }
    }

    out.assign(leadingOnes, '\0');
    for (size_t i = decoded.size(); i > 0; i--)
        out += (char)decoded[i - 1];
    return true;
}

std::string stripPadding(const std::string &b64)
{
    size_t end = b64.size();
    while (end > 0 && b64[end - 1] == '=') end--;
    return b64.substr(0, end);
}

bool constantTimeEquals(const std::string &a, const std::string &b)
{
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); i++)
        diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

} // namespace

namespace BackupCrypto
{

bool secureRandom(size_t length, std::string &out)
{
    out.clear();
    if (length == 0) return true;

    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IONBF, 0);
    std::string buf(length, '\0');
    size_t got = fread(&buf[0], 1, length, f);
    fclose(f);
    if (got != length) return false;

    out.swap(buf);
    return true;
}

bool decodeBase64(const std::string &b64, std::string &out)
{
    out.clear();
    std::string in = stripPadding(b64);
    if (in.empty() || in.size() % 4 == 1) return false;
    for (size_t i = 0; i < in.size(); i++) {
        char c = in[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '+' || c == '/';
        if (!ok) return false;
    }
    out.resize(_olm_decode_base64_length(in.size()));
    _olm_decode_base64(bytes(in), in.size(), reinterpret_cast<uint8_t *>(&out[0]));
    return true;
}

std::string encodeRecoveryKey(const std::string &key)
{
    if (key.size() != KEY_LENGTH) return std::string();

    std::string raw((const char *)RECOVERY_KEY_PREFIX, sizeof(RECOVERY_KEY_PREFIX));
    raw += key;
    char parity = 0;
    for (size_t i = 0; i < raw.size(); i++) parity ^= raw[i];
    raw += parity;

    std::string b58 = encodeBase58(raw);
    std::string out;
    for (size_t i = 0; i < b58.size(); i++) {
        if (i > 0 && i % 4 == 0) out += ' ';
        out += b58[i];
    }
    return out;
}

bool decodeRecoveryKey(const std::string &text, std::string &key)
{
    key.clear();

    std::string compact;
    for (size_t i = 0; i < text.size(); i++) {
        char c = text[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            compact += c;
    }
    // A valid key is 48 characters; don't do quadratic work on a huge file
    if (compact.size() > 64) return false;

    std::string raw;
    if (!decodeBase58(compact, raw)) return false;
    if (raw.size() != sizeof(RECOVERY_KEY_PREFIX) + KEY_LENGTH + 1) return false;
    if (memcmp(raw.data(), RECOVERY_KEY_PREFIX, sizeof(RECOVERY_KEY_PREFIX)) != 0)
        return false;

    char parity = 0;
    for (size_t i = 0; i < raw.size(); i++) parity ^= raw[i];
    if (parity != 0) return false;

    key = raw.substr(sizeof(RECOVERY_KEY_PREFIX), KEY_LENGTH);
    return true;
}

std::string publicKeyFromPrivate(const std::string &privateKey)
{
    if (privateKey.size() != KEY_LENGTH) return std::string();

    std::vector<uint8_t> mem(olm_pk_decryption_size());
    OlmPkDecryption *dec = olm_pk_decryption(&mem[0]);
    std::string pub(olm_pk_key_length(), '\0');
    size_t r = olm_pk_key_from_private(dec, &pub[0], pub.size(),
                                       privateKey.data(), privateKey.size());
    olm_clear_pk_decryption(dec);
    return r == olm_error() ? std::string() : pub;
}

bool encryptSessionData(const std::string &publicKeyB64,
                        const std::string &plaintext,
                        const std::string &random,
                        std::string &ephemeralB64,
                        std::string &ciphertextB64,
                        std::string &macB64)
{
    std::string pub = stripPadding(publicKeyB64);
    std::string pubRaw;
    if (!decodeBase64(pub, pubRaw) || pubRaw.size() != KEY_LENGTH) return false;

    std::vector<uint8_t> mem(olm_pk_encryption_size());
    OlmPkEncryption *enc = olm_pk_encryption(&mem[0]);

    bool ok = false;
    if (random.size() == olm_pk_encrypt_random_length(enc) &&
        olm_pk_encryption_set_recipient_key(enc, pub.data(), pub.size()) != olm_error()) {
        ephemeralB64.assign(olm_pk_key_length(), '\0');
        ciphertextB64.assign(olm_pk_ciphertext_length(enc, plaintext.size()), '\0');
        macB64.assign(olm_pk_mac_length(enc), '\0');
        ok = olm_pk_encrypt(enc,
                            plaintext.data(), plaintext.size(),
                            &ciphertextB64[0], ciphertextB64.size(),
                            &macB64[0], macB64.size(),
                            &ephemeralB64[0], ephemeralB64.size(),
                            random.data(), random.size()) != olm_error();
    }
    olm_clear_pk_encryption(enc);
    return ok;
}

bool decryptSessionData(const std::string &privateKey,
                        const std::string &ephemeralB64,
                        const std::string &ciphertextB64,
                        const std::string &macB64,
                        std::string &plaintext)
{
    plaintext.clear();
    if (privateKey.size() != KEY_LENGTH) return false;

    // Validate everything up front: this comes from the server, and libolm
    // assumes sane lengths.
    std::string raw;
    if (!decodeBase64(ephemeralB64, raw) || raw.size() != KEY_LENGTH) return false;
    if (!decodeBase64(macB64, raw) || raw.size() != MAC_LENGTH) return false;
    if (!decodeBase64(ciphertextB64, raw) || raw.size() % 16 != 0) return false;

    std::string ephemeral  = stripPadding(ephemeralB64);
    std::string mac        = stripPadding(macB64);
    std::string ciphertext = stripPadding(ciphertextB64); // destroyed by olm

    std::vector<uint8_t> mem(olm_pk_decryption_size());
    OlmPkDecryption *dec = olm_pk_decryption(&mem[0]);
    std::string pub(olm_pk_key_length(), '\0');

    bool ok = false;
    if (olm_pk_key_from_private(dec, &pub[0], pub.size(),
                                privateKey.data(), privateKey.size()) != olm_error()) {
        std::string buf(olm_pk_max_plaintext_length(dec, ciphertext.size()), '\0');
        size_t len = olm_pk_decrypt(dec,
                                    ephemeral.data(), ephemeral.size(),
                                    mac.data(), mac.size(),
                                    &ciphertext[0], ciphertext.size(),
                                    &buf[0], buf.size());
        if (len != olm_error() && len <= buf.size()) {
            plaintext.assign(buf, 0, len);
            ok = true;
        }
    }
    olm_clear_pk_decryption(dec);
    return ok;
}

std::string encodeBase64(const std::string &data)
{
    std::string out(_olm_encode_base64_length(data.size()), '\0');
    if (!out.empty()) _olm_encode_base64(bytes(data), data.size(), reinterpret_cast<uint8_t *>(&out[0]));
    return out;
}

// AES-256-CTR, which is the same in both directions. libolm only has CBC; one CBC block
// with a zero IV is ECB.
static std::string secretCipher(const uint8_t *key, const std::string &iv, const std::string &in)
{
    _olm_aes256_key aesKey;
    memcpy(aesKey.key, key, 32);
    _olm_aes256_iv zeroIv;
    memset(zeroIv.iv, 0, sizeof(zeroIv.iv));
    uint8_t counter[16];
    memcpy(counter, iv.data(), 16);

    std::string out(in.size(), '\0');
    for (size_t offset = 0; offset < in.size(); offset += 16) {
        uint8_t keystream[32]; // block + PKCS#7 padding block
        _olm_crypto_aes_encrypt_cbc(&aesKey, &zeroIv, counter, 16, keystream);
        for (size_t i = 0; i < 16 && offset + i < in.size(); i++)
            out[offset + i] = (char)(in[offset + i] ^ keystream[i]);
        for (int i = 15; i >= 0; i--)
            if (++counter[i] != 0) break;
    }
    return out;
}

bool decryptSecret(const std::string &storageKey,
                   const std::string &secretName,
                   const std::string &ivB64,
                   const std::string &ciphertextB64,
                   const std::string &macB64,
                   std::string &plaintext)
{
    plaintext.clear();
    std::string iv, ciphertext, mac;
    if (storageKey.size() != KEY_LENGTH ||
        !decodeBase64(ivB64, iv) || iv.size() != 16 ||
        !decodeBase64(ciphertextB64, ciphertext) ||
        !decodeBase64(macB64, mac))
        return false;

    // HKDF-SHA-256, salt = 32 zero bytes, info = secret name -> AES key + MAC key
    const uint8_t salt[32] = { 0 };
    uint8_t keys[64];
    // NB: olm/crypto.h names these parameters in the wrong order. The
    // implementation takes the salt first, then the info.
    _olm_crypto_hkdf_sha256(bytes(storageKey), storageKey.size(),
                            salt, sizeof(salt),
                            bytes(secretName), secretName.size(),
                            keys, sizeof(keys));

    // The MAC is over the raw ciphertext (unlike the backup algorithm's)
    std::string expected(SHA256_OUTPUT_LENGTH, '\0');
    _olm_crypto_hmac_sha256(keys + 32, 32, bytes(ciphertext), ciphertext.size(),
                            reinterpret_cast<uint8_t *>(&expected[0]));
    if (!constantTimeEquals(mac, expected)) return false;

    plaintext = secretCipher(keys, iv, ciphertext);
    return true;
}

bool encryptSecret(const std::string &storageKey,
                   const std::string &secretName,
                   const std::string &plaintext,
                   const std::string &random,
                   std::string &ivB64,
                   std::string &ciphertextB64,
                   std::string &macB64)
{
    if (storageKey.size() != KEY_LENGTH || random.size() != 16) return false;
    std::string iv = random;
    iv[8] = (char)(iv[8] & 0x7f); // the specification asks for this bit to be 0

    const uint8_t salt[32] = { 0 };
    uint8_t keys[64];
    _olm_crypto_hkdf_sha256(bytes(storageKey), storageKey.size(), salt, sizeof(salt), // see decryptSecret()
                            bytes(secretName), secretName.size(), keys, sizeof(keys));
    std::string ciphertext = secretCipher(keys, iv, plaintext);
    std::string mac(SHA256_OUTPUT_LENGTH, '\0');
    _olm_crypto_hmac_sha256(keys + 32, 32, bytes(ciphertext), ciphertext.size(),
                            reinterpret_cast<uint8_t *>(&mac[0]));
    ivB64         = encodeBase64(iv);
    ciphertextB64 = encodeBase64(ciphertext);
    macB64        = encodeBase64(mac);
    return true;
}

std::string lock(const std::string &key, const std::string &plaintext)
{
    if (key.empty()) return std::string();
    std::string out(_olm_enc_output_length(plaintext.size()), '\0');
    uint8_t *buffer = reinterpret_cast<uint8_t *>(&out[0]);
    memcpy(_olm_enc_output_pos(buffer, plaintext.size()), plaintext.data(), plaintext.size());
    size_t length = _olm_enc_output(bytes(key), key.size(), buffer, plaintext.size());
    if (length == olm_error()) return std::string();
    out.resize(length);
    return out;
}

bool unlock(const std::string &key, const std::string &locked, std::string &plaintext)
{
    plaintext.clear();
    if (key.empty() || locked.empty()) return false;
    std::string buffer = locked; // opened in place
    // The compiler may share the text of strings, and libolm writes through the pointer
    uint8_t *data = reinterpret_cast<uint8_t *>(&buffer[0]);
    enum OlmErrorCode error = OLM_SUCCESS;
    size_t length = _olm_enc_input(bytes(key), key.size(), data, buffer.size(), &error);
    if (length == olm_error() || length > buffer.size()) return false;
    plaintext.assign(buffer, 0, length);
    return true;
}

static std::string signWithSeed(const std::string &seed, const std::string *message)
{
    if (seed.size() != KEY_LENGTH) return std::string();

    std::vector<uint8_t> mem(olm_pk_signing_size());
    OlmPkSigning *signing = olm_pk_signing(&mem[0]);
    std::string pub(olm_pk_signing_public_key_length(), '\0');
    std::string sig(olm_pk_signature_length(), '\0');

    bool ok = olm_pk_signing_key_from_seed(signing, &pub[0], pub.size(),
                                           seed.data(), seed.size()) != olm_error();
    if (ok && message)
        ok = olm_pk_sign(signing, bytes(*message), message->size(),
                         reinterpret_cast<uint8_t *>(&sig[0]), sig.size()) != olm_error();
    olm_clear_pk_signing(signing);
    if (!ok) return std::string();
    return message ? sig : pub;
}

std::string signingPublicKey(const std::string &seed)
{
    return signWithSeed(seed, NULL);
}

std::string sign(const std::string &seed, const std::string &message)
{
    return signWithSeed(seed, &message);
}

} // namespace BackupCrypto
