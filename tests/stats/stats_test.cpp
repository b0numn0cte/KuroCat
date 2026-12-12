// Tests for windows/src/StatsTracker.hpp
//   c++ -std=c++17 -O2 -I windows/src tests/stats/stats_test.cpp -o /tmp/stats_test && /tmp/stats_test
#include "StatsTracker.hpp"

#include <cstdio>
#include <ctime>

using namespace kuro_stats;

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

/// Local noon of the current day, so that no test has to cross midnight by accident.
static double localNoon() {
    std::time_t t = std::time(nullptr);
    std::tm tmv = {};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    tmv.tm_hour = 12;
    tmv.tm_min = 0;
    tmv.tm_sec = 0;
    return static_cast<double>(std::mktime(&tmv));
}

static bool allZero(const Counters& c) { return c == Counters{}; }

static void testCalendar() {
    CHECK(daysFromCivil(1970, 1, 1) == 0);
    CHECK(daysFromCivil(2024, 3, 1) - daysFromCivil(2024, 2, 28) == 2); // leap year
    CHECK(daysFromCivil(2027, 3, 1) - daysFromCivil(2027, 2, 28) == 1);
    int y = 0, m = 0, d = 0;
    civilFromDays(daysFromCivil(2026, 12, 12), y, m, d);
    CHECK(y == 2026 && m == 12 && d == 12);
    civilFromDays(daysFromCivil(2027, 1, 1), y, m, d);
    CHECK(y == 2027 && m == 1 && d == 1);
}

static void testCounting(double noon) {
    Tracker t;
    for (int i = 0; i < 120; ++i) t.addKey(i % 10 != 0, noon + i * 0.5); // 120 keys, 108 of them chars, over 60 s
    t.addClick(0, noon + 10.25);
    t.addClick(0, noon + 10.75); // same second as the click above: one active second, two clicks
    t.addClick(1, noon + 11.0);
    t.addClick(2, noon + 20.0);
    t.addClick(7, noon + 20.5); // any button other than 0 and 1 counts as middle / side
    t.addWheel(3, noon + 30.0);
    t.addTravel(0.4, noon + 45.0);
    t.addTravel(0.8, noon + 45.1); // 1.2 px together -> one whole pixel
    t.addTravel(0.2, noon + 46.0); // still below a whole pixel

    const double at = noon + 59.9;
    const Counters m = t.range(Period::Minute, at);
    CHECK(m.keys == 120);
    CHECK(m.chars == 108);
    CHECK(m.clicksL == 2);
    CHECK(m.clicksR == 1);
    CHECK(m.clicksM == 2);
    CHECK(m.clicks() == 5);
    CHECK(m.wheel == 3);
    CHECK(m.travelPx == 1);
    CHECK(m.activeSeconds == 60); // every second of the minute saw a key
    CHECK(m.peakCpm == 108); // every char falls into one sliding minute

    for (Period p : {Period::Hour, Period::Today, Period::Week, Period::Month, Period::Year, Period::AllTime}) {
        const Counters c = t.range(p, at);
        CHECK(c == m);
    }
    CHECK(t.dirty());
}

static void testMinuteExpires(double noon) {
    Tracker t;
    t.addKey(true, noon);
    CHECK(t.range(Period::Minute, noon + 59.5).chars == 1);
    CHECK(t.range(Period::Minute, noon + 60.0).chars == 0);
    CHECK(t.range(Period::Hour, noon + 60.0).chars == 1);
    CHECK(t.range(Period::Today, noon + 2 * 3600).chars == 1);
    CHECK(t.range(Period::AllTime, noon + 2 * 3600).chars == 1);
}

static void testHourExpires(double noon) {
    Tracker t;
    t.addKey(true, noon);
    t.addKey(true, noon + 90 * 60);
    CHECK(t.range(Period::Hour, noon + 90 * 60).chars == 1); // the first one is 90 minutes old
    CHECK(t.range(Period::Minute, noon + 90 * 60 + 0.5).chars == 1);
    CHECK(t.range(Period::Today, noon + 90 * 60).chars == 2);
    t.tick(noon + 5 * 3600);
    CHECK(t.range(Period::Hour, noon + 5 * 3600).chars == 0);
    CHECK(t.range(Period::Today, noon + 5 * 3600).chars == 2);
}

