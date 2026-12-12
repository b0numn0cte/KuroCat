#pragma once
// Aggregate input statistics for KuroCat: counters only.
// Which keys were pressed, what was typed and which application was in front
// are never recorded anywhere.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <string>
#include <vector>

namespace kuro_stats {

constexpr int kSecondRing = 60;   // one slot per second: the sliding minute
constexpr int kMinuteRing = 1440;  // one slot per minute: the rolling day
constexpr int kHourSlots = 60;     // slots of the minute ring that make up "the last hour"
constexpr int kFileVersion = 1;

struct Counters {
    uint64_t keys = 0;          // every key press, modifiers included
    uint64_t chars = 0;         // presses of keys that produce a character
    uint64_t clicksL = 0;       // primary mouse button
    uint64_t clicksR = 0;       // secondary mouse button
    uint64_t clicksM = 0;       // middle and side buttons
    uint64_t wheel = 0;         // scroll notches
    uint64_t travelPx = 0;      // cursor travel, in pixels
    uint32_t activeSeconds = 0; // seconds with at least one key, click or scroll
    uint32_t peakCpm = 0;       // most chars inside one sliding 60-second window

    uint64_t clicks() const { return clicksL + clicksR + clicksM; }
    bool empty() const {
        return !(keys | chars | clicksL | clicksR | clicksM | wheel | travelPx | activeSeconds | peakCpm);
    }

    /// Adds a shorter span. The peak is the larger of the two, everything else is summed.
    void accumulate(const Counters& o) {
        keys += o.keys;
        chars += o.chars;
        clicksL += o.clicksL;
        clicksR += o.clicksR;
        clicksM += o.clicksM;
        wheel += o.wheel;
        travelPx += o.travelPx;
        activeSeconds += o.activeSeconds;
        peakCpm = std::max(peakCpm, o.peakCpm);
    }

    bool operator==(const Counters& o) const {
        return keys == o.keys && chars == o.chars && clicksL == o.clicksL && clicksR == o.clicksR &&
               clicksM == o.clicksM && wheel == o.wheel && travelPx == o.travelPx &&
               activeSeconds == o.activeSeconds && peakCpm == o.peakCpm;
    }
    bool operator!=(const Counters& o) const { return !(*this == o); }
};

enum class Period { Minute, Hour, Today, Week, Month, Year, AllTime };
constexpr int kPeriodCount = 7;

/// Day as days since 1970-01-01 -> civil date (Howard Hinnant's algorithm).
inline void civilFromDays(int64_t z, int& y, int& m, int& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);              // [0, 146096]
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; // [0, 399]
    const int64_t yy = static_cast<int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);               // [0, 365]
    const unsigned mp = (5 * doy + 2) / 153;                                    // [0, 11]
    d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);                          // [1, 31]
    m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);                             // [1, 12]
    y = static_cast<int>(yy + (m <= 2));
}

/// Civil date -> days since 1970-01-01.
inline int64_t daysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);                   // [0, 399]
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(d) - 1; // [0, 365]
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;                  // [0, 146096]
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

/// The local calendar day (days since 1970-01-01) that contains this moment.
inline int localDay(double now) {
    const std::time_t t = static_cast<std::time_t>(std::floor(now));
    std::tm tmv = {};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    return static_cast<int>(daysFromCivil(tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday));
}

namespace detail {

struct Slot {
    int64_t stamp = 0; // the second (or minute) this slot describes; 0 = unused
    Counters c;
};

template <int N>
inline int indexOf(int64_t stamp) {
    const int64_t m = stamp % N;
    return static_cast<int>(m < 0 ? m + N : m);
}

inline bool writeCounters(std::string& out, const Counters& c) {
    char buf[256];
    const int n = std::snprintf(buf, sizeof buf,
                                "{\"keys\":%llu,\"chars\":%llu,\"clicksL\":%llu,\"clicksR\":%llu,\"clicksM\":%llu,"
                                "\"wheel\":%llu,\"travelPx\":%llu,\"activeSeconds\":%lu,\"peakCpm\":%lu}",
                                static_cast<unsigned long long>(c.keys), static_cast<unsigned long long>(c.chars),
                                static_cast<unsigned long long>(c.clicksL), static_cast<unsigned long long>(c.clicksR),
                                static_cast<unsigned long long>(c.clicksM), static_cast<unsigned long long>(c.wheel),
                                static_cast<unsigned long long>(c.travelPx), static_cast<unsigned long>(c.activeSeconds),
                                static_cast<unsigned long>(c.peakCpm));
    if (n < 0) return false;
    out += buf;
    return true;
}

/// Reads exactly the JSON this file writes, and refuses anything else.
class Reader {
public:
    explicit Reader(const std::string& s) : s_(s) {}

