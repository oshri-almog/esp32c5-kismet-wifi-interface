/*
 * kr-aero: the Inmarsat Aero front end of the app's "Inmarsat Aero 1545 MHz" preset. A program of
 * its own (libkraero.so, installed like librtl_433.so), one per dongle, which the app's
 * decoder-process framework starts with the dongle's samples on stdin.
 *
 * It reads 8-bit I/Q on stdin (1.536 MS/s by default: the app's I/Q writer, or a recording),
 * centred on --center, and:
 *
 *  - splits out each channel of the channel plan (by default Alphasat's at 25E: eleven 600 bps
 *    and one 1200 bps P-channel, and six 10500 bps Aero-H channels) with one shared FFT
 *    filter bank: a 16384-point FFT of each half-overlapping block, and per channel the bins
 *    around it, shaped and brought back by a small inverse FFT, at 12 kHz (600 bps), 24 kHz
 *    (1200 bps) or 48 kHz (10500 bps): the rates JAERO's demodulators are tuned for;
 *  - finds the dongle's frequency error itself: the averaged spectrum is matched against the
 *    channel plan, within +-(--search) Hz, and every channel moves with it. The P-channels are
 *    only about 5 kHz apart, and a dongle without a TCXO is several kHz off at 1.5 GHz;
 *  - runs JAERO's demodulator (MSK for 600 and 1200 bps, OQPSK for 10500) and its AeroL decoder
 *    on each channel: jaero_dsp, the Qt-free port of JAERO's DSP in inmarsat-sniffer (MIT), with
 *    libcorrect's Viterbi decoder (BSD-3-Clause). The channels are shared among --threads
 *    threads (default 4): the whole plan is about half a PC core's time, an Aero-H channel about
 *    five times a P-channel;
 *  - prints one JSON line for each ACARS message, or other user data, the ground station sends
 *    an aircraft: identifiers only. The AES ID (the aircraft's ICAO 24-bit address), the ground
 *    earth station, the ACARS registration, label, block ID and mode, whether the message has
 *    text, the channel and its level. **Never the message text**, nor any other user data:
 *    they are not copied out of the decoder's item at all. C-channel assignments (a voice call
 *    being set up) are counted, not printed; 8400 bps channels (C-channel voice) are refused.
 *
 * The L-band channels carry the ground-to-air direction only (the aircraft's own transmissions
 * reach the ground station on C-band): every message is an uplink, and none carries the
 * aircraft's position.
 *
 * Its lines (stdout), each one JSON object:
 *   {"kr":"start","center_hz":..,"rate":..,"channels":N,"search_hz":..}       options good, reading
 *   {"kr":"offset","offset_hz":..,"lit":N}            the dongle's error found, or changed
 *   {"kr":"msg","kind":"acars"|"data","freq_hz":..,"bps":..,"aes":"f00001","ges":..,
 *    "reg":"TEST01","label":"H1","bi":"A","mode":"2","text":true,"snr_db":..,"ebno_db":..}
 *   {"kr":"stats","seconds":..,"locked":N,"lit":N,"channels":N,"messages":N,"calls":N,"restarts":N}
 *                                    every --stats s of samples, and at the end of the input
 *   {"kr":"error","message":".."}                     a configuration error, then exit status 2
 *
 * Options: kr-aero --help. Exit status: 0 at the end of the input, 2 for a configuration error
 * (an option, a value, a channel), which no restart cures; --check answers whether the options
 * are good (0 or 2) without reading a sample.
 *
 * A test mode (--audio RATE:BPS[:HZ]) reads one channel as 16-bit mono audio instead, the way
 * JAERO's own samples are recorded (a receiver's USB audio, the signal at HZ), for the tests.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
// JAERO's code asserts its invariants: kept, so that a broken one ends kr-aero (and the app
// starts it again) instead of reading past a buffer
#undef NDEBUG
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "aerol.h"
#include "jfft.h"
#include "mskdemodulator.h"
#include "oqpskdemodulator.h"

typedef std::complex<double> cpx;

static const int CONFIG_ERROR = 2;
static const int MAX_CHANNELS = 64;

/** A channel of the plan: its frequency (Hz) and bit rate */
struct PlanEntry {
    long long freq;
    int bps;
};

/*
 * Alphasat (25E), as SDRReceiver's sample_ini/sdr_25E.ini lists it (MIT): eleven 600 bps
 * P-channels and one 1200 bps, six 10500 bps Aero-H channels. Its nine 8400 bps channels are
 * C-channel voice, and are left out.
 */
static const PlanEntry PLAN_25E[] = {
    {1545005146, 600}, {1545114134, 600}, {1545119063, 600}, {1545124261, 1200},
    {1545129563, 600}, {1545159288, 600}, {1545164682, 600}, {1545183905, 600},
    {1545189244, 600}, {1545214573, 600}, {1545219706, 600}, {1545224996, 600},
    {1546005300, 10500}, {1546019800, 10500}, {1546034700, 10500}, {1546084600, 10500},
    {1546099900, 10500}, {1546114200, 10500},
};

