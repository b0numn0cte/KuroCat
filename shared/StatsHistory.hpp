#pragma once
// Local-only typing history for the Statistics panel.
//
// Only three counters are kept per day (keystrokes, petting sessions, fastest keystrokes
// per minute). Which keys were typed is never recorded anywhere.
//
// Windows and Linux include this header directly; Sources/CatPhysics.swift mirrors it
// (StatsHistory), and tests/stats-history/stats_history_test.cpp pins the behaviour.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace kurostats {

struct Day {
    int ymd = 0;      // YYYYMMDD, local time
    int keys = 0;     // keystrokes
    int pets = 0;     // petting sessions
    int bestKpm = 0;  // fastest keystrokes per minute
};

// Days since 1970-01-01 for a proleptic Gregorian date.
inline int daysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);           // [0, 399]
    const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;        // [0, 146096]
    return era * 146097 + static_cast<int>(doe) - 719468;
}

inline void civilFromDays(int z, int& y, int& m, int& d) {
    z += 719468;
    const int era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);        // [0, 146096]
    const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const int yr = static_cast<int>(yoe) + era * 400;
    const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);      // [0, 365]
    const unsigned mp = (5u * doy + 2u) / 153u;                           // [0, 11]
    d = static_cast<int>(doy - (153u * mp + 2u) / 5u + 1u);               // [1, 31]
    m = static_cast<int>(mp + (mp < 10u ? 3u : 4294967287u));             // [1, 12]
    y = yr + (m <= 2);
}

inline bool isValidYmd(int ymd) { return ymd >= 19000101 && ymd <= 21991231; }

inline int addDays(int ymd, int delta) {
    if (!isValidYmd(ymd)) return ymd;
    int y = ymd / 10000, mo = (ymd / 100) % 100, d = ymd % 100;
    if (mo < 1 || mo > 12 || d < 1 || d > 31) return ymd;
    civilFromDays(daysFromCivil(y, mo, d) + delta, y, mo, d);
    return y * 10000 + mo * 100 + d;
}

class History {
public:
    static constexpr int kMaxDays = 62;
    // A day counts towards the streak from this many keystrokes on.
    static constexpr int kActiveDayKeys = 1000;

    // Text form, oldest first: "YYYYMMDD:keys:pets:kpm;YYYYMMDD:keys:pets:kpm".
    // Anything malformed is skipped, so a damaged value only loses history.
    void parse(const char* text) {
        count_ = 0;
        if (!text) return;
        const std::string src(text);
        size_t pos = 0;
        while (pos < src.size()) {
            const size_t sep = src.find(';', pos);
            const std::string item = src.substr(pos, sep == std::string::npos ? std::string::npos : sep - pos);
            pos = sep == std::string::npos ? src.size() : sep + 1;
            if (item.size() < 11) continue;
            bool digits = true;
            for (size_t i = 0; i < 8; ++i) digits = digits && item[i] >= '0' && item[i] <= '9';
            if (!digits) continue;
            Day day;
            day.ymd = std::atoi(item.substr(0, 8).c_str());
            if (!isValidYmd(day.ymd) || day.ymd / 100 % 100 < 1 || day.ymd / 100 % 100 > 12 || day.ymd % 100 < 1 || day.ymd % 100 > 31) continue;
            day.keys = readField(item, 1);
            day.pets = readField(item, 2);
            day.bestKpm = readField(item, 3);
            insert(std::move(day));
        }
    }

    std::string encode() const {
        std::string out;
        char buf[48];
        for (int i = 0; i < count_; ++i) {
            const Day& d = days_[i];
            if (!out.empty()) out.push_back(';');
            std::snprintf(buf, sizeof(buf), "%08d:%d:%d:%d", d.ymd, d.keys, d.pets, d.bestKpm);
            out += buf;
        }
        return out;
    }

    // Makes sure today has an entry and returns it. Entries dated after today are dropped
    // (the clock was set back).
    Day& openToday(int ymd) {
        while (count_ > 0 && days_[count_ - 1].ymd > ymd) --count_;
        if (count_ > 0 && days_[count_ - 1].ymd == ymd) return days_[count_ - 1];
        if (count_ >= kMaxDays) {
            for (int i = 1; i < count_; ++i) days_[i - 1] = days_[i];
            --count_;
        }
        days_[count_] = Day();
        days_[count_].ymd = ymd;
        return days_[count_++];
    }

    const Day* find(int ymd) const {
        for (int i = 0; i < count_; ++i) {
            if (days_[i].ymd == ymd) return &days_[i];
        }
        return nullptr;
    }

    int count() const { return count_; }
    const Day& at(int index) const { return days_[index]; }

    // The `n` days ending at `today`, oldest first. Days without an entry stay zeroed
    // but keep their date.
    void lastDays(int n, int today, Day* out) const {
        for (int i = 0; i < n; ++i) {
            const int date = addDays(today, i - (n - 1));
            out[i] = Day();
            out[i].ymd = date;
            if (const Day* d = find(date)) out[i] = *d;
        }
    }

    // Consecutive active days ending today. A today that is still below the active
    // threshold does not break a streak started on earlier days.
    int streak(int today) const {
        int cursor = today;
        if (!isActive(today)) cursor = addDays(today, -1);
        int run = 0;
        while (isActive(cursor)) {
            ++run;
            cursor = addDays(cursor, -1);
        }
        return run;
    }

    bool isActive(int ymd) const {
        const Day* d = find(ymd);
        return d && d->keys >= kActiveDayKeys;
    }

    int bestKpm() const {
        int best = 0;
        for (int i = 0; i < count_; ++i) best = std::max(best, days_[i].bestKpm);
        return best;
    }

    int totalKeys() const {
        int total = 0;
        for (int i = 0; i < count_; ++i) total += days_[i].keys;
        return total;
    }

private:
    static int readField(const std::string& item, size_t field) {
        size_t pos = 0;
        for (size_t f = 0; f < field; ++f) {
            pos = item.find(':', pos);
            if (pos == std::string::npos) return 0;
            ++pos;
        }
        size_t end = item.find(':', pos);
        if (end == std::string::npos) end = item.size();
        int value = 0;
        for (size_t i = pos; i < end; ++i) {
            if (item[i] < '0' || item[i] > '9') return 0;
            if (value > 100000000) return 0;
            value = value * 10 + (item[i] - '0');
        }
        return value;
    }

    // Keeps the days sorted by date; a repeated date keeps the later entry.
    void insert(Day day) {
        for (int i = 0; i < count_; ++i) {
            if (days_[i].ymd == day.ymd) {
                days_[i] = std::move(day);
                return;
            }
        }
        if (count_ >= kMaxDays) return;
        int at = count_;
        while (at > 0 && days_[at - 1].ymd > day.ymd) {
            days_[at] = days_[at - 1];
            --at;
        }
        days_[at] = std::move(day);
        ++count_;
    }

    Day days_[kMaxDays];
    int count_ = 0;
};

}  // namespace kurostats