    bool atEnd() { ws(); return p_ == s_.size(); }
    bool take(char c) {
        ws();
        if (p_ < s_.size() && s_[p_] == c) { ++p_; return true; }
        return false;
    }
    bool str(std::string& out) {
        ws();
        if (p_ >= s_.size() || s_[p_] != '"') return false;
        ++p_;
        out.clear();
        while (p_ < s_.size() && s_[p_] != '"') {
            if (s_[p_] == '\\') return false; // this file never needs escapes
            out += s_[p_++];
        }
        if (p_ >= s_.size()) return false;
        ++p_;
        return true;
    }
    bool num(double& out) {
        ws();
        const char* begin = s_.c_str() + p_;
        char* end = nullptr;
        out = std::strtod(begin, &end);
        if (end == begin) return false;
        p_ += static_cast<size_t>(end - begin);
        return true;
    }
    /// Nine numbers in the order of writeCounters().
    bool counters(Counters& c) {
        double v[9] = {};
        if (!take('[')) return false;
        for (int i = 0; i < 9; ++i) {
            if (i && !take(',')) return false;
            if (!num(v[i]) || v[i] < 0 || v[i] > 1.0e15) return false;
        }
        if (!take(']')) return false;
        c.keys = static_cast<uint64_t>(v[0]);
        c.chars = static_cast<uint64_t>(v[1]);
        c.clicksL = static_cast<uint64_t>(v[2]);
        c.clicksR = static_cast<uint64_t>(v[3]);
        c.clicksM = static_cast<uint64_t>(v[4]);
        c.wheel = static_cast<uint64_t>(v[5]);
        c.travelPx = static_cast<uint64_t>(v[6]);
        c.activeSeconds = static_cast<uint32_t>(std::min<uint64_t>(static_cast<uint64_t>(v[7]), 0xFFFFFFFFu));
        c.peakCpm = static_cast<uint32_t>(std::min<uint64_t>(static_cast<uint64_t>(v[8]), 0xFFFFFFFFu));
        return true;
    }
    bool skipValue() {
        ws();
        if (p_ >= s_.size()) return false;
        const char c = s_[p_];
        if (c == '"') { std::string t; return str(t); }
        if (c == '{' || c == '[') {
            const char close = c == '{' ? '}' : ']';
            ++p_;
            if (take(close)) return true;
            while (true) {
                if (c == '{') { std::string k; if (!str(k) || !take(':')) return false; }
                if (!skipValue()) return false;
                if (take(close)) return true;
                if (!take(',')) return false;
            }
        }
        for (const char* word : {"true", "false", "null"}) {
            const size_t n = std::char_traits<char>::length(word);
            if (s_.compare(p_, n, word) == 0) { p_ += n; return true; }
        }
        double d;
        return num(d);
    }

private:
    void ws() { while (p_ < s_.size() && static_cast<unsigned char>(s_[p_]) <= ' ') ++p_; }
    const std::string& s_;
    size_t p_ = 0;
};

/// One counters object with named keys; keys from a newer file are ignored.
inline bool readCountersObject(Reader& r, Counters& c) {
    if (!r.take('{')) return false;
    double v = 0;
    while (true) {
        if (r.take('}')) return true;
        std::string key;
        if (!r.str(key) || !r.take(':')) return false;
        const bool known = key == "keys" || key == "chars" || key == "clicksL" || key == "clicksR" ||
                           key == "clicksM" || key == "wheel" || key == "travelPx" || key == "activeSeconds" ||
                           key == "peakCpm";
        if (!known) { if (!r.skipValue()) return false; }
        else {
            if (!r.num(v) || v < 0 || v > 1.0e15) return false;
            const auto n = static_cast<uint64_t>(v);
            if (key == "keys") c.keys = n;
            else if (key == "chars") c.chars = n;
            else if (key == "clicksL") c.clicksL = n;
            else if (key == "clicksR") c.clicksR = n;
            else if (key == "clicksM") c.clicksM = n;
            else if (key == "wheel") c.wheel = n;
            else if (key == "travelPx") c.travelPx = n;
            else if (key == "activeSeconds") c.activeSeconds = static_cast<uint32_t>(std::min<uint64_t>(n, 0xFFFFFFFFu));
            else c.peakCpm = static_cast<uint32_t>(std::min<uint64_t>(n, 0xFFFFFFFFu));
        }
        if (r.take(',')) continue;
        return r.take('}');
    }
}

} // namespace detail