/* ---------------------------------------------------------------------------------------- */

static std::atomic<long long> messages(0), calls(0);
static std::mutex out_lock;  // the channels' threads print too

/** A line to stdout, whole: the app reads them as they come */
static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...)
{
    std::lock_guard<std::mutex> hold(out_lock);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fputc('\n', stdout);
    fflush(stdout);
}

/** A configuration error: said on stdout (for the app) and stderr, then exit status 2 */
static void config_error(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
static void config_error(const char *fmt, ...)
{
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    // the message is ours (options and numbers), but an option the user typed may hold anything:
    // only printable ASCII, and no quote or backslash, goes into the JSON
    for (char *p = msg; *p; p++) {
        if (*p < 0x20 || *p > 0x7e || *p == '"' || *p == '\\') *p = '?';
    }
    out("{\"kr\":\"error\",\"message\":\"%s\"}", msg);
    fprintf(stderr, "kr-aero: %s\n", msg);
    exit(CONFIG_ERROR);
}

/* ------------------------------------------------------------------- the decoder's items */

/** A character an identifier may hold in the JSON: printable ASCII but '"' and '\' */
static bool plain(int c) { return c > 0x20 && c < 0x7f && c != '"' && c != '\\'; }

/**
 * The ACARS registration as the uplink carries it, without its leading dots (AeroL takes them
 * off): 1-7 of A-Z, 0-9 and '-', else empty (not sent).
 */
static std::string registration(const std::vector<uint8_t> &r)
{
    std::string s;
    for (uint8_t c : r) {
        if (c == '.' && s.empty()) continue;
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return "";
        s += (char)c;
    }
    return s.size() <= 7 ? s : "";
}

/** One channel: its place in the filter bank, its demodulator and decoder, and what it heard */
struct Channel {
    int index;
    long long freq;  // as planned, Hz
    int bps;
    int decim;  // rate / its own rate
    int m;  // its inverse FFT's size
    double fs;  // its own rate, Hz
    int bin;  // its centre's bin in the big FFT (offset applied), 0..n-1
    double residual;  // what the bin leaves of its centre, Hz, taken out by an NCO
    double nco_phase;
    std::vector<double> shape;  // the filter over its m bins, centred
    JFFT ifft;
    std::vector<cpx> spec;
    std::vector<double> iq;  // its output, interleaved I/Q, for the demodulator
    double gain;  // its AGC's
    MskDemodulator *msk;
    OqpskDemodulator *oqpsk;
    AeroL *aerol;
    std::atomic<bool> locked;  // its demodulator says it has the signal (its threads write it)
    std::atomic<long long> good_sus;  // signal units with a good CRC so far
    long long good_seen;  // good_sus when last looked at
    long long quiet_since;  // the block since which it has had a signal but no good signal unit
    int quiet_looks, quiet_locked;  // the watchdog's looks since then, and how many found it locked
    int restarts;  // of its decoder (AeroL), for a signal it stopped decoding
    double band_power;  // its averaged power over the bins of its signal, for the level
    double snr_db;  // over the noise in a bandwidth of its bit rate; NAN until measured
    bool heard;  // over the noise at the last look, and not a stronger one's sidebands (the stats' "lit")
};

static double channel_ebno(const Channel *c)
{
    double v = c->msk ? c->msk->getEbNo() : c->oqpsk ? c->oqpsk->getEbNo() : NAN;
    return std::isfinite(v) ? v : NAN;
}

static void print_number(std::string &s, const char *key, double v)
{
    if (!std::isfinite(v)) return;
    char b[64];
    snprintf(b, sizeof b, ",\"%s\":%.1f", key, v);
    s += b;
}

/** AeroL's message: identifiers only, never the text or user data */
static void on_acars(ACARSItem &item, void *user)
{
    Channel *c = (Channel *)user;
    if (!item.valid || item.isuitem.AESID == 0 || item.isuitem.AESID > 0xFFFFFF) return;
    char head[256];
    snprintf(head, sizeof head, "{\"kr\":\"msg\",\"kind\":\"%s\",\"freq_hz\":%lld,\"bps\":%d,\"aes\":\"%06x\",\"ges\":%u",
             item.nonacars ? "data" : "acars", c->freq, c->bps, (unsigned)item.isuitem.AESID, (unsigned)item.isuitem.GESID);
    std::string s(head);
    if (!item.nonacars) {
        std::string reg = registration(item.PLANEREG);
        if (!reg.empty()) s += ",\"reg\":\"" + reg + "\"";
        if (item.LABEL.size() == 2) {
            // a label's DEL is shown 'd', as ACARS decoders show "_d"
            int l0 = item.LABEL[0], l1 = item.LABEL[1] == 0x7f ? 'd' : item.LABEL[1];
            if (plain(l0) && plain(l1)) {
                s += ",\"label\":\"";
                s += (char)l0;
                s += (char)l1;
                s += "\"";
            }
        }
        if (plain(item.BI)) {
            s += ",\"bi\":\"";
            s += (char)item.BI;
            s += "\"";
        }
        if (plain(item.MODE)) {
            s += ",\"mode\":\"";
            s += (char)item.MODE;
            s += "\"";
        }
        s += item.hastext ? ",\"text\":true" : ",\"text\":false";
    }
    print_number(s, "snr_db", c->snr_db);
    print_number(s, "ebno_db", channel_ebno(c));
    s += "}";
    out("%s", s.c_str());
    messages++;
}

static void on_cassign(CChannelAssignmentItem &, void *) { calls++; }

static void on_bits(const short *bits, int n, void *user)
{
    Channel *c = (Channel *)user;
    std::vector<short> v(bits, bits + n);
    c->aerol->processDemodulatedSoftBits(v);
}

static void on_status(bool good, void *user) { ((Channel *)user)->locked = good; }

/** CRC-16/X.25 of [n] octets, as the signal units carry it (low octet first) */
static uint16_t crc_x25(const uint8_t *p, int n)
{
    uint16_t crc = 0xFFFF;
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0x8408 : crc >> 1;
    }
    return (uint16_t)~crc;
}