static void testSleepGap(double noon) {
    Tracker t;
    t.addKey(true, noon);
    t.addWheel(4, noon);
    t.tick(noon + 3 * 86400.0); // the computer slept for three days
    CHECK(allZero(t.range(Period::Minute, noon + 3 * 86400.0)));
    CHECK(allZero(t.range(Period::Hour, noon + 3 * 86400.0)));
    CHECK(allZero(t.range(Period::Today, noon + 3 * 86400.0)));
    CHECK(t.range(Period::AllTime, noon + 3 * 86400.0).chars == 1);
    CHECK(t.range(Period::AllTime, noon + 3 * 86400.0).wheel == 4);
    t.addKey(false, noon + 3 * 86400.0 + 1.0);
    CHECK(t.range(Period::Today, noon + 3 * 86400.0 + 1.0).keys == 1);
    CHECK(t.range(Period::AllTime, noon + 3 * 86400.0 + 1.0).keys == 2);
}

static void testPeakSpeed(double noon) {
    Tracker t;
    for (int i = 0; i < 70; ++i) {
        for (int k = 0; k < 5; ++k) t.addKey(true, noon + i + k * 0.1); // five chars a second for 70 s
    }
    const double at = noon + 69.9;
    CHECK(t.range(Period::Minute, at).chars == 300); // the sliding minute holds 60 x 5
    CHECK(t.range(Period::Minute, at).peakCpm == 300);
    CHECK(t.range(Period::Today, at).chars == 350);
    CHECK(t.range(Period::Today, at).peakCpm == 300); // the best sliding minute of the day
    CHECK(t.range(Period::Hour, at).peakCpm == 300);

    // Slower later: the earlier peak is what stays.
    for (int i = 0; i < 20; ++i) t.addKey(true, noon + 200 + i);
    CHECK(t.range(Period::Today, noon + 220).peakCpm == 300);
}

static void testOutOfOrderEvent(double noon) {
    Tracker t;
    for (int i = 0; i < 30; ++i) t.addKey(true, noon + i); // until 00:29
    t.addClick(0, noon + 5.0);                           // a queued report stamped 24 s in the past
    const double at = noon + 29.5;
    CHECK(t.range(Period::Minute, at).chars == 30); // the newer keys were not thrown away
    CHECK(t.range(Period::Minute, at).clicksL == 1); // and the old click is still counted
    CHECK(t.range(Period::Today, at).clicksL == 1);
}

static void testPeakIsKeptPerMinute(double noon) {
    Tracker t;
    for (int i = 0; i < 30; ++i) t.addKey(true, noon + 30 + i); // 30 chars inside the second minute
    for (int i = 0; i < 10; ++i) t.addKey(true, noon + 120 + i); // 10 chars in the third minute
    const double at = noon + 130;
    CHECK(t.range(Period::Hour, at).peakCpm == 30);
    CHECK(t.range(Period::Minute, at).peakCpm == 10);
    CHECK(t.range(Period::Minute, at).chars == 10);
    CHECK(t.range(Period::Hour, at).chars == 40);
}

static void testCalendarPeriods(double noon) {
    Tracker t;
    const int today = localDay(noon);
    int y = 0, m = 0, d = 0;
    civilFromDays(today, y, m, d);
    (void)d;
    int expectMonth = 0, expectYear = 0;
    for (int back : {400, 40, 7, 6, 1, 0}) {
        t.addKey(true, noon + static_cast<double>(-back) * 86400.0);
        int dy = 0, dm = 0, dd = 0;
        civilFromDays(today - back, dy, dm, dd);
        if (dy == y) {
            ++expectYear;
            if (dm == m) ++expectMonth;
        }
    }
    CHECK(t.range(Period::Today, noon).chars == 1);
    CHECK(t.range(Period::Week, noon).chars == 3); // 6, 1 and 0 days back; seven days back is outside
    CHECK(t.range(Period::Month, noon).chars == static_cast<uint64_t>(expectMonth));
    CHECK(t.range(Period::Year, noon).chars == static_cast<uint64_t>(expectYear));
    CHECK(t.range(Period::AllTime, noon).chars == 6);
    CHECK(t.dayCount() == 6);

    const std::vector<uint64_t> days = t.charsOfLastDays(8, noon);
    CHECK(days.size() == 8);
    // oldest first: 7 days back, 6, 5, 4, 3, 2, 1, today
    uint64_t sum = 0;
    for (uint64_t v : days) sum += v;
    CHECK(sum == 4); // 7, 6, 1 and 0 days back
    CHECK(days.back() == 1);
    CHECK(days[7 - 7] == 1); // 7 days back is the first of the eight days
    CHECK(days[7 - 6] == 1);
    CHECK(days[7 - 1] == 1);
    uint64_t longer = 0;
    for (uint64_t v : t.charsOfLastDays(45, noon)) longer += v;
    CHECK(longer == 5); // the eight days plus the event 40 days back; 400 days back is still outside
}

