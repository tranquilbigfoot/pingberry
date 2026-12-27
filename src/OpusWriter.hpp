#ifndef OPUSWRITER_HPP
#define OPUSWRITER_HPP

#include <string>
#include <vector>

// Converts a 16-bit PCM WAV file to a mono Ogg Opus voice recording. Free of Qt
// so it can be compiled and tested on a desktop machine.
namespace OpusWriter
{
    // On success returns an empty string and sets durationMs and waveform,
    // otherwise returns the reason. target is removed again on failure.
    // waveform is the loudness over time: up to 60 values from 0 to 1024.
    std::string wavToOpus(const std::string &source, const std::string &target,
                          int &durationMs, std::vector<int> &waveform);
}

#endif