/** A frame's information field (12-octet signal units), from AeroL: its good units counted */
static void on_decoded(const uint8_t *data, int len, void *user)
{
    Channel *c = (Channel *)user;
    long long good = 0;
    for (int k = 0; k + 12 <= len; k += 12) {
        const uint8_t *su = data + k;
        bool zeros = true;
        for (int i = 0; i < 12; i++) zeros = zeros && su[i] == 0;
        if (!zeros && crc_x25(su, 10) == (uint16_t)(su[10] | su[11] << 8)) good++;
    }
    c->good_sus += good;
}

/*
 * AeroL (JAERO's decoder) can lose a channel for good: on the same recording, a start a little
 * to one side, or the channel placed again when the dongle's error is found, leaves the
 * demodulator locked on the carrier but AeroL with no good signal unit, for minutes, where a run
 * started otherwise decodes every frame. A channel with a signal in its band (3 dB over the noise)
 * but no good signal unit for restart_s() seconds, whose demodulator was locked for at least half
 * of that time, gets a new AeroL: P and Aero-H channels send signal units without a break, fill
 * units when there is nothing to say. A P-channel: 8 of its frames; an Aero-H channel, which sends
 * some 26 units a second but whose new AeroL takes 2 to 4 s to find them: 5 s. The lock keeps an
 * empty channel out: at a strong level a signal's sidebands raise its empty neighbour 5 kHz away
 * over 3 dB (a 1200 bps channel at 40 dB: 5.5 dB), but its demodulator never locks on them.
 */
static double restart_s(int bps) { return bps == 10500 ? 5.0 : 8.0 * 1200.0 / bps; }
static const double AEROH_AUDIO_HZ = 8000.0;  // where JAERO's demodulator puts an Aero-H channel's centre
/*
 * The level a channel goes into its demodulator at (RMS; JAERO's demodulators turn it into 16-bit
 * audio at a gain of 5). The OQPSK one wants more: at 0.04 its decoding came and went with the
 * channel's frequency on JAERO's Aero-H recording; from 0.06 to 0.16 it decoded every frame.
 */
static const double AGC_MSK = 0.04, AGC_AEROH = 0.1;

/** A new AeroL for a channel (its first, or one for a decoder that lost the signal) */
static void make_decoder(Channel *c)
{
    c->aerol = new AeroL();
    c->aerol->setSettings(c->bps, false);  // P and Aero-H channels: continuous, not bursts
    c->aerol->setACARSCallback(on_acars, c);
    c->aerol->setCChannelAssignmentCallback(on_cassign, c);
    c->aerol->setDecodedCallback(on_decoded, c);
}

static void restart_decoder(Channel *c)
{
    delete c->aerol;
    make_decoder(c);
    c->restarts++;
}

/** The demodulator and decoder of a channel at [fs] (one at JAERO's own settings for its rate) */
static void make_demod(Channel *c, double fs, double audio_hz)
{
    make_decoder(c);
    c->msk = NULL;
    c->oqpsk = NULL;
    if (c->bps == 10500) {
        OqpskDemodulator::Settings s;
        s.Fs = fs;
        s.fb = c->bps;
        s.freq_center = audio_hz > 0 ? audio_hz : AEROH_AUDIO_HZ;
        s.lockingbw = 10500.0;
        s.coarsefreqest_fft_power = 14;
        s.signalthreshold = 0.8;
        c->oqpsk = new OqpskDemodulator();
        c->oqpsk->setSettings(s);
        c->oqpsk->setSoftBitsCallback(on_bits, c);
        c->oqpsk->setSignalStatusCallback(on_status, c);
        c->oqpsk->setAFC(true);
    } else {
        MskDemodulator::Settings s;
        s.Fs = fs;
        s.fb = c->bps;
        s.freq_center = audio_hz > 0 ? audio_hz : 1000.0;
        s.lockingbw = c->bps <= 600 ? 900.0 : 1800.0;  // JAERO's
        s.coarsefreqest_fft_power = 13;
        s.symbolspercycle = c->bps <= 600 ? 8 : 16;
        s.signalthreshold = 0.5;
        c->msk = new MskDemodulator();
        c->msk->setSettings(s);
        c->msk->setSoftBitsCallback(on_bits, c);
        c->msk->setSignalStatusCallback(on_status, c);
        c->msk->setAFC(true);
    }
}