static void testTomorrowIsAnotherDay(double noon) {
    Tracker t;
    t.addKey(true, noon);
    t.addKey(true, noon + 86400.0);
    const double tomorrow = noon + 86400.0 + 60.0;
    CHECK(t.range(Period::Today, tomorrow).chars == 1);
    CHECK(t.range(Period::Week, tomorrow).chars == 2);
    CHECK(t.range(Period::AllTime, tomorrow).chars == 2);
}

static void testTravelIsNotActivity(double noon) {
    Tracker t;
    t.addTravel(10.0, noon + 0.2);
    t.addTravel(10.0, noon + 0.7);
    const Counters c = t.range(Period::Minute, noon + 1.0);
    CHECK(c.travelPx == 20);
    CHECK(c.activeSeconds == 0);
    t.addTravel(-3.0, noon + 2.0);
    t.addTravel(0.0, noon + 2.0);
    CHECK(t.range(Period::Minute, noon + 3.0).travelPx == 20);
}

static void testPersistence(double noon) {
    Tracker a;
    for (int i = 0; i < 40; ++i) a.addKey(i % 4 != 0, noon - 3 * 3600.0 + i); // three hours ago
    a.addClick(0, noon - 1800.0);
    a.addWheel(9, noon - 60.0);
    for (int i = 0; i < 50; ++i) a.addKey(true, noon + i * 0.2);
    a.addTravel(1234.9, noon);
    const std::string json = a.toJson();

    Tracker b;
    CHECK(b.load(json));
    CHECK(b.dayCount() == 1);
    CHECK(!b.dirty());
    for (Period p : {Period::Hour, Period::Today, Period::Week, Period::Month, Period::Year, Period::AllTime})
        CHECK(b.range(p, noon + 60.0) == a.range(p, noon + 60.0));
    CHECK(b.charsOfLastDays(3, noon) == a.charsOfLastDays(3, noon));

    // The file carries nothing about keys, only counts.
    CHECK(json.find("\"version\":1") != std::string::npos);
    CHECK(json.find("\"minutes\"") != std::string::npos);
    CHECK(json.find("peakCpm") != std::string::npos);

    // A corrupt or foreign file is refused and leaves the loaded counters as they were.
    const std::string before = b.toJson();
    CHECK(!b.load(""));
    CHECK(!b.load("{"));
    CHECK(!b.load("{\"version\":2,\"days\":{},\"minutes\":{}}"));
    CHECK(!b.load("{\"days\":{},\"minutes\":{}}"));
    CHECK(!b.load("{\"version\":1,\"days\":{\"2026-12-12\":{\"keys\":-3}}}"));
    CHECK(!b.load("{\"version\":1,\"days\":{\"2026-12-12\":{\"keys\":\"many\"}}}"));
    CHECK(!b.load("{\"version\":1,\"minutes\":{\"12\":[1,2,3]}}"));
    CHECK(!b.load(json + "garbage"));
    CHECK(b.toJson() == before);

    // Keys added by a newer version of the file are ignored, not fatal.
    Tracker c;
    std::string newer = json;
    newer.insert(newer.size() - 2, ",\"future\":{\"a\":[1,2,{\"b\":null}],\"c\":true}");
    CHECK(c.load(newer));
    CHECK(c.range(Period::AllTime, noon + 60.0) == a.range(Period::AllTime, noon + 60.0));
}

static void testClear(double noon) {
    Tracker t;
    t.addKey(true, noon);
    t.addClick(0, noon);
    CHECK(t.dirty());
    t.clear();
    CHECK(!t.dirty());
    CHECK(allZero(t.range(Period::AllTime, noon)));
    CHECK(allZero(t.range(Period::Minute, noon)));
    CHECK(t.dayCount() == 0);
    t.addKey(true, noon + 1);
    CHECK(t.range(Period::AllTime, noon + 2).chars == 1); // counts again after a reset
}

int main() {
    const double noon = localNoon();
    testCalendar();
    testCounting(noon);
    testMinuteExpires(noon);
    testHourExpires(noon);
    testSleepGap(noon);
    testPeakSpeed(noon);
    testOutOfOrderEvent(noon);
    testPeakIsKeptPerMinute(noon);
    testCalendarPeriods(noon);
    testTomorrowIsAnotherDay(noon);
    testTravelIsNotActivity(noon);
    testPersistence(noon);
    testClear(noon);
    if (g_failures) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("stats tracker: all checks passed\n");
    return 0;
}
