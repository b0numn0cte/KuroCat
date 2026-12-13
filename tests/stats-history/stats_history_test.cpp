// Tests for shared/StatsHistory.hpp
//   c++ -std=c++17 -O2 -Wall -Wextra -I shared tests/stats-history/stats_history_test.cpp -o /tmp/stats_history_test && /tmp/stats_history_test
#include "StatsHistory.hpp"

#include <cstdio>
#include <string>

using kurostats::Day;
using kurostats::History;

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

int main() {
    // ---- Calendar
    CHECK(kurostats::daysFromCivil(1970, 1, 1) == 0);
    CHECK(kurostats::daysFromCivil(2000, 3, 1) == 11017);
    CHECK(kurostats::addDays(20261231, 1) == 20270101);
    CHECK(kurostats::addDays(20270101, -1) == 20261231);
    CHECK(kurostats::addDays(20260228, 1) == 20260301);   // 2026 is not a leap year
    CHECK(kurostats::addDays(20240228, 1) == 20240229);   // 2024 is
    CHECK(kurostats::addDays(20240301, -1) == 20240229);
    CHECK(kurostats::addDays(20240229, 365) == 20250228);
    CHECK(kurostats::addDays(20261212, 0) == 20261212);
    CHECK(kurostats::addDays(20261212, 7) == 20261219);
    CHECK(kurostats::addDays(0, 1) == 0);                   // nonsense dates are left alone
    CHECK(kurostats::addDays(20261340, 1) == 20261340);
    {
        int y = 0, m = 0, d = 0;
        kurostats::civilFromDays(kurostats::daysFromCivil(1999, 12, 31), y, m, d);
        CHECK(y == 1999 && m == 12 && d == 31);
        kurostats::civilFromDays(11017, y, m, d);
        CHECK(y == 2000 && m == 3 && d == 1);
    }

    // ---- Text form
    {
        History h;
        h.parse("20261210:1500:2:180;20261211:9000:5:310;20261212:12000:1:275");
        CHECK(h.count() == 3);
        CHECK(h.encode() == "20261210:1500:2:180;20261211:9000:5:310;20261212:12000:1:275");
        CHECK(h.totalKeys() == 22500);
        CHECK(h.bestKpm() == 310);
    }
    {
        // Out-of-order days are sorted; damaged entries are skipped; a repeated day keeps the later one.
        History h;
        h.parse("20261212:12000:1:275;garbage;20261210:1500:2:180;2026:1:1:1;;20261211:x:5:310;20261210:2000:3:190;20261212:13000:1:280");
        CHECK(h.count() == 3);
        CHECK(h.at(0).ymd == 20261210 && h.at(0).keys == 2000 && h.at(0).pets == 3 && h.at(0).bestKpm == 190);
        CHECK(h.at(1).ymd == 20261211 && h.at(1).keys == 0 && h.at(1).pets == 5);
        CHECK(h.at(2).ymd == 20261212 && h.at(2).keys == 13000 && h.at(2).bestKpm == 280);
    }
    {
        History h;
        h.parse(nullptr);
        h.parse("");
        CHECK(h.count() == 0);
        CHECK(h.encode().empty());
        CHECK(h.bestKpm() == 0 && h.streak(20261212) == 0);
    }

    // ---- Today's entry
    {
        History h;
        h.parse("20261210:1500:2:180");
        Day& today = h.openToday(20261212);
        CHECK(h.count() == 2);
        CHECK(today.ymd == 20261212 && today.keys == 0);
        today.keys += 7;
        CHECK(h.openToday(20261212).keys == 7);              // same entry, not a copy
        h.openToday(20261211);                               // the clock went back: the future day is dropped
        CHECK(h.count() == 2 && h.at(1).ymd == 20261211);
    }
    {
        // The ring holds two months and drops the oldest day first.
        History h;
        for (int i = 0; i < History::kMaxDays + 5; ++i) h.openToday(kurostats::addDays(20260101, i));
        CHECK(h.count() == History::kMaxDays);
        CHECK(h.at(0).ymd == kurostats::addDays(20260101, 5));
        CHECK(h.at(h.count() - 1).ymd == kurostats::addDays(20260101, History::kMaxDays + 4));
    }

    // ---- Seven-day chart
    {
        History h;
        h.parse("20261209:1000:1:100;20261210:2000:2:120;20261212:4000:4:160");
        Day week[7];
        h.lastDays(7, 20261212, week);
        CHECK(week[0].ymd == 20261206);
        CHECK(week[6].ymd == 20261212 && week[6].keys == 4000);
        CHECK(week[2].ymd == 20261208 && week[2].keys == 0 && week[2].bestKpm == 0);
        CHECK(week[3].keys == 1000 && week[4].keys == 2000 && week[5].keys == 0);
        CHECK(week[4].pets == 2 && week[3].bestKpm == 100);
    }
    {
        // A week spanning a year change.
        History h;
        h.parse("20270102:3000:0:0");
        Day week[7];
        h.lastDays(7, 20270103, week);
        CHECK(week[0].ymd == 20261228);
        CHECK(week[4].ymd == 20270101 && week[4].keys == 0);
        CHECK(week[5].keys == 3000);
        CHECK(week[6].ymd == 20270103);
    }

    // ---- Streak
    {
        History h;
        h.parse("20261209:500:0:0;20261210:2000:0:0;20261211:9000:0:0;20261212:12000:0:0");
        CHECK(h.streak(20261212) == 3);                       // 1000+ keys a day: 10, 11, 12
        CHECK(h.streak(20261213) == 3);                       // a quiet today does not break it yet
        h.openToday(20261213);
        CHECK(h.streak(20261213) == 3);
        h.openToday(20261213).keys = 1000;
        CHECK(h.streak(20261213) == 4);
        h.openToday(20261213).keys = 999;
        CHECK(h.streak(20261213) == 3);
        h.parse("20261209:500:0:0;20261210:2000:0:0;20261211:999:0:0;20261212:12000:0:0");
        CHECK(h.streak(20261212) == 1);                      // the 11th fell below 1000 keys
        h.parse("20261209:500:0:0;20261210:2000:0:0;20261211:999:0:0;20261212:12000:0:0;20261213:3000:0:0");
        CHECK(h.streak(20261213) == 2);
        CHECK(h.streak(20261211) == 1);                      // the streak is counted from the day asked about
        CHECK(h.streak(20261208) == 0);
    }
    {
        History h;
        CHECK(h.streak(20261212) == 0);
        h.openToday(20261212).keys = 5000;
        CHECK(h.streak(20261212) == 1);
    }

    if (g_failures == 0) std::printf("PASS: local typing history (dates, text form, today's entry, seven-day chart, streak)\n");
    return g_failures == 0 ? 0 : 1;
}