/* ------------------------------------------------------------------------- the options */

/**
 * The channels' work for each block of samples, shared among [n] threads (the caller's one of
 * them): run(job) returns once job(0) .. job(n - 1) have all returned. The demodulators and
 * decoders were all made (their tables too) before the threads start; each channel is only ever
 * worked on by one thread.
 */
class Pool
{
public:
    Pool(int n, std::function<void(int)> job) : job_(std::move(job))
    {
        for (int i = 1; i < n; i++) threads_.emplace_back([this, i] { work(i); });
    }
    ~Pool()
    {
        {
            std::lock_guard<std::mutex> hold(mu_);
            quit_ = true;
        }
        go_.notify_all();
        for (std::thread &t : threads_) t.join();
    }
    void run()
    {
        {
            std::lock_guard<std::mutex> hold(mu_);
            generation_++;
            pending_ = (int)threads_.size();
        }
        go_.notify_all();
        job_(0);
        std::unique_lock<std::mutex> hold(mu_);
        done_.wait(hold, [this] { return pending_ == 0; });
    }

private:
    void work(int id)
    {
        long long seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> hold(mu_);
                go_.wait(hold, [&] { return quit_ || generation_ != seen; });
                if (quit_) return;
                seen = generation_;
            }
            job_(id);
            std::lock_guard<std::mutex> hold(mu_);
            if (--pending_ == 0) done_.notify_one();
        }
    }
    std::function<void(int)> job_;
    std::vector<std::thread> threads_;
    std::mutex mu_;
    std::condition_variable go_, done_;
    long long generation_ = 0;
    int pending_ = 0;
    bool quit_ = false;
};

static void usage(FILE *f)
{
    fprintf(f,
            "kr-aero: Inmarsat Aero (classic L-band) P-channel and Aero-H decoder, from 8-bit I/Q on stdin.\n"
            "Prints identifiers only (AES ID, ground station, registration, label): never message text.\n"
            "\n"
            "  --rate HZ          the samples' rate: 48000 x 16, 32 or 64 (default 1536000)\n"
            "  --center HZ        the frequency the dongle is tuned to (default 1545600000)\n"
            "  --channels LIST    the channel plan, HZ:BPS,... (BPS 600, 1200 or 10500; HZ may end in M);\n"
            "                     default: Alphasat 25E's P-channels and Aero-H channels\n"
            "  --no-10500         leave the 10500 bps (Aero-H) channels out of the plan\n"
            "  --offset HZ        the dongle's known frequency error, added to every channel (default 0)\n"
            "  --search HZ        how far to look for the error itself, 0 to 50000 (default 3000; 0: off)\n"
            "  --stats S          a stats line every S seconds of samples, 0 for none (default 10)\n"
            "  --threads N        the channels' demodulators on N threads, 1 to 8 (default 4)\n"
            "  --audio R:BPS[:HZ] test mode: stdin is 16-bit mono audio at R Hz, one channel at HZ\n"
            "  --check            only say whether the options are good (exit 0, else 2)\n"
            "  --help             this\n");
}

static bool parse_int(const char *s, long long lo, long long hi, long long *v)
{
    if (!s || !*s) return false;
    char *end;
    errno = 0;
    long long x = strtoll(s, &end, 10);
    if (errno || *end || x < lo || x > hi) return false;
    *v = x;
    return true;
}

/** A frequency: Hz, or MHz with an M ("1545.114134M"); 0 if it is neither */
static long long parse_freq(const std::string &s)
{
    if (s.empty()) return 0;
    if (s.back() == 'M' || s.back() == 'm') {
        std::string num = s.substr(0, s.size() - 1);
        char *end;
        errno = 0;
        double v = strtod(num.c_str(), &end);
        if (errno || *end || num.empty() || !(v > 1.0 && v < 6000.0)) return 0;
        return llround(v * 1e6);
    }
    long long v;
    return parse_int(s.c_str(), 1000000LL, 6000000000LL, &v) ? v : 0;
}

/* ------------------------------------------------------------------------------ main */