/// Counts input events and keeps them by second, by minute and by calendar day.
/// Not thread-safe: every method must be called from one thread.
class Tracker {
public:
    /// Brings the sliding windows up to date. now = seconds since the Unix epoch.
    void tick(double now) {
        const int64_t sec = static_cast<int64_t>(std::floor(now));
        const int64_t min = floordiv(sec, 60);
        if (!ticked_) {
            advanceSecond(sec);
            minutes_[detail::indexOf<kMinuteRing>(min)] = detail::Slot{min, Counters{}};
            lastSec_ = sec;
            lastMin_ = min;
            ticked_ = true;
            return;
        }
        if (sec > lastSec_) {
            if (sec - lastSec_ >= kSecondRing) {
                seconds_ = {};
                windowChars_ = 0;
                advanceSecond(sec);
            } else {
                for (int64_t s = lastSec_ + 1; s <= sec; ++s) advanceSecond(s);
            }
        }
        if (min > lastMin_) {
            if (min - lastMin_ >= kMinuteRing) minutes_ = {};
            else for (int64_t m = lastMin_ + 1; m < min; ++m)
                minutes_[detail::indexOf<kMinuteRing>(m)] = detail::Slot{m, Counters{}};
            minutes_[detail::indexOf<kMinuteRing>(min)] = detail::Slot{min, Counters{}};
        }
        // The windows only ever move forward: an event with an older timestamp (a queued report)
        // is still counted, in the slots that are current now.
        if (sec > lastSec_) lastSec_ = sec;
        if (min > lastMin_) lastMin_ = min;
    }

    /// Records one key press. makesChar: the key inserts a character (letter, digit, space...).
    void addKey(bool makesChar, double now) {
        if (!begin(now)) return;
        detail::Slot& sec = seconds_[detail::indexOf<kSecondRing>(lastSec_)];
        detail::Slot& min = minutes_[detail::indexOf<kMinuteRing>(lastMin_)];
        Counters& day = days_[curDay_];
        sec.c.keys++;
        min.c.keys++;
        day.keys++;
        if (makesChar) {
            sec.c.chars++;
            min.c.chars++;
            day.chars++;
            windowChars_++;
            min.c.peakCpm = std::max(min.c.peakCpm, static_cast<uint32_t>(windowChars_));
            day.peakCpm = std::max(day.peakCpm, static_cast<uint32_t>(windowChars_));
        }
        markActive(sec, min, day);
    }

    /// button: 0 = primary, 1 = secondary, anything else = middle or side.
    void addClick(int button, double now) {
        if (!begin(now)) return;
        detail::Slot& sec = seconds_[detail::indexOf<kSecondRing>(lastSec_)];
        detail::Slot& min = minutes_[detail::indexOf<kMinuteRing>(lastMin_)];
        Counters& day = days_[curDay_];
        uint64_t Counters::*field = button == 0 ? &Counters::clicksL : button == 1 ? &Counters::clicksR : &Counters::clicksM;
        ++(sec.c.*field);
        ++(min.c.*field);
        ++(day.*field);
        markActive(sec, min, day);
    }

    void addWheel(int notches, double now) {
        if (notches <= 0 || !begin(now)) return;
        detail::Slot& sec = seconds_[detail::indexOf<kSecondRing>(lastSec_)];
        detail::Slot& min = minutes_[detail::indexOf<kMinuteRing>(lastMin_)];
        const auto n = static_cast<uint64_t>(notches);
        sec.c.wheel += n;
        min.c.wheel += n;
        days_[curDay_].wheel += n;
        markActive(sec, min, days_[curDay_]);
    }

