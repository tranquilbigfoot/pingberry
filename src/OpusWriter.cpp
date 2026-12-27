#include "OpusWriter.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <vector>

#include <opus.h>
#include <ogg/ogg.h>

namespace
{

const int RATE = 48000;          // Ogg Opus counts time in 48 kHz samples
const int FRAME = RATE / 50;     // 20 ms
const int BITRATE = 24000;       // plenty for speech

uint32_t le32(const unsigned char *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint16_t le16(const unsigned char *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

void putLe(std::string &out, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++)
        out += (char)((value >> (8 * i)) & 0xFF);
}

struct File
{
    FILE *f;
    File(const std::string &path, const char *mode) : f(fopen(path.c_str(), mode)) {}
    ~File() { close(); }
    bool close()
    {
        if (!f) return true;
        bool ok = fclose(f) == 0;
        f = NULL;
        return ok;
    }
};

// Reads mono samples at 48 kHz from a WAV file of any rate and channel count
class WavReader
{
public:
    explicit WavReader(FILE *f) : mFile(f), mChannels(0), mRate(0), mLeft(0),
                                  mPos(0), mPrev(0), mNext(0), mStarted(false), mEnd(false) {}

    std::string open()
    {
        unsigned char h[12];
        if (fread(h, 1, 12, mFile) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
            return "not a WAV file";
        for (;;) {
            unsigned char c[8];
            if (fread(c, 1, 8, mFile) != 8) return "WAV file has no audio";
            uint32_t size = le32(c + 4);
            if (!memcmp(c, "data", 4)) {
                if (!mRate) return "WAV file has no format";
                // The size is 0 or huge if the recorder never went back to fill it in
                mLeft = (size == 0) ? 0xFFFFFFFFu : size;
                return std::string();
            }
            if (!memcmp(c, "fmt ", 4)) {
                unsigned char f[16];
                if (size < 16 || fread(f, 1, 16, mFile) != 16) return "bad WAV format";
                int tag = le16(f);
                mChannels = le16(f + 2);
                mRate = le32(f + 4);
                if ((tag != 1 && tag != 0xFFFE) || le16(f + 14) != 16)
                    return "WAV file is not 16-bit PCM";
                if (mChannels < 1 || mChannels > 8 || mRate < 4000 || mRate > 192000)
                    return "unsupported WAV format";
                size -= 16;
            }
            if (fseek(mFile, (long)(size + (size & 1)), SEEK_CUR) != 0) return "bad WAV file";
        }
    }

    // Fills out with up to count samples, returns how many. Linear interpolation
    // is good enough for speech.
    int read(int16_t *out, int count)
    {
        if (!mStarted) {
            mStarted = true;
            if (!next(mPrev)) { mEnd = true; return 0; }
            if (!next(mNext)) mNext = mPrev;
        }
        int n = 0;
        while (n < count && !mEnd) {
            out[n++] = (int16_t)(mPrev + (int)(((int64_t)(mNext - mPrev) * mPos) / RATE));
            mPos += mRate;
            while (mPos >= (uint32_t)RATE) {
                mPos -= RATE;
                mPrev = mNext;
                if (!next(mNext)) { mEnd = true; break; }
            }
        }
        return n;
    }

private:
    bool next(int &sample)
    {
        unsigned char b[16];
        uint32_t size = (uint32_t)mChannels * 2;
        if (mLeft < size || fread(b, 1, size, mFile) != size) return false;
        mLeft -= size;
        int sum = 0;
        for (int i = 0; i < mChannels; i++)
            sum += (int16_t)le16(b + 2 * i);
        sample = sum / mChannels;
        return true;
    }

    FILE *mFile;
    int mChannels;
    uint32_t mRate, mLeft, mPos;
    int mPrev, mNext;
    bool mStarted, mEnd;
};

class OggWriter
{
public:
    explicit OggWriter(FILE *f) : mFile(f), mPacketNo(0), mOk(true)
    {
        ogg_stream_init(&mStream, (int)time(NULL));
    }
    ~OggWriter() { ogg_stream_clear(&mStream); }

    void packet(const unsigned char *data, long size, int64_t granule, bool last)
    {
        ogg_packet op;
        op.packet     = const_cast<unsigned char *>(data);
        op.bytes      = size;
        op.b_o_s      = mPacketNo == 0;
        op.e_o_s      = last;
        op.granulepos = granule;
        op.packetno   = mPacketNo++;
        if (ogg_stream_packetin(&mStream, &op) != 0) mOk = false;
    }

    void flush()
    {
        ogg_page page;
        while (ogg_stream_flush(&mStream, &page)) {
            if (fwrite(page.header, 1, page.header_len, mFile) != (size_t)page.header_len ||
                fwrite(page.body, 1, page.body_len, mFile) != (size_t)page.body_len)
                mOk = false;
        }
    }

    bool ok() const { return mOk; }

private:
    FILE *mFile;
    ogg_stream_state mStream;
    int64_t mPacketNo;
    bool mOk;
};

// Reduce the peak of each frame to at most 60 values, relative to the loudest
std::vector<int> makeWaveform(const std::vector<int> &peaks)
{
    const size_t count = peaks.size() < 60 ? peaks.size() : 60;
    int loudest = 2000; // so that near-silence isn't blown up to full height
    for (size_t i = 0; i < peaks.size(); i++)
        if (peaks[i] > loudest) loudest = peaks[i];

    std::vector<int> waveform(count);
    for (size_t i = 0; i < count; i++) {
        int peak = 0;
        for (size_t j = i * peaks.size() / count; j < (i + 1) * peaks.size() / count; j++)
            if (peaks[j] > peak) peak = peaks[j];
        waveform[i] = peak * 1024 / loudest;
    }
    return waveform;
}

std::string convert(FILE *in, FILE *out, OpusEncoder *encoder, int &durationMs,
                    std::vector<int> &waveform)
{
    WavReader wav(in);
    std::string error = wav.open();
    if (!error.empty()) return error;

    opus_encoder_ctl(encoder, OPUS_SET_BITRATE(BITRATE));
    opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(5)); // quick enough on the phone
    opus_int32 lookahead = 0;
    opus_encoder_ctl(encoder, OPUS_GET_LOOKAHEAD(&lookahead));

    OggWriter ogg(out);
    std::string head("OpusHead");
    putLe(head, 1, 1);          // version
    putLe(head, 1, 1);          // channels
    putLe(head, lookahead, 2);  // samples the decoder must skip
    putLe(head, RATE, 4);
    putLe(head, 0, 2);          // gain
    putLe(head, 0, 1);          // channel mapping
    ogg.packet((const unsigned char *)head.data(), head.size(), 0, false);
    ogg.flush();                // each header needs its own page

    std::string tags("OpusTags");
    putLe(tags, 4, 4);
    tags += "BB10";
    putLe(tags, 0, 4);          // no comments
    ogg.packet((const unsigned char *)tags.data(), tags.size(), 0, false);
    ogg.flush();

    int64_t samples = 0;  // real audio read
    int64_t encoded = 0;  // audio given to the encoder, with padding
    bool ended = false;
    int inPage = 0;
    std::vector<int16_t> pcm(FRAME);
    std::vector<int> peaks;
    std::vector<unsigned char> packet(1500);

    for (;;) {
        int got = 0;
        if (!ended) {
            got = wav.read(&pcm[0], FRAME);
            samples += got;
            ended = got < FRAME;
        }
        if (samples == 0) return "nothing was recorded";
        for (int i = got; i < FRAME; i++) pcm[i] = 0;
        if (got > 0) {
            int peak = 0;
            for (int i = 0; i < got; i++) {
                int level = pcm[i] < 0 ? -(int)pcm[i] : pcm[i];
                if (level > peak) peak = level;
            }
            peaks.push_back(peak);
        }

        int size = opus_encode(encoder, &pcm[0], FRAME, &packet[0], packet.size());
        if (size < 0) return std::string("Opus error: ") + opus_strerror(size);
        encoded += FRAME;

        // Everything is out once the encoder's delay has been pushed through
        bool last = ended && encoded >= samples + lookahead;
        // The final position also tells the decoder to drop our padding
        ogg.packet(&packet[0], size, last ? samples + lookahead : encoded, last);
        if (++inPage == 50 || last) {
            ogg.flush();
            inPage = 0;
        }
        if (!ogg.ok()) return "could not write the file";
        if (last) break;
    }
    durationMs = (int)(samples * 1000 / RATE);
    waveform = makeWaveform(peaks);
    return std::string();
}

} // namespace

std::string OpusWriter::wavToOpus(const std::string &source, const std::string &target,
                                  int &durationMs, std::vector<int> &waveform)
{
    File in(source, "rb");
    if (!in.f) return "could not open the recording";
    File out(target, "wb");
    if (!out.f) return "could not create the file";

    int err = 0;
    OpusEncoder *encoder = opus_encoder_create(RATE, 1, OPUS_APPLICATION_VOIP, &err);
    std::string error = encoder ? convert(in.f, out.f, encoder, durationMs, waveform)
                                : std::string("could not start the Opus encoder");
    if (encoder) opus_encoder_destroy(encoder);
    if (!out.close() && error.empty()) error = "could not write the file";
    if (!error.empty()) remove(target.c_str());
    return error;
}