int main(int argc, char **argv)
{
    long long rate = 1536000, center = 1545600000, offset = 0, search = 3000, stats_s = 10, threads = 4;
    bool check = false, no_h = false;
    std::vector<PlanEntry> plan;
    bool plan_given = false;
    long long audio_rate = 0, audio_bps = 0;
    double audio_hz = 0;

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        long long x;
        if (a == "--help" || a == "-h") {
            // under --check (the app's question before it starts kr-aero): every run would end at once
            if (check) config_error("%s only prints kr-aero's options and ends it", a.c_str());
            usage(stderr);
            return 0;
        } else if (a == "--check") {
            if (check) config_error("--check twice: every run would end at once");
            check = true;
        } else if (a == "--no-10500") {
            no_h = true;
        } else if (a == "--rate") {
            if (!parse_int(v, 1, 100000000, &x)) config_error("--rate takes a sample rate in Hz, such as 1536000");
            rate = x;
            i++;
        } else if (a == "--center") {
            if (!v || !(x = parse_freq(v))) config_error("--center takes a frequency in Hz, such as 1545600000");
            center = x;
            i++;
        } else if (a == "--offset") {
            if (!parse_int(v, -200000, 200000, &x)) config_error("--offset takes Hz, -200000 to 200000");
            offset = x;
            i++;
        } else if (a == "--search") {
            if (!parse_int(v, 0, 50000, &x)) config_error("--search takes Hz, 0 to 50000");
            search = x;
            i++;
        } else if (a == "--stats") {
            if (!parse_int(v, 0, 3600, &x)) config_error("--stats takes seconds, 0 to 3600");
            stats_s = x;
            i++;
        } else if (a == "--threads") {
            if (!parse_int(v, 1, 8, &x)) config_error("--threads takes 1 to 8");
            threads = x;
            i++;
        } else if (a == "--channels") {
            if (!v || !*v) config_error("--channels takes HZ:BPS,...");
            plan.clear();
            plan_given = true;
            std::string list = v;
            size_t p = 0;
            while (p <= list.size()) {
                size_t q = list.find(',', p);
                std::string item = list.substr(p, q == std::string::npos ? std::string::npos : q - p);
                size_t colon = item.find(':');
                long long f = parse_freq(item.substr(0, colon));
                long long bps = 0;
                if (!f || colon == std::string::npos || !parse_int(item.c_str() + colon + 1, 1, 100000, &bps)) {
                    config_error("--channels: '%.40s' is not HZ:BPS", item.c_str());
                }
                if (bps == 8400) config_error("--channels: 8400 bps channels are C-channel voice, which kr-aero never decodes");
                if (bps != 600 && bps != 1200 && bps != 10500) config_error("--channels: %lld bps; kr-aero takes 600, 1200 or 10500", bps);
                if ((int)plan.size() >= MAX_CHANNELS) config_error("--channels: more than %d channels", MAX_CHANNELS);
                plan.push_back({f, (int)bps});
                if (q == std::string::npos) break;
                p = q + 1;
            }
            i++;
        } else if (a == "--audio") {
            // R:BPS[:HZ]
            long long r = 0, b = 0;
            double hz = 0;
            char tail;
            int n = v ? sscanf(v, "%lld:%lld:%lf%c", &r, &b, &hz, &tail) : 0;
            if (n < 2 || n > 3 || r < 8000 || r > 192000 || (b != 600 && b != 1200 && b != 10500) || (n == 3 && !(hz > 0 && hz < r / 2.0))) {
                config_error("--audio takes RATE:BPS[:HZ], such as 48000:600:1500");
            }
            audio_rate = r;
            audio_bps = b;
            audio_hz = n == 3 ? hz : 0;
            i++;
        } else {
            config_error("unknown option %.40s (kr-aero --help)", a.c_str());
        }
    }

    if (!plan_given) {
        for (const PlanEntry &e : PLAN_25E) plan.push_back(e);
    }
    if (no_h) {
        std::vector<PlanEntry> p;
        for (const PlanEntry &e : plan) if (e.bps != 10500) p.push_back(e);
        plan = p;
    }

    if (audio_rate) {
        // the tests' mode: one channel, as audio
        if (check) return 0;
        Channel c = Channel();
        c.index = 0;
        c.freq = 0;
        c.bps = (int)audio_bps;
        c.snr_db = NAN;
        make_demod(&c, (double)audio_rate, audio_hz);
        out("{\"kr\":\"start\",\"audio_rate\":%lld,\"bps\":%d,\"channels\":1}", audio_rate, c.bps);
        std::vector<int16_t> buf(4096);
        size_t n;
        while ((n = fread(buf.data(), 2, buf.size(), stdin)) > 0) {
            if (c.msk) c.msk->feedAudio(buf.data(), (int)n, (int)audio_rate);
            else c.oqpsk->feedAudio(buf.data(), (int)n, (int)audio_rate);
        }
        out("{\"kr\":\"stats\",\"seconds\":0,\"locked\":%d,\"lit\":0,\"channels\":1,\"messages\":%lld,\"calls\":%lld,\"restarts\":0}", c.locked ? 1 : 0, messages.load(), calls.load());
        return 0;
    }

    // the filter bank's sizes: n-point FFTs, half overlapping, of 93.75 Hz bins at any of the rates
    int k = 0;
    while (k <= 6 && (48000LL << k) != rate) k++;
    if (k < 4 || k > 6) config_error("--rate %lld: kr-aero takes 768000, 1536000 or 3072000 samples a second", rate);
    const int n = 512 << k;  // 16384 at 1.536 MS/s
    const int hop = n / 2;
    const double bin_hz = (double)rate / n;
    if (plan.empty()) config_error("no channels left in the plan");
    // every channel, and its filter's skirts, inside the dongle's band wherever the search takes it
    const double usable = 0.45 * rate;
    for (const PlanEntry &e : plan) {
        double off = std::fabs((double)(e.freq - center));
        double half = e.bps == 10500 ? 12000.0 : e.bps == 1200 ? 6000.0 : 3000.0;
        if (off + std::llabs(offset) + search + half > usable) {
            config_error("the %.6f MHz channel is outside what the dongle on %.6f MHz at %lld S/s receives (with --offset and --search)",
                         e.freq / 1e6, center / 1e6, rate);
        }
    }
    if (check) return 0;

    // the channels
    std::vector<Channel *> chans;
    for (size_t i = 0; i < plan.size(); i++) {
        Channel *c = new Channel();
        c->index = (int)i;
        c->freq = plan[i].freq;
        c->bps = plan[i].bps;
        double fs = c->bps == 10500 ? 48000.0 : c->bps == 1200 ? 24000.0 : 12000.0;
        c->decim = (int)(rate / (long long)fs);
        c->m = n / c->decim;
        c->fs = fs;
        // flat to +-pass, a raised cosine down to 0 at +-stop: a neighbour P-channel is 5 kHz off
        double pass = c->bps == 10500 ? 7000.0 : c->bps == 1200 ? 2200.0 : 1600.0;
        double stop = c->bps == 10500 ? 10000.0 : c->bps == 1200 ? 3600.0 : 3000.0;
        c->shape.resize(c->m);
        for (int j = 0; j < c->m; j++) {
            int d = j < c->m / 2 ? j : j - c->m;  // the bin's offset from the channel's centre
            double f = std::fabs(d * bin_hz);
            c->shape[j] = f <= pass ? 1.0 : f >= stop ? 0.0 : 0.5 * (1.0 + std::cos(M_PI * (f - pass) / (stop - pass)));
        }
        int m = c->m;
        c->ifft.init(m);
        assert(m == c->m);
        c->spec.resize(c->m);
        c->iq.resize(c->m);  // m/2 samples, interleaved
        c->gain = 0;
        c->locked = false;
        c->good_sus = 0;
        c->good_seen = 0;
        c->quiet_since = 0;
        c->quiet_looks = 0;
        c->quiet_locked = 0;
        c->restarts = 0;
        c->band_power = 0;
        c->snr_db = NAN;
        c->heard = false;
        c->nco_phase = 0;
        make_demod(c, fs, 0);
        chans.push_back(c);
    }

    // where each channel is in the FFT, with the dongle's error [off] Hz
    auto place = [&](double off) {
        for (Channel *c : chans) {
            double f = (double)(c->freq - center) + off;
            long long b = llround(f / bin_hz);
            c->residual = f - b * bin_hz;
            c->bin = (int)(((b % n) + n) % n);
        }
    };
    double current_offset = (double)offset;
    place(current_offset);
    out("{\"kr\":\"start\",\"center_hz\":%lld,\"rate\":%lld,\"channels\":%d,\"search_hz\":%lld}", center, rate, (int)chans.size(), search);

    JFFT fft;
    int nn = n;
    fft.init(nn);
    assert(nn == n);
    std::vector<cpx> block(n, cpx(0, 0)), work(n);
    std::vector<double> avg(n, 0.0);  // the averaged power spectrum, for the search and the levels
    std::vector<double> cum(n + 1, 0.0);  // its running sum
    std::vector<double> power(chans.size());  // each channel's power at an offset the search tries
    std::vector<char> near_top(chans.size());  // and whether it is within 25 dB of the strongest
    int avg_blocks = 0;
    // the search: every 2 s of samples, over that time's spectrum
    const int search_every = (int)std::ceil(2.0 * rate / hop);
    double pending = NAN;  // an offset seen once, which a second look must confirm before it moves the channels
    bool found = search == 0;  // until the first one, the first estimate is taken at once
    std::vector<uint8_t> raw((size_t)hop * 2);
    long long blocks = 0;
    const long long watch_blocks = (long long)std::ceil(0.5 * rate / hop);
    const long long stats_blocks = stats_s > 0 ? (long long)std::ceil((double)stats_s * rate / hop) : 0;
    auto stats = [&]() {
        int locked = 0, lit = 0, restarts = 0;
        for (const Channel *c : chans) {
            if (c->locked) locked++;
            if (c->heard) lit++;
            restarts += c->restarts;
        }
        out("{\"kr\":\"stats\",\"seconds\":%.0f,\"locked\":%d,\"lit\":%d,\"channels\":%d,\"messages\":%lld,\"calls\":%lld,\"restarts\":%d}",
            (double)blocks * hop / rate, locked, lit, (int)chans.size(), messages.load(), calls.load(), restarts);
    };

    // a channel's part of the block in [work]: its bins, back to samples, into its demodulator
    auto channel = [&](Channel *c) {
        const int m = c->m;
        // the bins around the channel, shaped, its centre at bin 0
        for (int j = 0; j < m; j++) {
            int d = j < m / 2 ? j : j - m;
            c->spec[j] = work[((c->bin + d) % n + n) % n] * c->shape[j];
        }
        c->ifft.fft(c->spec.data(), m, JFFT::INVERSE);
        // the block's last half is the new samples; the bin's shift turns each block by
        // e^(j pi bin) (the hop is half the FFT), which an odd bin's sign undoes
        double sign = ((c->bin & 1) && (blocks & 1)) ? -1.0 : 1.0;
        double scale = sign / n;
        double step = -2.0 * M_PI * c->residual / c->fs;
        double power = 0;
        for (int j = 0; j < m / 2; j++) {
            cpx v = c->spec[m / 2 + j] * scale * cpx(std::cos(c->nco_phase), std::sin(c->nco_phase));
            c->nco_phase += step;
            c->iq[2 * j] = v.real();
            c->iq[2 * j + 1] = v.imag();
            power += std::norm(v);
        }
        c->nco_phase = std::fmod(c->nco_phase, 2.0 * M_PI);
        // a slow AGC: the demodulator's audio is 16-bit at JAERO's gain of 5, so a P-channel
        // goes in at an RMS of 0.04, which leaves room for its peaks (5 sigma) before it clips
        // (an Aero-H channel at 0.1: AGC_AEROH)
        double rms = std::sqrt(power / (m / 2) + 1e-30);
        double want = (c->oqpsk ? AGC_AEROH : AGC_MSK) / rms;
        c->gain = c->gain == 0 ? want : c->gain + 0.1 * (want - c->gain);
        for (int j = 0; j < m; j++) c->iq[j] *= c->gain;
        if (c->msk) c->msk->feedIQ(c->iq.data(), m / 2);
        else c->oqpsk->feedIQ(c->iq.data(), m / 2);
    };
    // the channels shared among the threads by their work (an Aero-H channel's is about five
    // times a P-channel's), the most first
    const int nthreads = (int)std::min<long long>(threads, (long long)chans.size());
    std::vector<std::vector<Channel *>> share(nthreads);
    {
        std::vector<Channel *> order = chans;
        std::stable_sort(order.begin(), order.end(), [](const Channel *a, const Channel *b) { return a->bps > b->bps; });
        std::vector<double> load(nthreads, 0.0);
        for (Channel *c : order) {
            int t = (int)(std::min_element(load.begin(), load.end()) - load.begin());
            share[t].push_back(c);
            load[t] += c->bps == 10500 ? 5.0 : 1.0;
        }
    }
    Pool pool(nthreads, [&](int t) {
        for (Channel *c : share[t]) channel(c);
    });

    for (;;) {
        // the next half block: a short read (a pipe) is read on until the half is whole
        size_t got = 0;
        while (got < raw.size()) {
            size_t r = fread(raw.data() + got, 1, raw.size() - got, stdin);
            if (r == 0) break;
            got += r;
        }
        if (got < raw.size()) break;  // the end of the input
        // the last half and this one: overlap-save, 50 %
        for (int i = 0; i < hop; i++) block[i] = block[i + hop];
        for (int i = 0; i < hop; i++) block[hop + i] = cpx((raw[2 * i] - 127.5) / 128.0, (raw[2 * i + 1] - 127.5) / 128.0);
        work = block;
        fft.fft(work.data(), n);
        blocks++;
        for (int i = 0; i < n; i++) avg[i] += std::norm(work[i]);
        avg_blocks++;

        pool.run();

        if (avg_blocks >= search_every) {
            // the noise: the median bin of the band the dongle passes (its middle 80 %)
            std::vector<double> mid;
            for (int i = 0; i < n; i++) {
                int d = i < n / 2 ? i : i - n;
                if (std::abs(d) < (int)(0.4 * n)) mid.push_back(avg[i]);
            }
            std::nth_element(mid.begin(), mid.begin() + mid.size() / 2, mid.end());
            double noise = mid[mid.size() / 2] + 1e-30;
            // the spectrum's running sum, for the power of any run of bins at once
            cum[0] = 0;
            for (int i = 0; i < n; i++) cum[i + 1] = cum[i] + avg[i];
            // a channel's half-width in bins: 0.6 of its bit rate (most of an MSK signal; the
            // OQPSK one is wider)
            auto half = [&](const Channel *c) { return (int)std::ceil((c->bps == 10500 ? 0.5 * c->bps : 0.6 * c->bps) / bin_hz); };
            // a channel's power: its bins, less the noise in them, at an offset of [b] bins
            auto band = [&](const Channel *c, long long b) -> double {
                int w = half(c);
                long long lo = (((llround((double)(c->freq - center) / bin_hz) + b - w) % n) + n) % n;
                int len = 2 * w + 1;
                double s = lo + len <= n ? cum[lo + len] - cum[lo] : (cum[n] - cum[lo]) + cum[lo + len - n];
                return s - noise * len;
            };
            // the power of each channel at an offset of [b] bins, into [p], and the most of any
            // per bin
            auto powers = [&](long long b, std::vector<double> &p) {
                double most = 0;
                for (size_t i = 0; i < chans.size(); i++) {
                    p[i] = band(chans[i], b);
                    most = std::max(most, p[i] / (2 * half(chans[i]) + 1));
                }
                return most;
            };
            /*
             * How many channels the powers [p] light: twice the noise in their bins (3 dB), and
             * within 25 dB (per bin) of [top], the strongest signal anywhere in the search
             * (near_top: which are within the 25 dB). A strong signal lights more than its
             * own channel: at 40 dB its sidebands (and the spurious products of several in an
             * 8-bit stream) reach 3 dB over the noise in plan channels about 5 kHz away, some
             * 34 dB under it. Counted, they made a wide search take an offset one channel spacing
             * off, where the signals lit as many channels as at the right one, and their
             * sidebands more.
             */
            auto lit_of = [&](const std::vector<double> &p, double top) {
                int l = 0;
                for (size_t i = 0; i < chans.size(); i++) {
                    double per_bin = p[i] / (2 * half(chans[i]) + 1);
                    near_top[i] = per_bin > 0.00316 * top;
                    if (near_top[i] && per_bin > 1.0 * noise) l++;
                }
                return l;
            };
            long long now_b = llround(current_offset / bin_hz);
            double top = powers(now_b, power);
            if (search > 0) {
                long long reach = (long long)std::ceil(search / bin_hz);
                long long base = llround(offset / bin_hz);
                for (long long b = base - reach; b <= base + reach; b++) top = std::max(top, powers(b, power));
                long long best = 0;
                double best_score = -1;
                int best_lit = 0;
                for (long long b = base - reach; b <= base + reach; b++) {
                    powers(b, power);
                    int l = lit_of(power, top);
                    double score = 0;
                    for (double s : power)
                        if (s > 0) score += s;
                    // more channels lit wins; then more power (by over 0.01 %); then the nearer to
                    // the given offset
                    bool tie = l == best_lit && std::fabs(score - best_score) <= 1e-4 * std::fabs(best_score);
                    if (l > best_lit || (l == best_lit && !tie && score > best_score) ||
                        (tie && std::llabs(b - base) < std::llabs(best - base))) {
                        best = b;
                        best_score = score;
                        best_lit = l;
                    }
                }
                // one channel alone could be its neighbour, 5 kHz off, when the search reaches that far
                bool sure = best_lit >= 2 || (best_lit == 1 && search < 3500);
                if (sure) {
                    double off = best * bin_hz;
                    if (!found) {
                        found = true;
                        current_offset = off;
                        place(current_offset);
                        out("{\"kr\":\"offset\",\"offset_hz\":%.0f,\"lit\":%d}", current_offset, best_lit);
                    } else if (std::fabs(off - current_offset) > 1.5 * bin_hz) {
                        // a move: only once it is seen twice in a row, as the channels' own AFC
                        // follows a slow drift and a single estimate may be a burst's
                        if (std::isfinite(pending) && std::fabs(off - pending) <= 1.5 * bin_hz) {
                            current_offset = off;
                            place(current_offset);
                            out("{\"kr\":\"offset\",\"offset_hz\":%.0f,\"lit\":%d}", current_offset, best_lit);
                            pending = NAN;
                        } else {
                            pending = off;
                        }
                    } else {
                        pending = NAN;
                    }
                }
            }
            // the levels: each channel's power over the noise in a bandwidth of its bit rate
            now_b = llround(current_offset / bin_hz);
            powers(now_b, power);
            lit_of(power, top);
            for (size_t i = 0; i < chans.size(); i++) {
                Channel *c = chans[i];
                double s = power[i];
                c->band_power = s;
                c->snr_db = s > 0 ? 10.0 * std::log10(s / (noise * (c->bps / bin_hz))) : NAN;
                c->heard = c->snr_db > 0 && near_top[i];
            }
            std::fill(avg.begin(), avg.end(), 0.0);
            avg_blocks = 0;
        }

        // a channel with a signal, locked, but no good signal unit for a while: a new decoder
        // (looked at every half second)
        if (blocks % watch_blocks == 0) {
            for (Channel *c : chans) {
                long long good = c->good_sus.load();
                bool decoding = good != c->good_seen;
                c->good_seen = good;
                if (decoding || !(c->snr_db > 3.0)) {
                    c->quiet_since = blocks;
                    c->quiet_looks = c->quiet_locked = 0;
                    continue;
                }
                c->quiet_looks++;
                if (c->locked) c->quiet_locked++;
                if (blocks - c->quiet_since >= (long long)std::ceil(restart_s(c->bps) * rate / hop)) {
                    // a demodulator that held the signal: its decoder lost it. One that did not: no
                    // signal of its own (a neighbour's sidebands), or one too weak to decode
                    if (2 * c->quiet_locked >= c->quiet_looks) restart_decoder(c);
                    c->quiet_since = blocks;
                    c->quiet_looks = c->quiet_locked = 0;
                }
            }
        }

        if (stats_blocks && blocks % stats_blocks == 0) stats();
    }
    // the end of the input (a recording): the counts as they end, unless just printed
    if (stats_blocks && blocks % stats_blocks != 0) stats();
    return 0;
}