    /// Cursor travel in pixels. Moving the pointer does not count as activity by itself.
    void addTravel(double px, double now) {
        if (!(px > 0.0)) return;
        travelCarry_ += px;
        const auto whole = static_cast<uint64_t>(travelCarry_);
        if (!whole || !begin(now)) return;
        travelCarry_ -= static_cast<double>(whole);
        seconds_[detail::indexOf<kSecondRing>(lastSec_)].c.travelPx += whole;
        minutes_[detail::indexOf<kMinuteRing>(lastMin_)].c.travelPx += whole;
        days_[curDay_].travelPx += whole;
    }

    /// Counters of the period that ends now. Brings the sliding windows up to date.
    Counters range(Period p, double now) {
        tick(now);
        refreshDay(now);
        Counters out;
        switch (p) {
            case Period::Minute:
                for (const detail::Slot& s : seconds_)
                    if (s.stamp > lastSec_ - kSecondRing && s.stamp <= lastSec_) out.accumulate(s.c);
                out.peakCpm = std::max(out.peakCpm, static_cast<uint32_t>(windowChars_));
                break;
            case Period::Hour:
                for (const detail::Slot& m : minutes_)
                    if (m.stamp > lastMin_ - kHourSlots && m.stamp <= lastMin_) out.accumulate(m.c);
                break;
            case Period::Today:
                addDay(out, curDay_);
                break;
            case Period::Week:
                for (int d = curDay_ - 6; d <= curDay_; ++d) addDay(out, d);
                break;
            case Period::Month:
            case Period::Year: {
                int y = 0, m = 0, day = 0;
                civilFromDays(curDay_, y, m, day);
                for (const auto& kv : days_) {
                    int dy = 0, dm = 0, dd = 0;
                    civilFromDays(kv.first, dy, dm, dd);
                    if (dy == y && (p == Period::Year || dm == m)) out.accumulate(kv.second);
                }
                break;
            }
            case Period::AllTime:
                for (const auto& kv : days_) out.accumulate(kv.second);
                break;
        }
        return out;
    }

    /// Chars typed on each of the last `count` days, oldest first (the last item is today).
    std::vector<uint64_t> charsOfLastDays(int count, double now) {
        tick(now);
        refreshDay(now);
        std::vector<uint64_t> out(static_cast<size_t>(count < 1 ? 1 : count), 0);
        const int n = static_cast<int>(out.size());
        for (int i = 0; i < n; ++i) {
            const auto it = days_.find(curDay_ - (n - 1 - i));
            if (it != days_.end()) out[static_cast<size_t>(i)] = it->second.chars;
        }
        return out;
    }

    /// Erases everything, including the rolling windows.
    void clear() {
        seconds_ = {};
        minutes_ = {};
        days_.clear();
        windowChars_ = 0;
        travelCarry_ = 0.0;
        ticked_ = false;
        lastSec_ = lastMin_ = 0;
        lastActiveSec_ = -1;
        curDay_ = 0;
        curDaySec_ = INT64_MIN;
        dirty_ = false;
    }

    /// True when something was counted since the last load or save.
    bool dirty() const { return dirty_; }
    void setClean() { dirty_ = false; }
    size_t dayCount() const { return days_.size(); }

    std::string toJson() const {
        std::string out = "{\"version\":1,\"days\":{";
        bool first = true;
        for (const auto& kv : days_) {
            int y = 0, m = 0, d = 0;
            civilFromDays(kv.first, y, m, d);
            char key[32];
            std::snprintf(key, sizeof key, "\"%04d-%02d-%02d\":", y, m, d);
            if (!first) out += ',';
            first = false;
            out += key;
            detail::writeCounters(out, kv.second);
        }
        out += "},\"minutes\":{";
        first = true;
        for (const detail::Slot& s : minutes_) {
            if (!s.stamp || s.c.empty()) continue;
            if (!first) out += ',';
            first = false;
            char line[160];
            std::snprintf(line, sizeof line, "\"%lld\":[%llu,%llu,%llu,%llu,%llu,%llu,%llu,%lu,%lu]",
                          static_cast<long long>(s.stamp),
                          static_cast<unsigned long long>(s.c.keys), static_cast<unsigned long long>(s.c.chars),
                          static_cast<unsigned long long>(s.c.clicksL), static_cast<unsigned long long>(s.c.clicksR),
                          static_cast<unsigned long long>(s.c.clicksM), static_cast<unsigned long long>(s.c.wheel),
                          static_cast<unsigned long long>(s.c.travelPx), static_cast<unsigned long>(s.c.activeSeconds),
                          static_cast<unsigned long>(s.c.peakCpm));
            out += line;
        }
        out += "}}\n";
        return out;
    }

