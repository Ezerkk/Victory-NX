// SPDX-License-Identifier: GPL-2.0-or-later
#include "between.h"
#include <cstdio>
#define CHECK(...) do { if (!(__VA_ARGS__)) { printf("quadros entre dois: falhou na linha %d: %s\n", __LINE__, #__VA_ARGS__); return 1; } } while (0)
using Video::Pace;
using Video::Signs;

int main() {
    constexpr uint64_t Scene = 0x1000, Shown = 0x2000, Shadow = 0x3000, Last = 0x4000;
    const Signs::Draw solid = {Scene, true, false, false, true, true}, smoke = {Scene, true, false, true, true, false}, sign = {Scene, true, false, true, false, false},
                      clear = {Scene, true, true, false, false, true}, whole = {Scene, true, true, true, false, false}, shown = {Shown, true, true, false, false, false},
                      shadow = {Shadow, false, false, false, true, true};
    Signs s;
    CHECK(!s.Before(clear) && !s.Before(sign) && !s.Before(sign) && !s.Before(shown) && !s.Scene() && !s.Known()); // a menu, or a film
    s.Start();
    CHECK(!s.Before(clear));
    for (int i = 0; i < 100; ++i) CHECK(!s.Before(shadow) && !s.Before(i % 2 ? solid : smoke));
    CHECK(s.Scene() && !s.Known());
    CHECK(!s.Before(whole)); // light over the whole scene is a part of it
    CHECK(s.Before(sign));
    for (int i = 0; i < 40; ++i) CHECK(!s.Before(sign));
    CHECK(!s.Before(shown) && s.Known() && s.surface == Scene && s.copies == 1);
    for (int i = 2; i <= Signs::MostCopies; ++i) CHECK(!s.Before(smoke) && s.Before(sign) && s.copies == uint32_t(i)); // the scene went on
    CHECK(!s.Before(smoke) && !s.Before(sign) && s.Known());
    s.Start(); // as in the fights of the game: the image goes to another surface, which has the signs, and from there to the one that is shown
    const Signs::Draw passed = {Last, true, true, false, false, true}, over = {Last, true, false, true, false, false};
    CHECK(!s.Before(clear));
    for (int i = 0; i < 100; ++i) CHECK(!s.Before(i % 2 ? solid : smoke));
    CHECK(!s.Before(passed) && s.Before(over));
    for (int i = 0; i < 160; ++i) CHECK(!s.Before(over));
    CHECK(!s.Before(shown) && s.Known() && s.good && s.surface == Last && s.copies == 1);
    s.Start();
    CHECK(!s.Known() && !s.Scene());

    constexpr uint64_t Ms = Pace::Ms;
    Pace p;
    CHECK(p.Frame(33 * Ms, false) == Pace::Rest);
    CHECK(p.Frame(33 * Ms, true) == Pace::Learn && p.Frame(33 * Ms, true) == Pace::Make && p.Frame(34 * Ms, true) == Pace::Make);
    CHECK(p.Frame(90 * Ms, true) == Pace::Learn && p.Frame(33 * Ms, true) == Pace::Make); // one that takes long does not end it
    CHECK(p.Frame(3000 * Ms, true) == Pace::Learn && p.Frame(33 * Ms, true) == Pace::Make);
    CHECK(p.Frame(33 * Ms, false) == Pace::Rest && p.Frame(33 * Ms, true) == Pace::Learn);
    int n = 0;
    while (p.Frame(16 * Ms, true) != Pace::Rest) CHECK(++n < 40);
    for (n = 0; p.Frame(33 * Ms, true) != Pace::Make; ++n) CHECK(n < 40);
    for (n = 0; p.Frame(60 * Ms, true) != Pace::Rest; ++n) CHECK(n < 40);
    for (n = 0; p.Frame(33 * Ms, true) != Pace::Make; ++n) CHECK(n < 40);
    int changes = 0; // near a limit it does not come and go
    Pace::What before = Pace::Make;
    for (int i = 0; i < 2000; ++i) {
        const Pace::What now = p.Frame((i % 2 ? 49 : 53) * Ms, true);
        changes += (now == Pace::Rest) != (before == Pace::Rest);
        before = now;
    }
    CHECK(changes <= 1);
    printf("quadros entre dois: quando e onde ok\n");
}