    /// Replaces the counters with those of a file written by toJson().
    /// Returns false, leaving this tracker unchanged, if the text is not such a file.
    bool load(const std::string& text) {
        detail::Reader r(text);
        std::map<int, Counters> newDays;
        std::array<detail::Slot, kMinuteRing> newMinutes{};
        int64_t newestMinute = 0;
        int64_t newestSecond = 0;
        bool haveVersion = false;
        if (!r.take('{')) return false;
        while (true) {
            if (r.take('}')) break;
            std::string key;
            if (!r.str(key) || !r.take(':')) return false;
            if (key == "version") {
                double v = 0;
                if (!r.num(v) || v != kFileVersion) return false;
                haveVersion = true;
            } else if (key == "days") {
                if (!r.take('{')) return false;
                while (true) {
                    if (r.take('}')) break;
                    std::string date;
                    Counters c;
                    if (!r.str(date) || !r.take(':') || !detail::readCountersObject(r, c)) return false;
                    int y = 0, m = 0, d = 0;
                    if (std::sscanf(date.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return false;
                    newDays[static_cast<int>(daysFromCivil(y, m, d))] = c;
                    if (r.take(',')) continue;
                    if (!r.take('}')) return false;
                    break;
                }
            } else if (key == "minutes") {
                if (!r.take('{')) return false;
                while (true) {
                    if (r.take('}')) break;
                    std::string stamp;
                    Counters c;
                    if (!r.str(stamp) || !r.take(':') || !r.counters(c)) return false;
                    const int64_t m = std::strtoll(stamp.c_str(), nullptr, 10);
                    if (m <= 0) return false;
                    newMinutes[detail::indexOf<kMinuteRing>(m)] = detail::Slot{m, c};
                    newestMinute = std::max(newestMinute, m);
                    newestSecond = std::max(newestSecond, m * 60 + 59);
                    if (r.take(',')) continue;
                    if (!r.take('}')) return false;
                    break;
                }
            } else if (!r.skipValue()) {
                return false;
            }
            if (r.take(',')) continue;
            if (!r.take('}')) return false;
            break;
        }
        if (!haveVersion || !r.atEnd()) return false;

        clear();
        days_ = std::move(newDays);
        minutes_ = std::move(newMinutes);
        if (newestMinute) {
            // The first tick() then retires everything older than the rolling day, exactly as if
            // the program had been running the whole time.
            ticked_ = true;
            lastMin_ = newestMinute;
            lastSec_ = newestSecond;
        }
        return true;
    }

private:
    static int64_t floordiv(int64_t a, int64_t b) {
        int64_t q = a / b;
        if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
        return q;
    }

    void advanceSecond(int64_t s) {
        detail::Slot& slot = seconds_[detail::indexOf<kSecondRing>(s)];
        if (slot.c.chars) windowChars_ -= std::min(windowChars_, slot.c.chars);
        slot = detail::Slot{s, Counters{}};
    }

    bool begin(double now) {
        tick(now);
        refreshDay(now);
        dirty_ = true;
        return true;
    }

    void refreshDay(double now) {
        if (lastSec_ == curDaySec_) return;
        curDaySec_ = lastSec_;
        curDay_ = localDay(now);
    }

    void markActive(detail::Slot& sec, detail::Slot& min, Counters& day) {
        if (lastActiveSec_ == lastSec_) return;
        lastActiveSec_ = lastSec_;
        sec.c.activeSeconds++;
        min.c.activeSeconds++;
        day.activeSeconds++;
    }

    void addDay(Counters& out, int d) const {
        const auto it = days_.find(d);
        if (it != days_.end()) out.accumulate(it->second);
    }

    std::array<detail::Slot, kSecondRing> seconds_{};
    std::array<detail::Slot, kMinuteRing> minutes_{};
    std::map<int, Counters> days_;
    uint64_t windowChars_ = 0; // chars in the sliding minute that ends now
    double travelCarry_ = 0.0; // sub-pixel travel kept until it makes a whole pixel
    bool ticked_ = false;
    bool dirty_ = false;
    int64_t lastSec_ = 0, lastMin_ = 0, lastActiveSec_ = -1;
    int64_t curDaySec_ = INT64_MIN;
    int curDay_ = 0;
};

} // namespace kuro_stats
